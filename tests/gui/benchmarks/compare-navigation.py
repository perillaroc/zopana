"""Pair navigator input and swap timings on independent Win32 desktops."""
import argparse
import json
from math import ceil, isclose, isfinite
from pathlib import Path
from statistics import median
import subprocess
import sys

from benchmark_inputs import Inputs

RUNNER = Path(__file__).resolve().parents[1] / 'run-background.py'
MEDIA = {'grid-paused': 'grid.mp4', '4k-paused': 'motion-4k.mp4', '4k-playing': 'motion-4k.mp4'}
ROLES = ('baseline', 'candidate')
RESOURCES = ('privateBytes', 'handles', 'user', 'gdi')
DROPS = ('frame-drop-count', 'decoder-frame-drop-count')
METRICS = ('mapPaintUs', 'firstMoveUs', 'dragMedianUs', 'dragP95Us', 'dragMaxUs',
           'recallMedianUs', 'recallMaxUs', 'inputMaxUs', 'loopMaxUs')


def check(condition, why):
    if not condition:
        raise ValueError(why)


def read(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def record_map(sizes, trace, role, compare_layouts):
    size = {name: trace[name] for name in ('mapWidth', 'mapHeight')}
    check(all(type(v) in (float, int) and isfinite(v) and v > 0 for v in size.values()),
          'invalid navigator dimensions')
    # Input targets are normalized to the picture. Only a deliberate layout
    # comparison may resize that picture between versions, never between runs.
    key = role if compare_layouts else 'baseline'
    check(sizes.setdefault(key, size) == size, 'inconsistent navigator dimensions')
    baseline = sizes['baseline']
    check(isclose(size['mapWidth'] / size['mapHeight'], baseline['mapWidth'] / baseline['mapHeight']),
          'different navigator aspect ratio')


def gaps(times):
    values = [b - a for a, b in zip(times, times[1:])]
    check(values and all(isfinite(x) and x >= 0 for x in values), 'missing or reversed timestamps')
    return values


def counters(row, expected, cached):
    values = row['navigation']
    check(values['players'] == 1 and values['cached'] == int(cached)
          and values['peakPending'] == int(expected > 0)
          and all(values[key] == expected for key in ('requests', 'published', 'readbacks'))
          and all(values[key] == 0 for key in ('pending', 'failed', 'stale', 'canceled'))
          and values['hits'] >= 0 and (expected or values['hits'] == 0),
          'unexpected navigator activity or retained image')
    check(all(type(row[key]) is int and row[key] > 0 for key in RESOURCES), 'missing resource sample')
    return values


def drop_delta(first, last, key):
    a, b = first.get(key), last.get(key)
    if type(a) is int and type(b) is int and 0 <= a <= b:
        return b - a
    return None


def timing(data, *, repeat=False):
    trace = data['trace']
    paused = data['scenario'] != '4k-playing'
    images = paused and data['enabled']
    points = trace['checkpoints']
    order = ('before', 'ready', 'idle', 'drag', 'recalled', 'closed')
    gaps([points[key]['timeUs'] for key in order])
    check(points['idle']['timeUs'] - points['ready']['timeUs'] >= 990000, 'short idle phase')
    positions = [points[key]['position'] for key in order]
    check(all(t == 1 for t in positions) if paused else positions[2] > positions[1] and positions[-1] > positions[2],
          'unexpected playback clock')
    for key in order:
        prior = int(images and repeat)
        counters(points[key], prior + int(images and key != 'before'), images and key not in ('before', 'closed'))
    hits = [points[key]['navigation']['hits'] for key in order]
    check(hits == sorted(hits) and (not images or hits[2] < hits[3] < hits[4]), 'missing drag or recall reuse')
    start, ready = trace['openUs'], points['ready']['timeUs']
    check(points['before']['timeUs'] <= start <= trace['mapPaintUs'] <= ready, 'map paint outside initial visit')
    check(('imagePaintUs' in trace) == images and (not images or trace['mapPaintUs'] <= trace['imagePaintUs'] <= ready),
          'missing or unexpected thumbnail')
    check(len(trace['saveReturnedUs']) == 2 and min(trace['saveReturnedUs']) >= 0, 'missing save timings')
    inputs, swaps, count = trace['inputs'], trace['swaps'], trace['dragSwaps']
    targets = [.5 + .4 * min(i, 80 - i) / 80 for i in range(1, 81)] + [.35, .65] * 6
    check(trace['scale'] == 8 and [r[1] for r in inputs] == ['move'] * 80 + ['view1', 'view2'] * 6
          and [r[2] for r in inputs] == targets, 'different scale, input sequence or target positions')
    times = [r[0] for r in inputs]
    gaps(times)
    check(gaps([r[3] for r in inputs[:80]]) == [16000] * 79 and times[0] >= points['idle']['timeUs'],
          'different dispatch schedule')
    check(2 <= count <= 80 and len(swaps) == count + 12
          and times[0] <= swaps[0][0] and swaps[count - 1][0] <= points['drag']['timeUs'] <= times[80]
          and swaps[-1][0] <= points['recalled']['timeUs'], 'incorrect response window')
    gaps([r[0] for r in swaps])
    # Compositing can coalesce adjacent moves. Every actual swap must still
    # match a previously dispatched target in order, ending at the exact center.
    i = 0
    for stamp, x in swaps[:count]:
        while i < 80 and abs(targets[i] - x) > 1e-8:
            i += 1
        check(i < 80 and times[i] <= stamp, 'drag swap does not match any preceding input')
        i += 1
    check(i == 80 and abs(swaps[count - 1][1] - .5) < 1e-8, 'drag did not return to center')
    recalls = []
    for i, (stamp, x) in enumerate(swaps[count:], 80):
        end = times[i + 1] if i + 1 < len(times) else points['recalled']['timeUs']
        check(times[i] <= stamp <= end and abs(targets[i] - x) < 1e-8, 'saved position did not display once')
        recalls.append(stamp - times[i])
    intervals = sorted(gaps([s for s, _ in swaps[:count]]))
    beats = trace['heartbeatUs']
    check(len(beats) > 2 and start <= beats[0] < ready and beats[-1] > swaps[-1][0], 'incomplete heartbeat')
    before, after = points['before'], points['closed']
    result = dict(mapPaintUs=trace['mapPaintUs'] - start, saveReturnedUs=trace['saveReturnedUs'],
                  firstMoveUs=swaps[0][0] - times[0], effectiveDragSwaps=count,
                  dragMedianUs=median(intervals), dragP95Us=intervals[ceil(.95 * len(intervals)) - 1],
                  dragMaxUs=intervals[-1], recallMedianUs=median(recalls), recallMaxUs=max(recalls),
                  inputMaxUs=max(gaps(times[:80])), loopMaxUs=max(gaps([start, *beats, after['timeUs']])),
                  recallUs=recalls, navigation=after['navigation'],
                  resources={k: after[k] - before[k] for k in RESOURCES},
                  drops={k: drop_delta(before, after, k) for k in DROPS})
    if images:
        result['imagePaintUs'] = trace['imagePaintUs'] - start
    return result


def stress(data):
    samples = data['trace']['samples']
    check([s['round'] for s in samples] == list(range(4, 97, 4)), 'missing stress checkpoint')
    settled = data['trace']['settled']
    gaps([s['timeUs'] for s in samples])
    check(settled['timeUs'] - samples[-1]['timeUs'] >= 2900000 and settled['round'] == 96, 'short recovery')
    for s in [*samples, settled]:
        check(s['liveFramebuffers'] == 1 and s['position'] == 1, 'framebuffer or paused position changed')
        counters(s, s['round'] if data['enabled'] else 0, False)
    return dict(resources={k: {'12': samples[2][k], '32': samples[7][k], '64': samples[15][k],
                               '96': samples[-1][k], 'peak': max(s[k] for s in samples), 'settled': settled[k]}
                           for k in RESOURCES},
                navigation=settled['navigation'], drops={k: drop_delta(samples[0], settled, k) for k in DROPS})


def pair(rows):
    group = {}
    for role, series in rows.items():
        summary = {key: median(r[key] for r in series) for key in METRICS}
        if 'imagePaintUs' in series[0]:
            summary['imagePaintUs'] = median(r['imagePaintUs'] for r in series)
        group[role] = dict(runs=series, summary=summary)
    diff = {key: [b[key] - a[key] for a, b in zip(*(rows[role] for role in ROLES))] for key in METRICS}
    group['candidateMinusBaselineUs'] = diff
    group['medianDifferenceUs'] = {k: median(v) for k, v in diff.items()}
    group['maxAbsoluteDifferenceUs'] = {k: max(map(abs, v)) for k, v in diff.items()}
    return group


def compare(args):
    cross_build = args.baseline_build is not None
    if args.compare_layouts and (not cross_build or args.self_compare):
        raise ValueError('--compare-layouts requires two different image builds')
    if cross_build != bool(args.baseline_revision) or (cross_build and args.stress):
        raise ValueError('supply both baseline options for image comparisons without --stress')
    if cross_build and (args.self_compare != (args.baseline_build.resolve() == args.build.resolve()
                                              and args.baseline_revision == args.revision)):
        raise ValueError('use --self-compare only with the identical build and revision')
    if not args.summarize_only:
        args.output.mkdir(parents=True)
    media = {'stress': 'long-grid.mp4'} if args.stress else MEDIA
    inputs = Inputs()
    sizes = {}
    hashes = {'zopana_navigation_trace.exe', 'zopana.exe', 'libmpv-2.dll', *media.values()}
    rows = {scenario: {role: [] for role in ROLES} for scenario in media}
    last = ''
    for n in range(1, 2 if args.stress else 4):
        for role in ROLES if n % 2 else ROLES[::-1]:
            folder = args.output / f'{role}-{n}'
            enabled = cross_build or (role == 'candidate' and not args.self_compare)
            baseline = cross_build and role == 'baseline'
            build = args.baseline_build if baseline else args.build
            revision = args.baseline_revision if baseline else args.revision
            if not args.summarize_only:
                cmd = [sys.executable, str(RUNNER), 'navigation', '--', '-BuildDir', str(build),
                       '-FixtureDir', str(args.fixtures), '-ReportDir', str(folder), '-QtRoot', str(args.qt),
                       '-Revision', revision, '-Mode', 'image' if enabled else 'geometry']
                if args.stress:
                    cmd.append('-Stress')
                print(folder.name, flush=True)
                subprocess.run(cmd, check=True)
            meta = read(folder / 'environment.json')
            check(meta['revision'] == revision and meta['time'] > last, 'wrong revision or run order')
            last = meta['time']
            for scenario, name in media.items():
                path = folder / scenario / 'results.json'
                data = read(path)
                check(data['scenario'] == scenario and data['media'] == name and data['enabled'] is enabled
                      and data['hwdec'] == 'no' and data['decoderThreadSetting'] in ('0', 'auto'), f'{path}: wrong run')
                fields = ('gpu', 'screen', 'qt', 'mpv', 'hwdec', 'devicePixelRatio', 'windowDpi', 'refreshHz',
                          'viewportWidthPx', 'viewportHeightPx', 'decoderThreadSetting')
                config = {k: data[k] for k in fields}
                inputs.check(folder, hashes, role if cross_build else '', **config)
                try:
                    if not args.stress:
                        record_map(sizes, data['trace'], role, args.compare_layouts)
                    rows[scenario][role].append(stress(data) if args.stress else timing(data))
                except (ValueError, KeyError, IndexError, TypeError) as error:
                    raise ValueError(f'{path}: {error}') from error
    cases = rows if args.stress else {key: pair(value) for key, value in rows.items()}
    report = dict(hashes=inputs.hashes, environment={**inputs.config, **sizes.get('baseline', {})},
                  revision=args.revision, cases=cases,
                  selfCompare=args.self_compare, stress=args.stress)
    if args.compare_layouts:
        report['candidateMap'] = sizes['candidate']
    if cross_build:
        report['imageBaseline'] = args.baseline_revision
        for group in cases.values():
            if 'imagePaintUs' not in group['baseline']['summary']:
                continue
            diff = [b['imagePaintUs'] - a['imagePaintUs']
                    for a, b in zip(group['baseline']['runs'], group['candidate']['runs'])]
            group['candidateMinusBaselineUs']['imagePaintUs'] = diff
            group['medianDifferenceUs']['imagePaintUs'] = median(diff)
            group['maxAbsoluteDifferenceUs']['imagePaintUs'] = max(map(abs, diff))
    dest = args.output / ('stress.json' if args.stress else 'comparison.json')
    dest.write_text(json.dumps(report, indent=2, allow_nan=False, ensure_ascii=False) + '\n', encoding='utf-8')
    print(dest)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for path in ('build', 'fixtures', 'output'):
        parser.add_argument(path, type=Path)
    parser.add_argument('--revision', required=True)
    parser.add_argument('--baseline-build', type=Path, help='use image mode in both arms')
    parser.add_argument('--baseline-revision')
    parser.add_argument('--compare-layouts', action='store_true',
                        help='measure a resized navigator while keeping the video viewport and normalized inputs fixed')
    parser.add_argument('--qt', type=Path, required=True)
    parser.add_argument('--summarize-only', action='store_true')
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--stress', action='store_true')
    modes.add_argument('--self-compare', action='store_true')
    compare(parser.parse_args())

"""Validate and summarize three rounds of paired framing traces or selection traces."""
import argparse
import json
import math
import re
from datetime import datetime
from pathlib import Path
from statistics import median

CASES = ('grid-hidden', 'grid-open', '4k-hidden', '4k-open')
ROLES = ('baseline', 'candidate')
CONFIG = ('gpu', 'screen', 'qt', 'mpv', 'hwdec', 'devicePixelRatio', 'windowDpi',
          'refreshHz', 'viewportWidthPx', 'viewportHeightPx')
COUNTERS = ('frame-drop-count', 'decoder-frame-drop-count')


def load(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def check(condition, message):
    if not condition:
        raise ValueError(message)


def delta(data, key):
    a, b = (data[phase].get(key) for phase in ('before', 'after'))
    if any(type(value) is not int or value < 0 for value in (a, b)):
        return None
    if key in COUNTERS and b < a:
        return None
    return b - a


def intervals(times):
    return [b - a for a, b in zip(times, times[1:])]


def distribution(values):
    values = sorted(values)
    check(values and values[0] >= 0, 'empty sample set or negative duration')
    return {'n': len(values), 'median': median(values),
            'p95': values[math.ceil(.95 * len(values)) - 1], 'max': values[-1]}


def playback(data, case, selection):
    check('diagnostics' not in data['trace'], 'use the dedicated diagnostics report')
    check(not data.get('recorded') and data.get('selection', False) == selection, 'wrong benchmark mode')
    playing = case.startswith('4k-')
    check(data['media'] == ('motion-4k.mp4' if playing else 'grid.mp4')
          and data['controls'] == case.endswith('-open') and data['paused'] == (not playing), 'case mismatch')
    clock = data['endPosition'] - data['startPosition']
    check(clock > 0 if playing else clock == 0, 'unexpected playback clock')
    return clock


def resources(data):
    result = {key + 'Delta': delta(data, key) for key in ('privateBytes', 'handles', 'user', 'gdi')}
    result.update(frameDrops=delta(data, COUNTERS[0]), decoderDrops=delta(data, COUNTERS[1]))
    if 'navigation' in data:
        counters = data['navigation']
        # Older traces opened the direct pan pad and never requested an image.
        if 'picturePage' in data:
            check(data['picturePage'] == data['controls'], 'wrong picture page state')
        expected = int(data.get('picturePage', False) and data['paused'])
        check(counters['players'] == 1 and counters['pending'] == 0
              and all(counters[key] == expected for key in ('requests', 'readbacks', 'cached'))
              and counters.get('published', 0) == expected, 'unexpected navigation activity')
        result['navigation'] = counters
    return result


def sample(data, case):
    clock = playback(data, case, False)
    trace = data['trace']
    inputs, changes = trace['inputs'], trace['changes']
    check([row[1] for row in inputs] == ['wheel'] * 8 + ['press'] + ['move'] * 80
          + ['release', 'preview', 'restore'], 'unexpected gesture sequence')
    check(all(len(row) == 4 for row in inputs) and all(len(row) == 6 for row in changes),
          'invalid trace shape')
    for rows in (inputs, changes):
        check(all(t >= 0 for t in intervals([row[0] for row in rows])), 'time moved backwards')
    check(all(a[1:] != b[1:] for a, b in zip(changes, changes[1:])), 'unchanged swap counted')

    wheel, last_wheel, press, preview, restore = (inputs[i][0] for i in (0, 7, 8, -2, -1))
    zoom = [r for r in changes if wheel <= r[0] < press]
    drag = [r for r in changes if press <= r[0] < preview]
    fitted = [r for r in changes if preview <= r[0] < restore]
    returned = [r for r in changes if r[0] >= restore]
    check(zoom and zoom[0][1] > 1 and any(row[1] == 8 for row in zoom), 'zoom never reached target')
    first = zoom[0][0] - wheel
    settled = next(row[0] for row in zoom if row[1] == 8) - last_wheel
    check(first == trace['firstZoomUs'] and settled == trace['settledZoomUs'] and settled >= 0,
          'inconsistent zoom timing')
    check(len(drag) >= 2 and all(row[1] == 8 for row in drag), 'invalid drag')
    drag_us = intervals([row[0] for row in drag])
    check(drag_us == trace['dragIntervalsUs'], 'inconsistent drag intervals')
    check(len(fitted) == len(returned) == 1 and fitted[0][1] == 1
          and returned[0][1:] == drag[-1][1:], 'preview did not restore the crop')
    result = {
        'firstZoomUs': first, 'settledZoomUs': settled,
        'previewUs': fitted[0][0] - preview, 'restoreUs': returned[0][0] - restore,
        'wheelIntervalsUs': distribution(intervals([row[0] for row in inputs if row[1] == 'wheel'])),
        'inputIntervalsUs': distribution(intervals([row[0] for row in inputs if row[1] == 'move'])),
        'dragIntervalsUs': distribution(drag_us), 'secondsAdvanced': clock,
        **resources(data)
    }
    if 'stagesUs' in trace:
        for stage, field in (('first', 'firstZoomUs'), ('preview', 'previewUs'), ('restore', 'restoreUs')):
            t = trace['stagesUs'][stage]
            check(t['returned'] >= 0 and t['swap'] == result[field]
                  and 0 <= t['paint'] <= t.get('compose', t['swap']) <= t['swap'],
                  f'inconsistent {stage} stages')
        result['stagesUs'] = trace['stagesUs']
    return result


def selection_sample(data, case):
    playback(data, case, True)
    trace = data['trace']
    inputs, paints, swaps = trace['inputs'], trace['paintTimesUs'], trace['swapTimesUs']
    check([row[1] for row in inputs] == ['press'] + ['move'] * 36 + ['release'],
          'unexpected selection inputs')
    check(trace['dragChanges'] == 0 and trace['releaseChanges'] == 1, 'unexpected crop changes')
    check(len(swaps) == 4 and paints, 'missing selection paint or swap')
    for times in ([row[0] for row in inputs], paints, swaps):
        check(all(t >= 0 for t in intervals(times)), 'time moved backwards')
    check(inputs[1][0] <= paints[0] <= paints[-1] <= inputs[-1][0] <= swaps[0]
          and swaps[2] <= trace['undoAtUs'] <= swaps[-1], 'unexpected selection timing')
    check(trace['firstOutlinePaintUs'] == paints[0] - inputs[1][0]
          and trace['releaseToSwapUs'] == swaps[0] - inputs[-1][0]
          and trace['undoToSwapUs'] == swaps[-1] - trace['undoAtUs'], 'inconsistent selection timing')
    return {
        'outlineMs': trace['firstOutlinePaintUs'] / 1000,
        'releaseMs': trace['releaseToSwapUs'] / 1000,
        'undoMs': trace['undoToSwapUs'] / 1000,
        'paints': len(paints), 'drag': trace['dragChanges'], 'commit': trace['releaseChanges'],
        'swaps': len(swaps), **resources(data)
    }


def summarize(runs, fields):
    stats = {field: median(run[field] for run in runs) for field in fields}
    for field in ('frameDrops', 'decoderDrops', 'privateBytesDelta'):
        values = [run[field] for run in runs]
        stats[field] = None if None in values else (median(values) if field == 'privateBytesDelta' else sum(values))
    return stats


def aggregate(runs, pooled):
    stats = summarize(runs, ('firstZoomUs', 'settledZoomUs', 'previewUs', 'restoreUs'))
    return {'runs': runs, 'summary': dict(stats, dragIntervalsUs=distribution(pooled))}


def records(root, roles, metadata):
    hashes, revisions, fixtures, environment = {}, {}, {}, {}
    trajectories, players = {}, {}
    previous = None
    for n in range(1, 4):
        for role in (roles if n % 2 else roles[::-1]):
            folder = root / f'{role}-{n}'
            meta = load(folder / 'environment.json')
            # PowerShell's round-trip format has seven fractional digits. Python <= 3.10 accepts six.
            stamp = re.sub(r'(\.\d{6})\d(?=[+-])', r'\1', meta['time'])
            timestamp = datetime.fromisoformat(stamp)
            check(previous is None or timestamp > previous, f'{folder}: unexpected run order')
            previous = timestamp
            files = {item['name']: item['sha256'] for item in meta['inputs']}
            check(len(meta['inputs']) == len(files) and all(files.values()), f'{folder}: missing or duplicate input hash')
            check('zopana_framing_trace.exe' in files, f'{folder}: missing benchmark binary')
            binary = files.pop('zopana_framing_trace.exe')
            player = meta.get('playerSha256')
            check(player == players.setdefault(role, player), f'{folder}: player changed between runs')
            check(binary == hashes.setdefault(role, binary), f'{folder}: binary changed between runs')
            check(meta['revision'] == revisions.setdefault(role, meta['revision']), f'{folder}: inconsistent revision')
            check(set(files) == {'grid.mp4', 'motion-4k.mp4', 'libmpv-2.dll'}, f'{folder}: incomplete input hashes')
            if not fixtures:
                fixtures = files
            for name, sha in files.items():
                check(sha == fixtures[name], f'{folder}: different input {name}')
            mode = 'background' if meta.get('testDesktop') else 'foreground'
            check(meta.get('desktopMode', mode) == mode, f'{folder}: desktop marker mismatch')
            for case in CASES:
                path = folder / case / 'results.json'
                data = load(path)
                config = {k: data[k] for k in CONFIG}
                config['graphics'] = meta['graphics']
                config['hasStageTiming'] = 'stagesUs' in data['trace']
                config['desktopMode'] = mode if 'desktopMode' in meta or mode == 'background' else 'unmarked'
                for key in ('processors', 'qtLibraries'):
                    config[key] = meta.get(key)
                if not environment:
                    environment = config
                for key, value in config.items():
                    check(value == environment[key], f'{path}: environment mismatch for {key}')
                trajectory = [row[1:] for row in data['trace']['inputs']]
                check(trajectory == trajectories.setdefault(case, trajectory), f'{path}: different input path')
                yield case, role, path, data
    metadata.update(revisions=revisions, executables=hashes, players=players, inputs=fixtures,
                    environment=environment, trajectories=trajectories)


def selections(root):
    report = {}
    samples = {case: [] for case in CASES}
    for case, _, path, data in records(root, ('selection',), report):
        try:
            samples[case].append(selection_sample(data, case))
        except (KeyError, ValueError, TypeError, IndexError) as error:
            raise ValueError(f'{path}: {error}') from error
    fields = ('outlineMs', 'releaseMs', 'undoMs', 'paints', 'drag', 'commit', 'swaps')
    report['cases'] = {case: {'runs': runs, 'summary': summarize(runs, fields)}
                       for case, runs in samples.items()}
    return report


def compare(root, selection=False):
    report = {'selection': selection}
    runs = {case: {role: [] for role in ROLES} for case in CASES}
    pooled = {case: {role: [] for role in ROLES} for case in CASES}
    for case, role, path, data in records(root, ROLES, report):
        try:
            measure = selection_sample if selection else sample
            runs[case][role].append(measure(data, case))
        except (KeyError, ValueError, TypeError, IndexError) as error:
            raise ValueError(f'{path}: {error}') from error
        if not selection:
            pooled[case][role].extend(data['trace']['dragIntervalsUs'])

    cases = {}
    for case in CASES:
        pairs = list(zip(*(runs[case][role] for role in ROLES)))
        if selection:
            fields = ('outlineMs', 'releaseMs', 'undoMs')
            group = {role: {'runs': series, 'summary': summarize(series, fields)}
                     for role, series in runs[case].items()}
            group['candidateMinusBaselineUs'] = {
                field[:-2] + 'Us': [round((new[field] - old[field]) * 1000) for old, new in pairs]
                for field in fields
            }
        else:
            group = {role: aggregate(runs[case][role], pooled[case][role]) for role in ROLES}
            group['candidateMinusBaselineUs'] = {
                field: [new[field] - old[field] for old, new in pairs]
                for field in ('firstZoomUs', 'settledZoomUs', 'previewUs', 'restoreUs')
            }
            for stat in ('median', 'p95', 'max'):
                group['candidateMinusBaselineUs']['drag_' + stat] = [
                    new['dragIntervalsUs'][stat] - old['dragIntervalsUs'][stat] for old, new in pairs]
        group['medianDifferenceUs'] = {key: median(values) for key, values in group['candidateMinusBaselineUs'].items()}
        group['maxAbsoluteDifferenceUs'] = {key: max(map(abs, values))
                                            for key, values in group['candidateMinusBaselineUs'].items()}
        cases[case] = group
    report['cases'] = cases
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reports', type=Path)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--selection', action='store_true', help='check selection-1 through selection-3')
    modes.add_argument('--paired-selection', action='store_true', help='compare three pairs of selection runs')
    args = parser.parse_args()
    result = selections(args.reports) if args.selection else compare(args.reports, args.paired_selection)
    output = args.reports / ('selection-summary.json' if args.selection else 'comparison.json')
    output.write_text(json.dumps(result, indent=2, allow_nan=False) + '\n', encoding='utf-8')
    print(output)

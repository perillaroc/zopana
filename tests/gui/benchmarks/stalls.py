"""Run finite UI traces in an isolated window and sample progress from outside the Qt event loop."""
import argparse
from bisect import bisect_left, bisect_right
from datetime import datetime
import json
from pathlib import Path
import runpy
import subprocess
import sys
from time import monotonic

from benchmark_inputs import Inputs
from load_timing import largest_gap
from stall_events import playing, progress, read_events, review_events, validate_progress
from trace_evidence import increment, read_trace, validate_loads
from trace_runner import RUNNER, arguments, write

HERE = Path(__file__).resolve().parent
NAV = runpy.run_path(str(HERE / 'compare-navigation.py'))['timing']
VIEW = runpy.run_path(str(HERE / 'framing-evidence.py'))
INSPECT = runpy.run_path(str(HERE / 'review-inspection.py'))['review']
CASES = {
    'wheel': ('framing', '4k', 'hidden'),
    'panel': ('framing', '4k', 'open'),
    'pan': ('framing', 'grid', 'hidden'),
    'selection': ('framing', 'grid', 'hidden'),
    'select-playing': ('framing', '4k', 'open'),
    'map': ('navigation', 'grid-paused', 'image'),
    'geometry': ('navigation', 'grid-paused', 'geometry'),
    'map-4k': ('navigation', '4k-paused', 'image'),
    'map-playing': ('navigation', '4k-playing', 'image'),
    'compare': ('inspection', 'grid', 'image'),
    'compare-4k': ('inspection', '4k', 'image'),
}
SITES = ('dispatch', 'handler', 'wait', 'copy', 'compose', 'readback')


def make_plan(fixtures, case, record=True, inject='', source=None, rounds=None, reload=False,
              dwell=350, phases=False):
    probe, scenario, mode = CASES[case]
    path = fixtures / ('grid.mp4' if scenario.startswith('grid') else 'motion-4k.mp4')
    plan = dict(probe=probe, scenario=scenario, mode=mode, path=path.resolve(strict=True).as_posix(),
                record=record, inject=inject, selection=case in ('selection', 'select-playing'))
    if inject and (not record or case != 'map' or inject not in SITES):
        raise ValueError('injection requires an instrumented paused map')
    if phases or inject == 'readback':
        if not record or probe not in ('navigation', 'inspection'):
            raise ValueError('phases require a recorded navigation or inspection visit')
        plan['phases'] = True
    if rounds is not None:
        if (source is None or probe not in ('navigation', 'inspection') or source.resolve() == path.resolve()
                or rounds not in (0, 12, 96, 256) or not 100 <= dwell <= 2000):
            raise ValueError('preconditioning requires a distinct source, map or comparison, fixed rounds and dwell')
        plan.update(source=source.resolve(strict=True).as_posix(), rounds=rounds, reload=reload, dwellMs=dwell)
    elif source or reload:
        raise ValueError('preconditioning requires --rounds')
    return plan


def read(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def preload(folder, plan):
    rows = read_trace(folder, plan['scenario'])
    if {k: v for k, v in rows[0].items() if k not in ('kind', 'seq', 'us')} != plan:
        raise ValueError('preconditioning plan changed')
    count = plan['rounds']
    expected = [(Path(plan['source']).name, 1)] * (1 + (count if plan['reload'] else 0))
    loads = validate_loads(rows, expected + [(Path(plan['path']).name, 1)])
    samples = [r for r in rows if r['kind'] == 'checkpoint']
    rest = [r for r in rows if r['kind'] == 'settle']
    if ([r['round'] for r in samples] != list(range(0, count + 1, 4)) or any(r['position'] != 0 for r in samples)
            or len(rest) != 1 or any(r['decoder'] != 'no' for r in loads)
            or samples[-1]['us'] - samples[0]['us'] < count * plan['dwellMs'] * 1000
            or rest[0]['us'] - samples[-1]['us'] < 3000000 or rest[0]['us'] > loads[-1]['startUs']):
        raise ValueError('preconditioning incomplete or position changed')
    summary = dict(loads=len(loads), durationUs=samples[-1]['us'] - samples[0]['us'], final=loads[-1],
                   targetUs=loads[-1]['swapUs'] - loads[-1]['startUs'], privateBytes=rest[0]['privateBytes'])
    if any(row.get('timed') for row in samples + rest):
        if not plan['record'] or not all(row.get('timed') for row in samples + rest):
            raise ValueError('inconsistent resource tracing')
        summary['sampleUs'] = [r['us'] for r in samples + rest]
    return summary, loads


def sample_durations(rows, timestamps, rounds):
    """Split synchronous probe costs from time spent in the application."""
    stages = ('sampleBegin', 'mpvCounts', 'handleCount', 'gdiCount', 'userCount', 'memoryCount', 'sampleEnd')
    samples = [r for r in rows if r['name'] in stages]
    expected = [*range(0, rounds + 1, 4), -1]
    if not samples and not timestamps:  # Before resource markers were added.
        return []
    if len(samples) != len(expected) * len(stages) or len(timestamps) != len(expected):
        raise ValueError('incomplete resource sampling intervals')
    result = []
    for i, (number, written) in enumerate(zip(expected, timestamps)):
        group = samples[i * len(stages):(i + 1) * len(stages)]
        times = [r['us'] for r in group]
        if ([(r['name'], r['value']) for r in group] != [(key, number) for key in stages]
                or times != sorted(times) or not times[-2] <= written <= times[-1]):
            raise ValueError('wrong resource checkpoint or clock')
        durations = {key: b - a for key, a, b in zip(stages[1:], times, times[1:])}
        result.append(dict(round=number, startUs=times[0], endUs=times[-1], stagesUs=durations))
    return result


def preload_events(loads, rows):
    """Join every warm-up operation to the event log, not just the last open."""
    times = [r['us'] for r in rows]
    beats = [r['us'] for r in rows if r['name'] == 'tick']
    submissions = [r['value'] for r in rows if r['name'] == 'submit']
    if (submissions != [load['generation'] for load in loads] or not beats
            or times[0] + 2000000 > loads[0]['startUs'] or times[-1] - 2000000 < loads[-1]['swapUs']
            or beats[0] > loads[0]['startUs'] or beats[-1] < loads[-1]['swapUs']):
        raise ValueError('missing preconditioning context or submission')
    spans = []
    for load in loads:
        start, swap = load['startUs'], load['swapUs']
        region = rows[bisect_left(times, start):bisect_right(times, swap)]
        if ([r['name'] for r in region if r['name'] in ('submit', 'loaded')] != ['submit', 'loaded']
                or not any(r['name'] == 'renderEnd' and r['us'] >= load['renderUs'] for r in region)
                or not any(r['name'] == 'swap' and r['us'] >= load['renderUs'] for r in region)):
            raise ValueError('missing matching render, swap or loaded event')
        spans.append(dict(generation=load['generation'], totalUs=swap - start, heartbeat=largest_gap(beats, start, swap)))
    return spans


def validate(folder, plan, revision, inputs, role=''):
    meta = read(folder / 'environment.json')
    data = read(folder / 'trial/results.json')
    if (read(folder / 'status.json')['exit'] != 0 or not revision or meta['revision'] != revision
            or data['plan'] != plan or read(folder / 'plan.json') != plan or data['hwdec'] != 'no'
            or data['media'] != Path(plan['path']).name or data['devicePixelRatio'] != 2):
        raise ValueError(f'{folder}: wrong trial, decoder, media, revision or scale')
    probe = plan['probe']
    names = {f'zopana_{probe}_trace.exe', 'zopana.exe', 'libmpv-2.dll', data['media']}
    result = {}
    if 'rounds' in plan:
        names.add(Path(plan['source']).name)
        result['preload'], loads = preload(folder / 'trial', plan)
    display = {field: data[field] for field in ('gpu', 'screen', 'refreshHz', 'windowDpi', 'devicePixelRatio',
                                               'viewportWidthPx', 'viewportHeightPx', 'mpv', 'qt')}
    inputs.check(folder, names, role, **display)
    if probe == 'navigation':
        if data['scenario'] != plan['scenario'] or data['enabled'] != (plan['mode'] == 'image'):
            raise ValueError('different navigation mode')
        result['first'] = NAV(data)
        result['repeat'] = NAV(dict(data, trace=data['repeat']), repeat=True)
    elif probe == 'framing':
        case = plan['scenario'] + '-' + plan['mode']
        verify = VIEW['selection_sample' if plan['selection'] else 'sample']
        result['first'] = verify(data, case)
        result['repeat'] = verify(dict(data, trace=data['repeat'], before=data['repeatBefore'], after=data['repeatAfter'],
                                       startPosition=data['repeatStartPosition'], endPosition=data['repeatEndPosition']), case)
    elif probe == 'inspection':
        fps = 25 if plan['scenario'] == 'grid' else 30
        for key in ('first', 'repeat', 'noExport'):
            result[key] = INSPECT(data, key, fps)
    else:
        raise ValueError('unknown probe')
    result['boundaries'] = {}
    identity = ('pid', 'generation', 'epoch', 'item', 'entry')
    result['identity'] = {key: data['firstBegin'][key] for key in identity}
    if any(value <= 0 for value in result['identity'].values()):
        raise ValueError('missing process or playback identity')
    if 'preload' in result:
        final = result['preload']['final']
        if any(result['identity'][key] != final[key] for key in identity[1:]):
            raise ValueError('preconditioning ended in another video')
    last = 0
    for visit in ('first', 'repeat', 'noExport') if probe == 'inspection' else ('first', 'repeat'):
        begin, end = data[visit + 'Begin'], data[visit + 'End']
        for sample in (begin, end):
            if (any(sample[key] != result['identity'][key] for key in identity)
                    or min(sample['privateBytes'], sample['handles']) <= 0):
                raise ValueError('changed identity or unavailable resource sample')
            if plan['record']:
                if sample['us'] <= last:
                    raise ValueError('invalid boundary clock')
                last = sample['us']
        if playing(plan) and (data['refreshHz'] < 30 or end['position'] <= begin['position'] or any(
                v['speed'] != 1 or v['paused'] or v['container-fps'] != 30 for v in (begin, end))):
            raise ValueError('expected advancing 4K30 video at normal speed')
        drops = {key: increment(begin, end, key) for key in ('frame-drop-count', 'decoder-frame-drop-count')}
        result['boundaries'][visit] = dict(before=begin, after=end, drops=drops)
    file = folder / 'trial/progress.bin'
    if file.exists() != plan['record']:
        raise ValueError('incorrect instrumentation mode')
    if plan['record']:
        rows = read_events(file)
        result['visits'] = review_events(rows, plan)
        result['events'] = len(rows)
        for visit, measurements in result['visits'].items():
            span = result['boundaries'][visit]
            incidents = measurements['stalls'] + measurements.get('windowStalls', [])
            if any(not span['before']['us'] <= hit['fromUs'] <= hit['toUs'] <= span['after']['us']
                   for hit in incidents):
                raise ValueError('stall outside action boundaries')
            if any(not span['before']['us'] <= item['dispatchUs'] <= item['targetUs'] <= span['after']['us']
                   for item in measurements['responses']):
                raise ValueError('response outside action boundaries')
        if 'preload' in result:
            final = result['preload']['final']
            first = next(r['us'] for r in rows if r['name'] == 'first')
            before = [r for r in rows if r['us'] < first]
            result['preload']['operations'] = preload_events(loads, before)
            costs = sample_durations(before, result['preload'].get('sampleUs', []), plan['rounds'])
            if costs:
                result['preload']['resourceQueries'] = costs
            times = [r for r in before if r['name'] == 'time' and r['us'] >= final['loadedUs']]
            if not times:
                raise ValueError('missing application position after preconditioning')
            result['preload']['firstTimeUs'] = times[0]['us']
            if playing(plan):
                if times[-1]['value'] <= times[0]['value']:
                    raise ValueError('preconditioned video failed to advance')
            else:
                if times[-1]['value'] != 1000:
                    raise ValueError('missing application time on the final paused picture')
                result['preload']['pausedTimeUs'] = times[-1]['us']
        progress_samples = read(folder / 'progress.json')
        validate_progress(rows, progress_samples)
        result['progressSamples'] = len(progress_samples)
        if plan['inject']:
            issues = result['visits']['first']['stalls']
            if not any(hit['stage'] == plan['inject'] and hit['toUs'] - hit['fromUs'] >= 80000
                       for item in issues for hit in item['observations']):
                raise ValueError(f"failed to identify {plan['inject']} delay")
    return result


def execute(command, folder):
    start = monotonic()
    observations = []
    path = folder / 'trial/progress.bin'
    with (folder / 'runner.log').open('xb') as log:
        with subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT) as proc:
            try:
                while True:
                    try:
                        return proc.wait(timeout=.2)
                    except subprocess.TimeoutExpired:
                        if monotonic() - start > 900:
                            raise
                    if not path.exists():
                        continue
                    try:
                        with path.open('rb') as stream:
                            state = progress(stream)
                    except PermissionError:
                        continue
                    if state:
                        observations.append([round(monotonic() - start, 6), *state])
                        with (folder / 'progress.jsonl').open('a', encoding='utf-8') as stream:
                            print(json.dumps(observations[-1]), file=stream)
            finally:
                if proc.poll() is None:
                    proc.kill()
                write(folder / 'progress.json', observations)


def run(build, folder, plan, revision, inputs, role='', qt='C:/lang/qt/6.11.3/msvc2022_64'):
    folder = folder.resolve()
    folder.mkdir(parents=True)
    write(folder / 'plan.json', plan)
    cmd = [sys.executable, str(RUNNER), 'stalls', '--', '-BuildDir', str(build.resolve(strict=True)),
           '-ReportDir', str(folder), '-Revision', revision, '-QtRoot', str(qt)]
    status = dict(command=cmd, start=datetime.now().astimezone().isoformat(), exit=None)
    write(folder / 'status.json', status)
    try:
        status['exit'] = execute(cmd, folder)
    finally:
        status['end'] = datetime.now().astimezone().isoformat()
        write(folder / 'status.json', status)
    if status['exit']:
        raise RuntimeError(f'{folder}: see runner.log and progress.json')
    result = validate(folder, plan, revision, inputs, role)
    write(folder / 'summary.json', result)
    return result


def main():
    parser = arguments()
    parser.add_argument('--case', choices=CASES, required=True)
    parser.add_argument('--no-record', action='store_true')
    parser.add_argument('--inject', choices=SITES, default='')
    parser.add_argument('--phases', action='store_true')
    parser.add_argument('--source', type=Path)
    parser.add_argument('--rounds', type=int, choices=(0, 12, 96, 256))
    parser.add_argument('--reload', action='store_true')
    parser.add_argument('--dwell-ms', type=int, default=350)
    args = parser.parse_args()
    plan = make_plan(args.media, args.case, not args.no_record, args.inject, args.source,
                     args.rounds, args.reload, args.dwell_ms, args.phases)
    run(args.build, args.output, plan, args.revision, Inputs(), qt=args.qt)
    print(args.output / 'summary.json')


if __name__ == '__main__':
    main()

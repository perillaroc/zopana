"""Validate one independent main-window presentation run. Times are Qt signals."""
import json
import math
from pathlib import Path
import statistics
import sys

MIB = 1 << 20


def require(value, label, *context):
    if not value:
        raise ValueError(f'{label} {context}')


def read(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def load_timing(row):
    marks = row['loadPhases']
    sent, ready, reply, ticks = (marks[k] for k in ('sentUs', 'readyUs', 'replyUs', 'ticksUs'))
    end = row['submittedUs']
    require(type(ticks) is list and all(type(v) is int for v in (sent, ready, reply, end, *ticks))
            and 0 <= sent <= ready <= end and sent <= reply <= row['activeUs'], 'load markers', row['round'])
    points = [0, *ticks, end]
    require(points == sorted(points), 'heartbeat outside load', row['round'])
    left, right = max(zip(points, points[1:]), key=lambda pair: pair[1] - pair[0])
    return dict(round=row['round'], commandUs=sent, loadingUs=ready-sent, presentationUs=end-ready,
                submissionUs=end, replyUs=reply, heartbeats=len(ticks), longestGapUs=right-left,
                gapStartUs=left, gapEndUs=right)


def engine_timing(frames, tail):
    # A worker can report an event after the GUI has consumed it. Join by
    # playlist entry across the entire stream, never by the drain boundary.
    require(type(tail) is list and all(type(row.get('engine')) is list for row in frames), 'engine batches')
    events = [e for row in frames for e in row['engine']] + tail
    current = last = -1
    transitions = []
    messages = 0
    for event in events:
        name, t = event['event'], event['observedUs']
        require(type(t) is int and t >= max(last, 0), 'engine time', t)
        last = t
        if name == 'start-file':
            current = event['entry']
        require(current == event['entry'], 'wrong engine entry', name, current)
        if name == 'log-message':
            messages += 1
        if name == 'end-file':
            require(event['ended'] == current and not event['error'] and event['reason'] == 2,
                    'unexpected end of previous entry', current)
        if name in ('start-file', 'file-loaded', 'end-file'):
            transitions.append((current, name, t))
    loads = [row for row in frames if row['open']]
    expected = [(row['entry'], name) for row in loads for name in ('start-file', 'file-loaded', 'end-file')][:-1]
    require(messages and [(entry, name) for entry, name, _ in transitions] == expected, 'engine load order')
    result = []
    for i, row in enumerate(loads):
        start = row['startUs']
        begin, ready = (t - start for _, _, t in transitions[3*i:3*i+2])
        end = transitions[3*i-1][2] - start if i else None
        require(begin >= 0 and (not i or end >= 0), 'engine event before open', i)
        marks = row['loadPhases']
        result.append(dict(round=row['round'], entry=row['entry'], endUs=end, beginUs=begin, readyUs=ready,
                           sentToEndUs=end-marks['sentUs'] if i else None, endToStartUs=begin-end if i else None,
                           startToLoadedUs=ready-begin, loadedToGuiUs=marks['readyUs']-ready))
    return result


def validate(plan, result, rows):
    require(result['passed'] is True and result['checks']
            and all(test['passed'] is True for test in result['checks']), 'failed or empty checks')
    detail = result['details']
    rounds, scenario, readback = plan['rounds'], plan['scenario'], plan['readback']
    require(rounds in (32, 96, 256, 512) and scenario in ('alternate', 'idle', 'reopen')
            and type(readback) is bool and plan['fault'] == detail['fault'] == 'none'
            and (detail['rounds'], detail['scenario'], detail['readback']) == (rounds, scenario, readback)
            and detail['periodMs'] == 350 and detail['processors'] > 0, 'plan')
    traced = plan.get('traceLoads', False)
    require(type(traced) is bool and detail.get('traceLoads', False) is traced, 'load timing mode')
    loop = plan.get('eventLoop', False)
    require(type(loop) is bool and detail.get('eventLoop', False) is loop
            and (not loop or traced), 'event loop mode')
    engine = plan.get('traceEngine', False)
    require(type(engine) is bool and detail.get('traceEngine', False) is engine
            and (not engine or traced) and ('engineTail' in detail) == engine, 'engine timing mode')
    presenter = detail['presenter']
    require(presenter in ('wgl', 'd3d11'), 'presenter')
    if presenter == 'd3d11':
        gpu = detail['interop']
        require(not gpu['error'] and not gpu['fallback'] and gpu['uploads'] == 0
                and gpu['contexts'] == gpu['destroyed'] == 1
                and gpu['allocations'] == gpu['registrations'] == gpu['unregistered'] > 0
                and gpu['locks'] == gpu['unlocks'] == gpu['copies'] + gpu['registrations']
                and gpu['submissions'] >= detail['loads'] and gpu['copies'] >= detail['loads'],
                'fallback, failed or incomplete transfers')
    else:
        require('interop' not in detail, 'unexpected D3D11 counters')

    frames, samples = [], {}
    expected = []
    for i in range(rounds + 1):
        expected.append(('round', i))
        if not i % 4:
            expected.append(('sample', i))
    expected.extend(('sample', i) for i in (-1, -2, -3))
    require(len(rows) == len(expected), 'incomplete observations')
    previous_time = 0
    for row, (key, i) in zip(rows, expected):
        require(row[key] == i and ('round' in row) != ('sample' in row), 'row order', key, i)
        if key == 'sample':
            require(row['elapsedUs'] > previous_time and row['private'] > 0 and row['working'] > 0
                    and row['threads'] > 0 and row['handles'] > 0 and row['gpu']['pid'] == detail['pid']
                    and row['gpu']['adapters'], 'resource sample', i)
            adapters = row['gpu']['adapters']
            names = [a['luid'] for a in adapters]
            require((not i or names == [a['luid'] for a in samples[0]['gpu']['adapters']])
                    and len(names) == len(set(names)) and all(a['localBytes'] >= 0 and a['nonLocalBytes'] >= 0
                                                            for a in adapters), 'adapter change', i)
            if presenter == 'd3d11':
                require(gpu['adapter'] in names, 'interop adapter mismatch')
            if samples:
                prev = samples[next(reversed(samples))]
                require(row['cpuUs'] >= prev['cpuUs'] and row['peakCommit'] >= prev['peakCommit'], 'process reset', i)
                if i < 0:
                    require(row['elapsedUs'] - prev['elapsedUs'] >= 3_000_000, 'missing settle interval', i)
            previous_time = row['elapsedUs']
            samples[i] = row
            continue

        opened = not i or scenario != 'idle'
        clip = i % 2 + 1 if scenario == 'alternate' else 1
        count = i + 1 if opened else 1
        require(row['valid'] and row['open'] is opened and row['clip'] == clip and row['paused']
                and row['position'] == 0 and row['hwdec'] == 'no' and row['vo'] == 'libmpv'
                and row['threads'] == (8 if detail['processors'] > 8 else 0)
                and row['submitted'] == row['completed'] == row['generation'] == count
                and row['entry'] > 0 and row['revision'] > 0 and row['request'] > 0 and row['transform'] > 0
                and row['epoch'] > 0 and row['drops'] >= 0 and row['width'] > 0 and row['height'] > 0,
                'load, frame or decoder identity', i)
        require(row['startUs'] >= previous_time and row['activeUs'] >= 0 and
                (0 < row['submittedUs'] <= row['activeUs'] if opened else row['submittedUs'] == -1),
                'frame timing', i)
        require(('engine' in row) == engine, 'missing or unexpected engine batch', i)
        marks = row.get('loadPhases', {})
        require(type(marks) is dict and bool(marks) == (traced and opened), 'unexpected load timing', i)
        if marks:
            load_timing(row)
        previous_time = row['startUs'] + row['activeUs']
        if i:
            prior = frames[-1]
            require(all(row[k] == prior[k] for k in ('width', 'height', 'epoch')), 'viewport or context', i)
            for k in ('request', 'entry', 'revision', 'transform'):
                last = detail['baselineRevision'] if i == 1 and k == 'revision' else prior[k]
                require(row[k] > last if opened else row[k] == last, 'stale or unexpected change', i, k)
        else:
            require(detail['baselineRevision'] >= row['revision'], 'startup revision')
        compare = readback and opened
        marker = (21 << 15) | (clip << 12) if compare else -1
        require(row['source'] == row['target'] == marker and row['equal'] is compare, 'picture', i)
        frames.append(row)
    require(detail['loads'] == frames[-1]['completed'], 'load count')
    require(samples[rounds]['elapsedUs'] - samples[0]['elapsedUs'] >= rounds * 350_000 - 50_000,
            'shortened run')
    if engine:
        engine_timing(frames, detail['engineTail'])
    return frames, samples


def summarize(frames, samples):
    n = len(frames) - 1

    def delta(a, b):
        return (samples[b]['private'] - samples[a]['private']) / MIB

    def times(key):
        values = sorted(row[key] / 1000 for row in frames[1:] if row['open'])
        if not values:
            return None
        return dict(median=statistics.median(values), p95=values[math.ceil(len(values) * .95) - 1],
                    worst=values[-1], over350=sum(v > 350 for v in values))

    windows = [(12, 32), (32, 64), (64, 96), (128, 256), (256, 384), (384, 512), (256, 512)]
    result = dict(warmMiB=samples[0]['private'] / MIB, endMiB=samples[n]['private'] / MIB,
                  peakMiB=max(row['private'] for row in samples.values()) / MIB,
                  changeMiB=delta(12, n), settledMiB=delta(12, -1), stoppedMiB=delta(12, -2),
                  destroyedMiB=samples[-3]['private'] / MIB,
                  perRoundMiB={f'{a}-{b}': delta(a, b) / (b - a) for a, b in windows if b <= n},
                  elapsedMs=(samples[n]['elapsedUs'] - samples[0]['elapsedUs']) / 1000,
                  cpuMs=(samples[n]['cpuUs'] - samples[0]['cpuUs']) / 1000,
                  firstMs=frames[0]['submittedUs'] / 1000, submittedMs=times('submittedUs'),
                  activeMs=times('activeUs'), firstDrops=frames[0]['drops'],
                  drops=sum(row['drops'] for row in frames[1:] if row['open']),
                  pairs=sum(row['equal'] for row in frames))

    if frames[0].get('loadPhases'):
        later = [load_timing(row) for row in frames[1:] if row['open']]
        result['firstLoad'] = load_timing(frames[0])
        if later:
            result['slowestLoad'] = max(later, key=lambda item: item['submissionUs'])
            result['longestGap'] = max(later, key=lambda item: item['longestGapUs'])
            result['lateLoads'] = [item for item in later if item['submissionUs'] >= 250000]
    return result


def divider_timing(rows, width):
    require(len(rows) == 96 * 8 and type(width) is int and width > 0, 'incomplete gestures')
    positions = (6, 7, 8, 9, 8, 7, 6, 5)
    last = -1
    complete = []
    for i, row in enumerate(rows):
        start, end = row['startUs'], row['endUs']
        paint, divider, submit = (row[k] for k in ('paintUs', 'dividerUs', 'submitUs'))
        require(all(type(x) is int for x in (start, end, paint, divider, submit, row['copies'], row['column'], row['round']))
                and row['round'] == 1 + i // 8 and row['column'] == (width * positions[i % 8] + 5) // 10
                and 0 <= start < end and start >= last and (not (i % 8) or start == last) and row['copies'] >= 0,
                'divider action', i)
        require(all(t == -1 or start <= t <= end for t in (paint, divider, submit)), 'outside divider move', i)
        if submit != -1:
            require(min(paint, divider) >= start and submit >= max(paint, divider), 'unmatched submission', i)
            complete.append(submit - start)
        last = end
    require(complete, 'no matched submissions')
    return dict(moves=len(rows), matched=len(complete), copies=sum(r['copies'] for r in rows),
                medianUs=statistics.median(complete), maximumUs=max(complete))


def review(directory, mode='presentation'):
    plan = read(directory / 'plan.json')
    if mode in ('compare-fixed', 'compare-switch'):
        result = read(directory / (mode + '.json'))
        d = result['details']
        require(plan == dict(fault='none', traceDrags=True) and result['passed'] is True
                and result['checks'] and all(row['passed'] is True for row in result['checks'])
                and d['fault'] == 'none' and d['group'] == mode and d['hwdec'] == 'no', 'comparison')
        samples = d['checkpointResources']
        require([s['round'] for s in samples] == list(range(4, 97, 4))
                and len({s['width'] for s in samples}) == 1, 'comparison viewport')
        return divider_timing(d['dividerMoves'], samples[0]['width'])
    require(mode == 'presentation', 'unexpected review mode')
    result = read(directory / 'presentation.json')
    rows = [json.loads(line) for line in (directory / 'observations.jsonl').read_text(encoding='utf-8').splitlines()]
    frames, samples = validate(plan, result, rows)
    summary = summarize(frames, samples)
    if plan.get('traceEngine'):
        engine = engine_timing(frames, result['details']['engineTail'])
        summary['engineLoads'] = len(engine)
        summary['slowEngine'] = [engine[row['round']] for row in summary.get('lateLoads', [])]
    return summary


if __name__ == '__main__':
    print(json.dumps(review(Path(sys.argv[1]), *sys.argv[2:]), indent=2))

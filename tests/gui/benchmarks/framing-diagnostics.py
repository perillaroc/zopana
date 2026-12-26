"""Summarize input and renderer timelines separately from the paired latency runs."""
import argparse
from bisect import bisect_right
import json
from statistics import median
from pathlib import Path


def gap_context(trace):
    timeline = trace['diagnostics']
    schedule = timeline['schedule']
    inputs = trace['inputs']
    if not schedule or [(row['dispatchedUs'], row['action']) for row in schedule] != [tuple(i[:2]) for i in inputs]:
        raise ValueError('Input schedule does not match dispatches')
    beats = [0, *timeline['heartbeatUs']]
    if any(b < a for a, b in zip(beats, beats[1:])) or len(beats) < 2:
        raise ValueError('Missing or reversed heartbeat')
    start, stop = max(zip(beats, beats[1:]), key=lambda pair: pair[1] - pair[0])
    times = [i[0] for i in inputs]
    left = max(0, bisect_right(times, start) - 1)
    right = min(len(times), bisect_right(times, stop) + 1)
    events = timeline['events']
    event_times = [row[0] for row in events]
    before, after = bisect_right(event_times, start), bisect_right(event_times, stop)
    return dict(fromUs=start, toUs=stop, gapUs=stop - start, inputs=schedule[left:right],
                events=events[max(0, before - 2):after + 2])


def drag_sample(trace):
    inputs = trace['inputs']
    events = trace['diagnostics']['events']
    returned = [t for t, name in events if name == 'returned']
    if len(returned) != len(inputs) or any(t < row[0] for t, row in zip(returned, inputs)):
        raise ValueError('missing input handler return')
    if any(t > row[0] for t, row in zip(returned, inputs[1:])):
        raise ValueError('overlapping input handlers')
    moves = [(row[0], t) for row, t in zip(inputs, returned) if row[1] == 'move']
    if len(moves) != 80:
        raise ValueError('expected 80 drag inputs')
    swaps = [row[0] for row in trace['changes'] if moves[0][0] <= row[0] < inputs[-2][0]]
    gaps = [b - a for a, b in zip(swaps, swaps[1:])]
    if not gaps or gaps != trace['dragIntervalsUs']:
        raise ValueError('drag intervals do not match changed swaps')
    i = gaps.index(max(gaps))
    start, end = swaps[i:i + 2]
    return dict(handlerUs=[b - a for a, b in moves],
                dispatchIntervalsUs=[b[0] - a[0] for a, b in zip(moves, moves[1:])],
                swapIntervalsUs=gaps, longest=dict(fromUs=start, toUs=end,
                    moves=[[a, b] for a, b in moves if start <= a <= end],
                    events=[e for e in events if start <= e[0] <= end]))


def input_sample(trace):
    context = gap_context(trace)
    timeline = trace['diagnostics']
    schedule = timeline['schedule']
    start = schedule[0]['dispatchedUs']
    first = trace['stagesUs']['first']
    paint, swap = (start + first[key] for key in ('paint', 'swap'))
    # A subsequent paint may belong to a different frame. Only use the paint
    # associated with the first changed view and keep missing stages absent.
    absolute = [t for t, name in timeline['events'] if name == 'paint' and t <= paint]
    stages = {}
    if absolute:
        for t, name in timeline['events']:
            if t < absolute[-1]:
                continue
            if t > swap or (t > absolute[-1] and name == 'paint'):
                break
            if name in ('renderBegin', 'renderEnd', 'reuse', 'copyBegin', 'copyEnd'):
                stages[name] = t - start
    for key in ('render', 'copy'):
        if key + 'Begin' in stages and key + 'End' in stages:
            stages[key + 'Us'] = stages[key + 'End'] - stages[key + 'Begin']
    wheel = [row for row in schedule if row['action'] == 'wheel']
    return dict(firstUs=first, stages=stages, maxGap=context,
                wheelDelaysUs=[row['dispatchedUs'] - row['plannedUs'] for row in wheel],
                maxMoveDelayUs=max(row['dispatchedUs'] - row['plannedUs'] for row in schedule if row['action'] == 'move'),
                longestWheelIntervalUs=max(b['dispatchedUs'] - a['dispatchedUs'] for a, b in zip(wheel, wheel[1:])))


def drops(before, after):
    def delta(key):
        a, b = before.get(key), after.get(key)
        return b - a if type(a) == type(b) == int and 0 <= a <= b else None
    return {key: delta(key) for key in ('frame-drop-count', 'decoder-frame-drop-count')}


def report(paths):
    rows = []
    for path in paths:
        data = json.loads(path.read_text(encoding='utf-8-sig'))
        env = json.loads((path.parents[1] / 'environment.json').read_text(encoding='utf-8-sig'))
        for trace, before, after in (('trace', 'before', 'after'), ('repeat', 'repeatBefore', 'repeatAfter')):
            sample = input_sample(data[trace])
            rows.append(dict(path=str(path), desktop=env['desktopMode'], revision=env['revision'], trace=trace,
                             drops=drops(data[before], data[after]), drag=drag_sample(data[trace]),
                             previewUs=data[trace]['stagesUs']['preview'],
                             restoreUs=data[trace]['stagesUs']['restore'], **sample))
    return rows


def preview_sample(data):
    trace = data['trace']
    rounds = trace['rounds']
    if not data['paused'] or data['startPosition'] != data['endPosition'] or not trace['restored'] or len(rounds) != 11:
        raise ValueError('Expected 11 complete holds and the same paused crop')
    result = dict(mode=trace['previewMode'], drops=drops(data['before'], data['after']))
    for phase in ('enter', 'release'):
        samples = [row[phase] for row in rounds]
        expected = phase == 'enter' and result['mode'] != 'hidden'
        if any(bool(row['outlinePaints']) != expected for row in samples):
            raise ValueError('Unexpected overlay activity')
        fields = ('outlineUs', 'videoUs', 'paintToComposeUs', 'composeToSwapUs', 'swapUs')
        repeated = {}
        for field in fields:
            times = [item.get(field) for item in samples[1:]]
            repeated[field] = None if None in times else median(times)
        result[phase] = dict(first=samples[0], repeated=repeated)
    return result


def previews(roots):
    reports = []
    for root in roots:
        for panel in ('hidden', 'open'):
            path = root / ('grid-' + panel) / 'results.json'
            data = json.loads(path.read_text(encoding='utf-8-sig'))
            reports.append(dict(path=str(path), panel=panel, **preview_sample(data)))
    return reports


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reports', type=Path, nargs='+', help='one or more run-framing -Diagnostics directories')
    parser.add_argument('--previews', action='store_true', help='summarize -PreviewMode results instead')
    parser.add_argument('--include-paused-grid', action='store_true', help='include -Diagnostics -IncludePausedGrid')
    parser.add_argument('--panel', choices=('hidden', 'open'), default='hidden')
    args = parser.parse_args()
    if args.previews and (args.include_paused_grid or args.panel != 'hidden'):
        parser.error('preview runs already cover both paused grid panels')
    media = ('grid', '4k') if args.include_paused_grid else ('4k',)
    rows = previews(args.reports) if args.previews else report(
        [root / f'{case}-{args.panel}' / 'results.json' for root in args.reports for case in media])
    print(json.dumps(rows, indent=2))

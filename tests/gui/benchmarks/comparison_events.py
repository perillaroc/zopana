"""Follow reference display controls beyond the first painted column, without running the player."""
import argparse
import json
from pathlib import Path

from interaction_timing import span
from stall_events import read_events, review_events, validate_progress


def presentation(stream, column):
    if not stream:
        raise ValueError('missing reference control')
    action = stream[0]
    whole = action['name'] == 'whole'
    if (action['name'] not in ('whole', 'split', 'edge') or action['plan'] < 0
            or any(e['serial'] != action['serial'] or e['plan'] >= 0 for e in stream[1:])):
        raise ValueError('unexpected reference control or crossed input boundary')
    reference = ['referencePaint', 'wholePaint' if whole else 'column', 'referenceDone']
    divider = ['dividerPaint', 'dividerDone']
    expected = reference + ([] if whole else divider) + ['compose', 'swap']
    markers = {*expected, *divider, 'column', 'wholePaint'}
    frames = []
    for event in stream[1:]:
        if event['name'] in markers:
            frames.append(event)
            if event['name'] == 'swap':
                break
    if [e['name'] for e in frames] != expected or frames[-1]['value'] <= 0:
        raise ValueError(f'incomplete or ambiguous reference submission at {action["serial"]}')
    if frames[1]['value'] != column or (action['name'] == 'edge' and action['value'] != column):
        raise ValueError('different requested or painted column')
    stages = ['toReference', 'reference', 'return']
    if not whole:
        stages.extend(('toDivider', 'divider'))
    stages.extend(('toCompose', 'compose'))
    start = action['us']
    target = frames[1]['us']
    end = frames[-1]['us']
    parts = span([start, *(e['us'] for e in frames)], stages)
    thread = {e['name']: e['value'] for e in frames if e['name'].endswith('Done')}
    if any(v < -1 for v in thread.values()):
        raise ValueError('invalid GUI thread time')
    return dict(action=action['name'], serial=action['serial'], column=column, dispatchUs=start, swapUs=end,
                targetUs=target, responseUs=target-start, afterTargetUs=end-target, totalUs=end-start,
                stagesUs=parts, threadUs=thread)


def controls(visit, streams, width):
    responses = [r for r in visit['responses'] if r['action'] in ('whole', 'split', 'edge')]
    if ([r['action'] for r in responses] != ['whole', 'split', 'edge', 'edge', 'edge', 'edge']
            or any(a['serial'] >= b['serial'] for a, b in zip(responses, responses[1:]))):
        raise ValueError('expected a whole image, split and four edge tests')
    if type(width) is not int or width <= 0:
        raise ValueError('missing viewport width')
    center = (width + 1) // 2
    output = []
    for r, column in zip(responses, (-1, center, 0, width, 0, center), strict=True):
        item = presentation(streams.get(r['serial']), column)
        if any(r[k] != item[k] for k in ('serial', 'action', 'dispatchUs', 'targetUs', 'responseUs')):
            raise ValueError('mismatched control timing')
        output.append(item)
    return output


def drag_intervals(events):
    """Measure adjacent swaps without crossing skipped or ambiguous inputs."""
    times = [r[0] for r in events]
    start, = [i for i, r in enumerate(events) if r[1] == 'drag']
    end, = [i for i, r in enumerate(events) if r[1] == 'released']
    if start >= end or times != sorted(times):
        raise ValueError('invalid drag interval or clock')
    drag = events[start:end]
    moves = [i for i, r in enumerate(drag) if r[1] == 'move']
    if len(moves) < 2:
        raise ValueError('expected adjacent drag inputs')
    markers = ['move', 'returned', 'splitPaint', 'compose', 'swap']
    result = []
    for number, (a, b) in enumerate(zip(moves, [*moves[1:], len(drag)], strict=True), 1):
        group = [r for r in drag[a:b] if r[1] in markers]
        names = [r[1] for r in group]
        dispatch, _, column, planned = group[0]
        if names[:2] != markers[:2] or names.count('returned') != 1 or group[1][2] != column:
            raise ValueError('missing or mismatched drag return')
        if result and planned - result[-1]['plannedUs'] != 16000:
            raise ValueError('unexpected drag cadence')
        prev = result[-1] if result else None
        row = dict(step=number, column=column, plannedUs=planned, dispatchUs=dispatch)
        result.append(row)
        if names != markers:
            row['incomplete'] = names
            continue
        if group[2][2] != column:
            raise ValueError('wrong painted column')
        points = [dispatch, *(r[0] for r in group[2:])]
        parts = span(points, ('toColumn', 'toCompose', 'compose'))
        row.update(swapUs=points[-1], responseUs=points[-1] - dispatch, stagesUs=parts)
        if prev and 'swapUs' in prev:
            # The planned timer delay overlaps the previous frame. Only its excess
            # and the changes in response times add to the nominal interval.
            period = planned - prev['plannedUs']
            gap = dispatch - prev['dispatchUs']
            changes = {k: value - prev['stagesUs'][k] for k, value in parts.items()}
            row.update(dispatchGapUs=gap, swapGapUs=row['swapUs'] - prev['swapUs'],
                       excessUs=dict(dispatch=gap - period, **changes))
    return result


def review_drag(folder):
    from benchmark_inputs import Inputs
    from stalls import read, validate

    plan = read(folder / 'plan.json')
    if plan['probe'] != 'inspection':
        raise ValueError('requires a comparison inspection')
    revision = read(folder / 'environment.json')['revision']
    summary = validate(folder, plan, revision, Inputs())
    if json.loads(json.dumps(summary)) != read(folder / 'summary.json'):
        raise ValueError('stored measurements differ from the inspection')
    data = read(folder / 'trial/results.json')
    return {name: drag_intervals(data[name]['events']) for name in ('first', 'repeat', 'noExport')}


def review(folder):
    def read(name):
        return json.loads((folder / name).read_text(encoding='utf-8-sig'))

    plan = read('plan.json')
    if plan['probe'] != 'inspection' or not plan['record'] or not plan.get('phases'):
        raise ValueError('requires a recorded inspection with paint phases')
    trial = read('trial/results.json')
    if read('status.json')['exit'] != 0 or trial['plan'] != plan:
        raise ValueError('failed inspection or mismatched plan')
    events = read_events(folder / 'trial/progress.bin')
    validate_progress(events, read('progress.json'))
    visits = review_events(events, plan)
    summary = read('summary.json')
    if visits != summary['visits'] or len(events) != summary['events']:
        raise ValueError('stored visit measurements differ from trace')
    streams = {}
    for event in events:
        streams.setdefault(event['serial'], []).append(event)
    output = {}
    for name, visit in visits.items():
        begin, end = trial[name + 'Begin'], trial[name + 'End']
        if any(sample[k] != summary['identity'][k] for sample in (begin, end)
               for k in ('pid', 'generation', 'epoch', 'item', 'entry')):
            raise ValueError('playback identity changed during comparison')
        items = controls(visit, streams, trial['viewportWidthPx'])
        if not all(begin['us'] <= r['dispatchUs'] <= r['swapUs'] <= end['us'] for r in items):
            raise ValueError('control outside visit')
        output[name] = items
    return output


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path, help='one completed inspection')
    parser.add_argument('--drag', action='store_true',
                        help='review drag intervals with or without optional paint phases')
    args = parser.parse_args()
    print(json.dumps(review_drag(args.folder) if args.drag else review(args.folder), indent=2))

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
    parser.add_argument('folder', type=Path, help='one completed inspection with --phases')
    args = parser.parse_args()
    print(json.dumps(review(args.folder), indent=2))

"""Read finite GUI traces and relate late dispatch, responses and heartbeat gaps."""
import math
from statistics import median
import struct

HEADER = struct.Struct('<ii')
EVENT = struct.Struct('<qqii24s')
CAPACITY = 196608
PERIOD = 16000


def progress(file):
    file.seek(0)
    head = file.read(HEADER.size)
    if len(head) < HEADER.size:
        return None
    count, lost = HEADER.unpack(head)
    if not 0 < count <= CAPACITY:
        return None
    file.seek(HEADER.size + (count - 1) * EVENT.size)
    us, _, seq, _, tag = EVENT.unpack(file.read(EVENT.size))
    return count, lost, us, seq, tag.rstrip(b'\0').decode('ascii')


def validate_progress(rows, observations):
    """A sampled event must match the immutable prefix visible to the other process."""
    if not observations:
        raise ValueError('missing external progress')
    last_time, last_count = 0, 0
    for when, count, lost, us, serial, name in observations:
        if (not math.isfinite(when) or when <= last_time or not 0 < count <= len(rows)
                or count < last_count or lost):
            raise ValueError('bad progress clock, count or overrun')
        row = rows[count - 1]
        if (us, serial, name) != (row['us'], row['serial'], row['name']):
            raise ValueError('event does not match the published prefix')
        last_time, last_count = when, count


def read_events(path):
    with path.open('rb') as file:
        count, lost = HEADER.unpack(file.read(HEADER.size))
        if lost or not 3 <= count <= CAPACITY:
            raise ValueError('empty, overrun or incomplete event buffer')
        values = file.read(count * EVENT.size)
    if len(values) != count * EVENT.size:
        raise ValueError('truncated event buffer')
    rows = []
    previous = -1
    current = 0
    for us, plan, seq, value, tag in EVENT.iter_unpack(values):
        name = tag.rstrip(b'\0').decode('ascii')
        if (not name or us < previous or seq != current + int(plan >= 0)):
            raise ValueError(f'bad event clock or serial at {name} {seq}')
        rows.append(dict(us=us, name=name, serial=seq, value=value, plan=plan))
        current, previous = seq, us
    if (rows[0]['name'] != 'start' or rows[-1]['name'] != 'done' or not current
            or any(r['name'] in ('done', 'start') for r in rows[1:-1])):
        raise ValueError('missing start, input or completion')
    return rows


def timings(values):
    if not values:
        return dict(n=0)
    return dict(n=len(values), median=median(values), maximum=max(values),
                **(dict(p95=sorted(values)[math.ceil(len(values) * .95) - 1])
                   if len(values) >= 20 else dict(values=values)))


def intervals(events):
    return [b['us'] - a['us'] for a, b in zip(events, events[1:])]


def segments(events, end):
    """Return non-overlapping stage durations up to a particular target, in microseconds."""
    start = events[0]['us']
    stage = 'handler'
    spans = {}
    for event in events[1:]:
        if event['us'] > end:
            break
        name = event['name']
        if name == 'returned' and stage != 'handler':
            # Synchronous painting can finish before the handler returns.
            continue
        next_stage = {'returned': 'wait', 'paint': 'paint', 'renderBegin': 'render', 'renderEnd': 'paint',
                      'reuse': 'paint', 'copyBegin': 'copy', 'copyEnd': 'paint', 'compose': 'compose',
                      'swap': 'wait'}.get(name)
        if not next_stage:
            continue
        spans[stage] = spans.get(stage, 0) + event['us'] - start
        start, stage = event['us'], next_stage
    spans[stage] = spans.get(stage, 0) + end - start
    return spans


def response_gap(left, right):
    dispatch = right['dispatchUs'] - left['dispatchUs']
    duration = right['targetUs'] - left['targetUs']
    if (right['serial'] <= left['serial'] or dispatch < 0 or duration < 0
            or duration != dispatch + right['responseUs'] - left['responseUs']):
        raise ValueError('wrong adjacent response clock')
    return dispatch, duration


def anomalies(hits):
    """One stall may postpone several different notifications. Keep all the observations."""
    groups = []
    for hit in sorted(hits, key=lambda h: (h['fromUs'], h['toUs'])):
        if not groups or groups[-1]['toUs'] <= hit['fromUs']:
            groups.append(dict(id=len(groups) + 1, fromUs=hit['fromUs'], toUs=hit['toUs'], observations=[]))
        item = groups[-1]
        item['toUs'] = max(item['toUs'], hit['toUs'])
        item['observations'].append(hit)
    return groups


def action_sequence(plan, visit):
    if plan['probe'] == 'navigation':
        return ['open'] + ['move'] * 80 + ['recall'] * 12 + ['preview', 'restore']
    if plan['probe'] == 'inspection':
        def actual(label):
            return [label, label + 'Again', label + 'Reset']
        return (actual('fit') + actual('offset') + ['pin', 'step', 'whole', 'live', 'split']
                + ['move'] * 80 + ['edge'] * 4 + ([] if visit == 'noExport' else ['save']) + ['clear']
                + actual('half'))
    if plan['selection']:
        return ['press'] + ['move'] * 36 + ['release', 'preview', 'restore', 'undo']
    return ['wheel'] * 8 + ['press'] + ['move'] * 80 + ['release', 'preview', 'restore']


def playing(plan):
    return plan['scenario'] == '4k-playing' or plan['scenario'] == '4k' and plan['probe'] != 'inspection'


def video_intervals(rows):
    """A re-composition of the current buffer is not the next video frame.

    Here all playing cases use the same 30 fps fixture at 1x. Buffer revisions
    identify rendering updates, not decoded PTS or on-screen scanout.
    """
    swaps = [row for row in rows if row['name'] == 'swap']
    frames = []
    for row in swaps:
        if row['value'] <= 0 or frames and row['value'] < frames[-1]['value']:
            raise ValueError('missing or reset video buffer revision')
        if not frames or row['value'] != frames[-1]['value']:
            frames.append(row)
    # The first observed swap might have re-used a frame preceding the visit.
    advances = frames[1:]
    if len(advances) < 2:
        raise ValueError('no confirmed pair of new video frames')
    hits = []
    for left, right in zip(advances, advances[1:]):
        if (right['us'] - left['us']) * 30 >= 2_000_000:
            hits.append(dict(kind='videoGap', stage='unknown', fromUs=left['us'], toUs=right['us'],
                             serial=right['serial'], revisions=[left['value'], right['value']]))
    return dict(swaps=len(swaps), updates=len(advances), repeated=len(swaps) - len(frames),
                skipped=frames[-1]['value'] - frames[0]['value'] - len(advances),
                elapsedUs=advances[-1]['us'] - advances[0]['us'], gaps=timings(intervals(advances)),
                overTwoPeriods=len(hits), hits=hits)


def review_visit(rows, plan):
    """Match gestures to their changed crop, rendered column or navigation image."""
    nav = plan['probe'] == 'navigation'
    comparison = plan['probe'] == 'inspection'
    selection = plan.get('selection', False)
    paused = not playing(plan)
    events = {}
    actions = []
    beats, hits = [], []
    for row in rows:
        if row['name'] == 'tick':
            beats.append(row)
        if row['plan'] >= 0:
            actions.append(row)
        if actions:
            events.setdefault(row['serial'], []).append(row)
    if not actions or len(beats) < 3:
        raise ValueError('missing gestures or heartbeat')
    moves = [r for r in actions if r['name'] == 'move']
    if len(moves) != (36 if selection else 80) or any(
            b['plan'] - a['plan'] != PERIOD for a, b in zip(moves, moves[1:])):
        raise ValueError('missing move or different motion plan')
    if [r['name'] for r in actions] != action_sequence(plan, rows[0]['name']):
        raise ValueError('missing or reordered actions')
    detail = {}
    if plan.get('phases'):
        from interaction_timing import comparison as columns, opening
        if nav:
            detail['navigation'] = opening(events[actions[0]['serial']], paused and plan['mode'] == 'image')
        elif comparison:
            detail['divider'] = columns(moves, events)
            # Additional window signals stay separate from the established
            # column and input criteria. Never bridge an unmatched move.
            signals = []
            for item in detail['divider']:
                for key, limit in (('swapGapUs', 25000), ('responseUs', 50000)):
                    if item.get(key, 0) >= limit:
                        signals.append(dict(kind=key, serial=item['serial'], fromUs=item['swapUs']-item[key],
                                            toUs=item['swapUs'], stagesUs=item['stagesUs']))
            detail['windowStalls'] = anomalies(signals)
        else:
            raise ValueError('unknown interaction phases')
    responses, merged, unchanged = [], [], []
    seen_wheel = False
    for action in actions:
        serial, name, at = action['serial'], action['name'], action['us']
        stream = events[serial]
        if sum(r['name'] == 'returned' for r in stream) != 1:
            raise ValueError(f'missing or extra handler return after {serial}')
        expected = []
        if name == 'move':
            expected = ['column' if comparison else 'outline' if selection else 'target']
        elif name in ('preview', 'restore', 'recall', 'undo') or selection and name == 'release':
            expected = ['target']
        elif name == 'open':
            expected = ['map']
            if paused and plan['mode'] == 'image':
                expected.append('image')
        elif name == 'wheel' and not seen_wheel:
            seen_wheel = True
            expected = ['target']
            stream = [r for r in rows if r['us'] >= at and r['serial'] <= serial + 7]
        elif name in ('split', 'edge'):
            expected = ['column']
        elif name == 'whole':
            expected = ['wholePaint']
        elif name in ('fit', 'offset', 'half'):
            if any(r['name'] == 'view' for r in stream):
                expected = ['target']

        for tag in expected:
            terminal = next((r for r in stream if r['name'] == tag
                             or tag == 'map' and r['name'] == 'image'), None)
            if terminal is None:
                if name != 'move':
                    raise ValueError(f'missing {name} response at {serial}')
                if (nav or comparison or selection or any(r['name'] == 'view' for r in stream)):
                    merged.append(serial)
                else:
                    unchanged.append(serial)
                continue
            if name in ('move', 'edge', 'recall') and (nav or comparison) and terminal['value'] != action['value']:
                raise ValueError(f'wrong response at {serial}')
            stop = terminal['us']
            if tag == 'image' and 'navigation' in detail:
                # Keep the old endpoint at paint entry. Paint duration is separate.
                phases = {k: v for k, v in detail['navigation']['stagesUs'].items() if k != 'paint'}
            else:
                phases = segments(stream, stop)
            if sum(phases.values()) != stop - at or min(phases.values()) < 0:
                raise ValueError('inconsistent response time')
            result = dict(serial=serial, action=name if name != 'open' else tag, dispatchUs=at, targetUs=stop,
                          responseUs=stop - at, lateUs=at - action['plan'], stages=phases)
            responses.append(result)
            if result['responseUs'] >= 50000:
                dominant = max(phases, key=phases.get)
                hits.append(dict(kind='response', fromUs=at, toUs=stop, stage=dominant, serial=serial,
                                 action=result['action']))
    matched = [r for r in responses if r['action'] == 'move']
    if len(matched) < 2 or len(matched) + len(merged) + len(unchanged) != len(moves):
        raise ValueError('incomplete move accounting')
    dispatch_intervals = intervals(moves)
    target_intervals = []
    for left, right in zip(matched, matched[1:]):
        dispatch, duration = response_gap(left, right)
        target_intervals.append(duration)
        if paused and duration >= 25000:
            combined = right['serial'] != left['serial'] + 1
            dominant = max(right['stages'], key=right['stages'].get)
            stage = 'merged' if combined else 'dispatch' if dispatch >= 25000 else dominant
            hits.append(dict(kind='targetGap', stage=stage, fromUs=left['targetUs'], toUs=right['targetUs'],
                             left=left, right=right, dispatchUs=dispatch, merged=combined))
    if paused:
        for a, b in zip(moves, moves[1:]):
            if b['us'] - a['us'] >= 25000:
                hits.append(dict(kind='dispatchGap', fromUs=a['us'], toUs=b['us'],
                                 stage='dispatch', serial=b['serial']))
    times = [rows[0], *beats, rows[-1]]
    for a, b in zip(times, times[1:]):
        if b['us'] - a['us'] >= 50000:
            hits.append(dict(kind='heartbeat', stage='unknown', fromUs=a['us'], toUs=b['us'], serial=b['serial']))
    video = video_intervals(rows) if not paused else None
    if video:
        hits.extend(video['hits'])
    return dict(actions=len(actions), moves=len(moves), matched=len(matched), merged=merged, unchanged=unchanged,
                video=video,
                responses=responses, stalls=anomalies(hits), dispatch=timings(dispatch_intervals),
                target=timings(target_intervals), response=timings([v['responseUs'] for v in matched]),
                heartbeat=timings(intervals(times)), firstMoveUs=matched[0]['targetUs'] - moves[0]['us'],
                slowest=max(responses, key=lambda r: r['responseUs']), **detail)


def review_events(rows, plan):
    labels = ['first', 'repeat'] + (['noExport'] if plan['probe'] == 'inspection' else [])
    visits = [(i, r['name']) for i, r in enumerate(rows) if r['name'] in labels]
    if [v[1] for v in visits] != labels or rows[visits[0][0]]['us'] - rows[0]['us'] < 2_000_000:
        raise ValueError('wrong visit sequence or missing leading context')
    result = {}
    for i, (start, label) in enumerate(visits):
        end = visits[i + 1][0] if i + 1 < len(visits) else len(rows)
        finish = [i for i in range(start, end) if rows[i]['name'] == 'visitEnd']
        if len(finish) != 1 or any(r['plan'] >= 0 for r in rows[finish[0]:end]):
            raise ValueError('missing visit boundary or action outside observation window')
        result[label] = review_visit(rows[start:finish[0] + 1], plan)
    if rows[-1]['us'] - rows[finish[0]]['us'] < 2_000_000:
        raise ValueError('missing trailing context')
    return result


def event_gap(rows, start, end, observations=()):
    """Locate an interval between callbacks. Its cause is not inferred from the callback names."""
    if not rows or not rows[0]['us'] <= start < end <= rows[-1]['us']:
        raise ValueError('gap outside recorded interval')
    duration, index = max((right['us'] - left['us'], i)
                          for i, (left, right) in enumerate(zip(rows, rows[1:]), 1)
                          if left['us'] < end and right['us'] > start)
    if observations:
        validate_progress(rows, observations)
    seen = [s[0] for s in observations if s[1] == index]
    return dict(durationUs=duration, count=index, before=rows[index - 1], after=rows[index], samples=seen)


def incident_context(rows, plan, visit, number, observations=(), *, window=False):
    visits = review_events(rows, plan)
    hits = visits[visit].get('windowStalls' if window else 'stalls', [])
    if not 1 <= number <= len(hits):
        raise ValueError('unknown episode')
    hit = hits[number - 1]
    start, end = hit['fromUs'], hit['toUs']
    for obs in hit['observations']:
        start = min(start, obs.get('left', {}).get('dispatchUs', start))
        end = max(end, obs.get('right', {}).get('targetUs', end))
    left, right = start - 2000000, end + 2000000
    prior = max((i for i, r in enumerate(rows) if r['us'] <= left), default=0)
    following = next((i for i, r in enumerate(rows) if r['us'] >= right), len(rows) - 1)
    return dict(visit=visit, episode=hit, beforeUs=start - rows[prior]['us'], afterUs=rows[following]['us'] - end,
                longestGap=event_gap(rows, hit['fromUs'], hit['toUs'], observations),
                events=rows[prior:following + 1])


if __name__ == '__main__':
    import argparse
    import json
    from pathlib import Path

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path, help='single recorded trial directory with plan.json')
    parser.add_argument('visit', choices=('first', 'repeat', 'noExport'))
    parser.add_argument('number', type=int, help='1-based incident number within this visit')
    parser.add_argument('output', type=Path)
    parser.add_argument('--window', action='store_true', help='use a divider window episode from --phases')
    args = parser.parse_args()
    config = json.loads((args.folder / 'plan.json').read_text(encoding='utf-8'))
    events = read_events(args.folder / 'trial/progress.bin')
    progress_path = args.folder / 'progress.json'
    observations = json.loads(progress_path.read_text(encoding='utf-8')) if progress_path.is_file() else []
    data = incident_context(events, config, args.visit, args.number, observations, window=args.window)
    with args.output.open('x', encoding='utf-8') as stream:
        json.dump(data, stream, ensure_ascii=False, indent=2)
    print(len(data['events']), 'events', data['beforeUs'], 'us before,', data['afterUs'], 'us after')

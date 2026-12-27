"""Align the event client and GUI clocks for single-request media reopens."""
from bisect import bisect_left, bisect_right


def largest_gap(ticks, start, end):
    """Include intervals overlapping the operation. Do not truncate the ends of a gap."""
    nearby = ticks[max(0, bisect_right(ticks, start) - 1):bisect_left(ticks, end) + 1]
    return max(([b - a, a, b] for a, b in zip(nearby, nearby[1:])), default=None)


COUNTERS = ('cpuUs', 'reads', 'readBytes', 'writes', 'writeBytes')


def activity(events):
    samples = []
    for e in events:
        if 'process' not in e and e['event'] not in ('start-file', 'end-file', 'file-loaded'):
            continue
        current = e.get('process', {})
        if any(type(current.get(k)) is not int or current[k] < (samples[-1][k] if samples else 0)
               for k in COUNTERS):
            raise ValueError('missing or reset process activity')
        samples.append(dict(us=e['observedUs'], **current))
    return samples


def load_timing(rows, loads):
    plan = rows[0]
    timelines = [r for r in rows if r['kind'] == 'timeline']
    count = plan['rounds']
    if (plan['mode'] not in ('single', 'reload') or plan['timing'] not in ('events', 'verbose')
            or plan['release'] != 'short' or plan.get('playMs') or len(loads) != count + 1
            or [r['round'] for r in timelines] != [*range(0, count + 1, 4), -1]
            or len({r['pid'] for r in timelines}) != 1 or timelines[0]['pid'] <= 0):
        raise ValueError('invalid load timing checkpoints')
    beats, worker = [], []
    for batch in timelines:
        beats.extend(batch['beats'])
        worker.extend(batch['events'])
        if (not batch['beats'] or not batch['events'] or beats[-1] > batch['us']
                or worker[-1]['observedUs'] > batch['us']):
            raise ValueError('missing or invalid timestamps')
    clocks = [r['observedUs'] for r in worker]
    if (len(beats) < 2 or beats != sorted(set(beats)) or clocks != sorted(clocks)
            or min(beats[0], clocks[0]) < 0):
        raise ValueError('load timing clock went backwards')
    if (loads[0]['startUs'] - max(beats[0], clocks[0]) < 2_000_000
            or min(beats[-1], clocks[-1]) - loads[-1]['swapUs'] < 2_000_000):
        raise ValueError('incomplete two-second load context')
    starts, loaded, ended = [], [], []
    current = -1
    for event in worker:
        name = event['event']
        if name == 'start-file':
            starts.append(event)
            current = event['entry']
        if current != event['entry']:
            raise ValueError('unattributed engine event')
        if name == 'file-loaded':
            loaded.append(event)
        if name == 'end-file':
            if event['ended'] != current or event['error'] < 0:
                raise ValueError('unexpected end-file entry or error')
            ended.append(event)
    expected = [r['entry'] for r in loads]
    if (any([r['entry'] for r in group] != expected for group in (starts, loaded))
            or [r['entry'] for r in ended] != expected[:-1]
            or (plan['timing'] == 'verbose') != any(e['event'] == 'log-message' for e in worker)):
        raise ValueError('wrong load, end or log sequence')

    counters = activity(worker)
    collected = [p['us'] for p in counters]
    timings = []
    for n, row in enumerate(loads):
        request, swap = row['startUs'], row['swapUs']
        begin, ready = starts[n]['observedUs'], loaded[n]['observedUs']
        end = ended[n - 1]['observedUs'] if n else None
        if not request <= begin <= ready or n and not request <= end <= begin:
            raise ValueError(f'engine event outside load {n}')
        first = bisect_left(collected, request)
        last = bisect_right(collected, swap)
        # Only subtract samples inside this operation. The coverage timestamps
        # disclose the unsampled margins, including a possible worker stall.
        changes = None
        if last - first >= 2:
            left, right = counters[first], counters[last - 1]
            changes = dict(fromUs=left['us'], toUs=right['us'], samples=last - first,
                           **{k: right[k] - left[k] for k in COUNTERS})
        # Worker and GUI notifications may be scheduled in either order.
        # Signed differences are observation offsets, not a sequence of blocking calls.
        timings.append(dict(round=n, entry=row['entry'], generation=row['generation'], totalUs=swap - request,
                            activity=changes, submitUs=row['submitUs'] - request, submitToEndUs=end - row['submitUs'] if n else None,
                            endToStartUs=begin - end if n else None, submitToStartUs=begin - row['submitUs'],
                            startToReadyUs=ready - begin, readyToGuiUs=row['loadedUs'] - ready,
                            guiToRenderUs=row['renderUs'] - row['loadedUs'], renderToSwapUs=swap - row['renderUs'],
                            guiGap=largest_gap(beats, request, swap), workerGap=largest_gap(clocks, request, swap)))
    return dict(pid=timelines[0]['pid'], beats=len(beats), events=len(worker), samples=timings,
                atLeastOneSecond=[r['round'] for r in timings if r['totalUs'] >= 1_000_000])

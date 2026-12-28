"""Keep unconfirmed paths and fallback cases out of both performance populations."""
from math import isfinite
from pathlib import Path

from switch_memory import intervals, validate_checkpoints
from trace_evidence import decoder, increment, validate_loads
from stall_events import timings

HW = 'd3d11va-copy'
BURST = [5, 0, 4, 1, 3, 2, 0, 5, 1, 4]


def select(rows, kind):
    return [r for r in rows if r['kind'] == kind]


def one(rows, kind):
    found = select(rows, kind)
    if len(found) != 1:
        raise ValueError(f'expected one {kind} record')
    return found[0]


def restored_paths(rows, events, last):
    """Ignore empty values while the old device is gone, and check each restored picture."""
    changes = select(rows, 'rebuilt')
    images = [item for item in select(rows, 'image') if item['name'].startswith('context-')]
    if len(changes) != 2 or len(images) != 2:
        raise ValueError('missing context restoration')
    values = []
    for i, (point, picture) in enumerate(zip(changes, images), 1):
        if (point['pass'] != i or point['previous'] != last['entry'] or point['entry'] != picture['entry']
                or picture['name'] != f'context-{i}' or picture['epoch'] <= last['epoch']
                or picture['entry'] <= last['entry'] or picture['generation'] != last['generation']
                or picture['item'] != last['item'] or not last['us'] < point['startUs'] <= point['readyUs']
                or not point['readyUs'] <= point['us'] <= picture['us']):
            raise ValueError('incorrect renderer change')
        life = [e['event'] for e in events if e['entry'] == picture['entry']
                and e['event'] in ('start-file', 'file-loaded')]
        if life != ['start-file', 'file-loaded']:
            raise ValueError('unattributed context reload')
        values.extend((point['decoder'], picture['decoder']))
        values.extend(e['decoder'] for e in events if e['event'] == 'property-change'
                      and e['entry'] == picture['entry'] and point['readyUs'] <= e['observedUs'] <= picture['us'])
        last = picture
    return values


def lookup_costs(load):
    """Keep work after the first matching swap out of the opening latency."""
    keys = ('swapUs', 'swapQueryUs', 'swapReadUs', 'readyUs', 'pathReadUs', 'decoderReadUs', 'us')
    times = [load.get(k) for k in keys]
    if any(type(t) is not int or t < 0 for t in times) or times != sorted(times):
        raise ValueError('incomplete or reordered property reads after swap')
    stages = ('picture', 'atSwap', 'wait', 'path', 'decoder', 'record')
    return {k: b - a for k, a, b in zip(stages, times, times[1:])}


def window(rows):
    plan = rows[0]
    request = one(rows, 'request')
    mode = plan['mode']
    if request['requested'] != plan['requested']:
        raise ValueError('changed request')
    simulated = plan.get('injection') == 'reject'
    if simulated:
        if mode != 'failure' or not request['simulated'] or request['code'] >= 0 or request['setting'] != 'no':
            raise ValueError('bad refusal test')
    elif request['code'] != 0 or request['setting'] != request['requested']:
        raise ValueError('decoder request not accepted')
    events = one(rows, 'decoderEvents')['changes']
    if (not events or any(b['observedUs'] < a['observedUs'] for a, b in zip(events, events[1:]))
            or not any(e['event'] == 'property-change' and e.get('decoder') for e in events)):
        raise ValueError('no actual decoder observations')
    names = [Path(p).name for p in plan['media']]
    order, skips = [0], {}
    if mode == 'stream':
        order = [0, 0]
    if mode == 'switch':
        order = plan['order']
        if not plan['stress']:
            skips = {5: 1}
    if mode == 'failure':
        order, skips = [0, 1], {1: 2}
        if [one(rows, kind)['generation'] for kind in ('audio', 'broken')] != [2, 3]:
            raise ValueError('missing non-video loads')
    loads = validate_loads(rows, [(names[k], 1) for k in order], interrupted=skips)
    observations = []
    for i, load in enumerate(loads):
        if Path(load['path']) != Path(plan['media'][order[i]]):
            raise ValueError('same filename in another directory')
        life = [e['event'] for e in events if e['entry'] == load['entry']
                and e['event'] in ('start-file', 'file-loaded')]
        if life != ['start-file', 'file-loaded']:
            raise ValueError('missing or duplicate start or file-loaded event for this entry')
        end = loads[i + 1]['startUs'] if i + 1 < len(loads) else rows[-1]['us']
        # A stop or a deliberately audio-only load ends the previous video interval.
        if mode in ('switch', 'failure', 'images'):
            kinds = ('switch', 'checkpoint', 'settle') if mode == 'switch' else ('image',)
            end = max([load['us']] + [r['us'] for r in rows if r['kind'] in kinds and r['entry'] == load['entry']])
        observations.extend((load['swapDecoder'], load['decoder']))
        observations.extend(e['decoder'] for e in events if e['event'] == 'property-change'
                            and e['entry'] == load['entry'] and load['swapUs'] <= e['observedUs'] <= end)
    if mode in ('failure', 'images'):
        observations.extend(restored_paths(rows, events, loads[-1]))
    environments = select(rows, 'environment')
    if len(environments) != (2 if mode == 'stream' else 1):
        raise ValueError('unexpected number of playback environments')
    for env in environments:
        observations.append(env['hwdec'])
        if 'format' in env:
            observations.append(env['format']['decoder'])
    for row in rows:
        if row['kind'] in ('sample', 'switch', 'image', 'before', 'reference', 'checkpoint', 'settle'):
            observations.append(row['decoder'])
        if row['kind'] == 'seek':
            observations += [row['decoderBefore'], row['decoderAfter']]
        if row['kind'] == 'play':
            observations.append(row['format']['decoder'])
    path = decoder(plan['requested'], observations)
    return dict(path=path, observations=len(observations), loads=len(loads),
                fallback=('mixed' if HW in observations else 'software-only') if path == 'fallback' else None,
                warnings=[e for e in events if e['event'] == 'log-message'],
                loadUs=[r['swapUs'] - r['startUs'] for r in loads],
                lookupUs=[lookup_costs(r) for r in loads])


def gpu_activity(samples, count, enabled):
    """Preserve individual engines. Utilization percentages cannot be summed across engines."""
    import math
    import re
    from gpu_memory import gpu_usage

    usage = gpu_usage(samples, enabled)
    if not enabled:
        if any('engines' in row or 'queryEndUs' in row for row in samples):
            raise ValueError('extra engine data in a timed run')
        return None
    if len(samples) != 2 * (count + 1):
        raise ValueError('missing GPU samples')
    observed = None
    times, rates = [], {}
    prefix = f"pid_{usage['pid']}_luid_"
    for i, row in enumerate(samples):
        if not row['sampleUs'] <= row['queryEndUs'] <= row['us']:
            raise ValueError('GPU sample outside trace')
        times.append(row['queryEndUs'] - row['sampleUs'])
        data = row['engines']
        if i % (count + 1) == 0:
            if data != {}:
                raise ValueError('expected an initial PDH sample without a rate')
            continue
        if not isinstance(data, dict) or not data or observed is not None and set(data) != observed:
            raise ValueError('missing or changed engine')
        observed = set(data)
        for key, value in data.items():
            name = re.fullmatch(prefix + r'(0x[\da-f]{8}_0x[\da-f]{8})_phys_0_eng_\d+_engtype_(.+)', key)
            if (not name or name[1] not in usage['devices'] or type(value) not in (float, int)
                    or not math.isfinite(value) or value < 0):
                raise ValueError('different process, adapter, node or invalid rate')
            rates.setdefault(key, []).append(value)
    if not rates:
        raise ValueError('no engines')
    return dict(**usage, queryUs=timings(times), rates=rates)


def pending_updates(samples, play):
    """Require a later submitted frame for every notification awaiting paint."""
    frames, following = play['swaps'], play['following']
    if bool(following) != samples[-1]['pending'] or len(following) not in (0, 2):
        raise ValueError('wrong final pending-frame evidence')
    waits = []
    for row in samples:
        count = row['swaps']
        if (type(row['pending']) is not bool or type(count) is not int or not 0 <= count <= len(frames)
                or (count and (frames[count-1][0] > row['sampleUs'] or frames[count-1][1] > row['revision']))
                or (count < len(frames) and frames[count][0] < row['sampleUs'])):
            raise ValueError('sample does not match the submitted frame sequence')
        if row['pending']:
            witness = frames[count] if count < len(frames) else following
            if (not witness or not row['us'] <= witness[0] <= play['us'] or witness[1] <= row['revision']):
                raise ValueError('no later submitted frame after a pending update')
            waits.append(witness[0] - row['sampleUs'])
    return waits


def stream(rows):
    plan = rows[0]
    samples = select(rows, 'sample')
    count = plan['samples']
    if (len(samples) != 2 * (count + 1) or count != (120 if plan['fps'] == 60 else 24)
            or plan['warmupMs'] != (2000 if count == 120 else 1000) or len(select(rows, 'play')) != 2):
        raise ValueError('wrong streaming budget')
    result = {}
    environments = select(rows, 'environment')
    framesizes = ('width', 'height', 'viewportWidthPx', 'viewportHeightPx')
    if (len(environments) != 2 or len(select(rows, 'load')) != 2
            or any(environments[0][k] <= 0 or environments[0][k] != environments[1][k] for k in framesizes)):
        raise ValueError('missing open or inconsistent output geometry')
    for i, label in enumerate(('first', 'replay')):
        batch = samples[i * (count + 1):(i + 1) * (count + 1)]
        start, stop = batch[0], batch[-1]
        env = environments[i]
        load = select(rows, 'load')[i]
        play = select(rows, 'play')[i]
        cpu = increment(start, stop, 'cpu100ns')
        elapsed = stop['sampleUs'] - start['sampleUs']
        seconds = elapsed / 1e6
        advanced = stop['position'] - start['position']
        if (type(env['processors']) is not int or env['processors'] <= 0
                or not isfinite(env['refreshHz']) or env['refreshHz'] <= 0
                or elapsed < 250000 * count or abs(advanced - seconds) > .5 or not cpu or env['pass'] != i
                or play['pass'] != i or not (load['us'] <= env['us'] < start['sampleUs'] < stop['us'] <= play['us'])
                or start['sampleUs'] - env['us'] < plan['warmupMs'] * 1000
                or (env['width'], env['height']) != (plan['width'], plan['height'])
                or any(r[k] != env[k] for r in batch for k in framesizes)
                or [r['sample'] for r in batch] != list(range(count + 1))
                or any(r[k] != load[k] for r in batch for k in ('entry', 'generation', 'epoch'))
                or any(r['sampleUs'] > r['us'] for r in batch)
                or any(type(r[k]) is not int or r[k] <= 0 for r in batch for k in ('workingSet', 'privateBytes'))):
            raise ValueError(f'{label}: missing samples, changed identity or wrong run time')
        for a, b in zip(batch, batch[1:]):
            for key in ('frame-drop-count', 'decoder-frame-drop-count', 'cpu100ns', 'revision', 'position', 'sampleUs'):
                increment(a, b, key)
            if b['sampleUs'] - a['sampleUs'] < 250000 or b['sampleUs'] < a['us']:
                raise ValueError('overlapping or short streaming interval')
        frames = play['swaps']
        if (len(frames) < 2 or start['swaps'] or stop['swaps'] != len(frames)
                or any(b[0] <= a[0] or b[1] <= a[1] for a, b in zip(frames, frames[1:]))
                or not (start['sampleUs'] <= frames[0][0] < frames[-1][0] <= stop['sampleUs'])
                or frames[0][1] <= start['revision'] or frames[-1][1] > stop['revision']):
            raise ValueError('unmatched swap or revision reset')
        waits = pending_updates(batch, play)
        beats = [start['sampleUs'], *play['heartbeat'], stop['sampleUs']]
        if len(beats) < 3 or any(type(t) is not int for t in beats) or beats != sorted(beats):
            raise ValueError('missing heartbeat')
        period = 1e6 / min(env['refreshHz'], plan['fps'])
        gaps = [b[0] - a[0] for a, b in zip(frames, frames[1:])]
        slow = [(a[0], b[0]) for a, b in zip(frames, frames[1:]) if b[0] - a[0] >= 2 * period]
        drops = {k: increment(start, stop, k) for k in ('frame-drop-count', 'decoder-frame-drop-count')}
        result[label] = dict(elapsed=seconds, advance=advanced, cpuPct=100 * cpu / 10 / elapsed / env['processors'],
                             firstUs=load['swapUs'] - load['startUs'], fileUs=load['loadedUs'] - load['startUs'],
                             renderUs=load['renderUs'] - load['startUs'], swaps=len(frames), fps=len(frames) / seconds,
                             pending=len(waits), pendingWaitUs=waits, gapsUs=timings(gaps), slow=slow, periodUs=period, longestIndex=gaps.index(max(gaps)),
                             heartbeatUs=timings([b - a for a, b in zip(beats, beats[1:])]),
                             drops=drops, dropsPerMinute={k: v * 60 / seconds for k, v in drops.items()},
                             memory={k: timings([r[k] / 1048576 for r in batch]) for k in ('workingSet', 'privateBytes')})
    return result


def submitted_targets(row, load, fps):
    """Reconcile UI inputs, accepted signals, actual command targets and the final completion."""
    inputs, commands = row['dispatched'], row['commands']
    requests = row['requests']
    if (not inputs or not commands or len(inputs) != len(requests)
            or any(not start <= stamp <= end or goal != accepted
                   for (_, start, end, goal), (stamp, accepted) in zip(inputs, requests))
            or row['epoch'] != load['epoch']):
        raise ValueError('missing, changed or unaccepted seek')
    previous = request = 0
    for stamp, number, name, goal, generation, epoch, index in commands:
        if (not name.startswith('seek ') or (generation, epoch) != (load['generation'], load['epoch'])
                or not previous < index <= len(inputs) or request >= number
                or goal != inputs[index - 1][3] or stamp < requests[index - 1][0]
                or index < len(inputs) and stamp > inputs[index][1]):
            raise ValueError('unattributed seek submission')
        previous, request = index, number
    command = commands[-1][0]
    final = [(us, pos) for us, pos in row['settled'] if us >= row['issuedUs']]
    if (previous != len(inputs) or len(final) != 1 or final[0][0] != row['settledUs']
            or not command <= final[0][0] <= row['us']
            or any(row[k] < command or row[k] > row['us']
                   for k in ('matchUs', 'restartUs', 'positionUs', 'resumedUs') if k in row)):
        raise ValueError('response not attributable to final command')
    confirmed = [*final, *((t, pos) for t, pos, done in row['progress'] if done), (row['us'], row['position'])]
    for t, pos in confirmed:
        advance = ((t - command) / 1e6 + 1 / fps) if row['playing'] else 0
        if not isfinite(pos) or not -.00001 < pos - row['target'] < advance + .00001:
            raise ValueError('stale application position after completion')
    if any(t > u or pos > other + .00001 for (t, pos), (u, other) in zip(confirmed, confirmed[1:])):
        raise ValueError('obsolete position after completion')
    return [s[-1] for s in commands]


def seek_endpoints(row, events):
    """Reconcile response timestamps with the observations used to compute them."""
    begin, end = row['issuedUs'], row['us']
    swaps, changes = row['swaps'], row['progress']
    if (any(not (begin <= t <= end and v > 0 and 0 <= difference <= 255) for t, v, difference in swaps)
            or any(t >= tt or v >= vv for (t, v, _), (tt, vv, _) in zip(swaps, swaps[1:]))
            or any(not begin <= t <= end or not isfinite(pos) or type(done) is not bool for t, pos, done in changes)
            or any(a[0] > b[0] for a, b in zip(changes, changes[1:]))):
        raise ValueError('invalid seek observation')
    target = row['target']
    match = next((t for t, _, difference in swaps if difference <= 1), None)
    applied = next((t for t, pos, _ in changes if abs(pos - target) < .00001), None)
    resumed = next((t for t, pos, _ in changes if match and row['playing'] and t >= match
                    and target < pos < target + 1), None)
    if (row.get('matchUs') != match or row.get('positionUs') != applied or row.get('resumedUs') != resumed
            or (not row['playing'] and (not match or not applied or abs(row['position'] - target) >= .00001
                or any(t > match and difference > 1 for t, _, difference in swaps)))):
        raise ValueError('missing, obsolete or mistimed final frame')
    # The independent mpv client reports the engine restart. Do not infer
    # it from a Qt position signal or the first frame of continued playback.
    if 'restartUs' in row and not any(e['event'] == 'playback-restart' and e['entry'] == row['entry']
                                     and e['observedUs'] == row['restartUs'] for e in events):
        raise ValueError('unconfirmed engine restart')


def seek(rows):
    plan = rows[0]
    targets = plan['targets']
    values = select(rows, 'seek')
    load = one(rows, 'load')
    if len(values) != 14 or len(targets) != 6:
        raise ValueError('missing destination')
    result = []
    for i, r in enumerate(values):
        playing = i >= 7
        fast = i % 7 == 6
        expected = [targets[k] for k in (BURST if fast else [i % 7])]
        inputs = r['dispatched']
        if (r['playing'] != playing or r['rapid'] != fast or r['target'] != expected[-1]
                or r['entry'] != load['entry'] or r['generation'] != load['generation']
                or r['paused'] == playing or not r['ready'] or r['pending'] or r['stale'] or r['after'] != 1
                or [v[3] for v in inputs] != expected or r['accepted'] != len(expected)
                or r['submitted'] != len(r['commands']) or not 1 <= r['submitted'] <= r['accepted']
                or r['issuedUs'] != inputs[-1][1] or r['settledUs'] < r['issuedUs']
                or any(b[0] - a[0] != 50000 or b[1] < a[2] for a, b in zip(inputs, inputs[1:]))):
            raise ValueError(f'unexpected response for seek {i}')
        indices = submitted_targets(r, load, plan['fps'])
        seek_endpoints(r, one(rows, 'decoderEvents')['changes'])
        latencies = {k: r[k] - r['issuedUs'] if k in r else None
                     for k in ('matchUs', 'positionUs', 'restartUs', 'resumedUs', 'settledUs')}
        if any(t is not None and t < 0 for t in latencies.values()):
            raise ValueError('response before final request')
        result.append(dict(playing=playing, rapid=fast, target=r['target'], submitted=r['submitted'],
                           coalesced=r['accepted'] - r['submitted'], submittedIndices=indices, **latencies))
    return result


def superseded_seeks(rows, loads, stress):
    # The new request supersedes the old seek before submitting its own
    # loadfile. Its predecessor may succeed in mpv but must be obsolete in Qt.
    pending, replies = select(rows, 'interrupted'), select(rows, 'superseded')
    indices = [] if stress else [3, 6]
    if len(pending) != len(indices) or len(replies) != len(indices):
        raise ValueError('missing seek supersession or reply')
    for i, old, reply in zip(indices, pending, replies):
        previous, current = loads[i - 1:i + 1]
        if (old['pending'] < 1 or reply['current'] is not False or type(reply['ok']) is not bool
                or old['entry'] != previous['entry'] or old['generation'] != previous['generation']
                or reply['generation'] != current['generation']
                or not previous['requestId'] < old['request'] == reply['request'] < current['requestId']
                or not previous['us'] <= old['us'] <= current['startUs'] <= reply['us'] <= current['submitUs']):
            raise ValueError('unrelated or late superseded seek reply')


def switch_samples(points, rest, loads, records):
    validate_checkpoints(points, len(records) - 1, records, rest)
    if (len(rest) != 1 or rest[0]['round'] != len(records) - 1
            or rest[0]['us'] - max(records[-1]['us'], points[-1]['us']) < 3000000):
        raise ValueError('incomplete settling period')
    for row in points + rest:
        i = row['round']
        if (any(row[k] != loads[i][k] for k in ('entry', 'generation', 'epoch'))
                or not row['paused'] or row['pending'] or row['errors'] or not abs(row['position']) < .00001
                or row['us'] < records[i]['us'] + 150000
                or (i + 1 < len(loads) and row['us'] >= loads[i + 1]['startUs'])
                or any(type(row[k]) is not int or row[k] <= 0
                       for k in ('workingSet', 'privateBytes', 'threads', 'handles'))):
            raise ValueError('invalid switch sample or stale pending request')


def switches(rows):
    plan = rows[0]
    loads = select(rows, 'load')
    records = select(rows, 'switch')
    stress = plan['stress']
    order = plan['order']
    original = len(plan['clips']) == 4 and not stress
    expected = [0] + [0, 1] * 48 if stress else [0, 1, 1, 2, 0, 2, 1, 0]
    if original:
        expected.extend([3, 1, 3, 0, 3])
    clips = [3, 4, 1, 0] if original else [3, 4, 1]
    if stress:
        clips = [1, 2] if plan['clip'] == 1 else [3, 4]
        names = ['switch-a.mp4', 'switch-b.mp4'] if clips[0] == 1 else ['avc-60.mp4', 'hevc-60.mp4']
        if [Path(s).name for s in plan['media']] != names:
            raise ValueError('wrong duration study files')
    if (order != expected or len(records) != len(order) or len(loads) != len(order)
            or plan['clips'] != clips
            or len(select(rows, 'stop')) != int(not stress)):
        raise ValueError('incomplete switching case')
    superseded_seeks(rows, loads, stress)
    if not stress:
        stop = one(rows, 'stop')
        if stop['generation'] != loads[4]['generation'] + 1 or not loads[4]['us'] <= stop['us'] <= loads[5]['startUs']:
            raise ValueError('missing stop before reopening')
    markers, returns = [], []
    for i, (r, load) in enumerate(zip(records, loads)):
        if (r['entry'] != load['entry'] or r['generation'] != load['generation'] or r['round'] != i
                or r['pending'] or r['errors'] or not abs(r['position']) < .00001
                or not r['audioMatched'] or r['subtitlePresent'] or int(r['audio']) <= 0
                or r['subtitle'] not in ('no', 'auto', '') or stress and i and r['elapsedUs'] < 350000):
            raise ValueError(f'wrong state after switching to {order[i]}')
        if original and order[i] == 3:
            returns.extend((load['generation'], load['entry'], sample) for sample in range(2))
        else:
            markers.extend([(load['generation'], plan['clips'][order[i]], 0)] * 2)
    frames = select(rows, 'original')
    if ([(r['generation'], r['entry'], r['sample']) for r in frames] != returns
            or any(abs(r['position']) >= .00001 or not 0 <= r['difference'] <= 1 or r['bytes'] <= 0 for r in frames)
            or len({r['bytes'] for r in frames}) > 1):
        raise ValueError('unconfirmed original frame or stale picture after return')
    verify_markers(rows, [] if stress else markers)
    points, rest = select(rows, 'checkpoint'), select(rows, 'settle')
    switch_samples(points, rest, loads, records)
    return intervals(points, [r['swapUs'] for r in loads], True)


def switch_frames(rows):
    """Recheck the actual first swap independently of the later, stable picture."""
    from base64 import b64decode

    plan = rows[0]
    loads = select(rows, 'load')
    enabled = plan.get('switchFrames', False)
    if (enabled and plan['stress']) or any(('swapRows' in r or 'swapLevels' in r) != enabled for r in loads):
        raise ValueError('incorrect first swap sampling mode')
    if not enabled:
        return []
    result = []
    for load, k in zip(loads, plan['order'], strict=True):
        clip = plan['clips'][k]
        if clip:
            result.append(dict(clip=clip, marker=first_marker(load['swapLevels'], clip)))
            continue
        data = [r['rows'] for r in select(rows, 'original') if r['entry'] == load['entry']]
        samples = [b64decode(v, validate=True) for v in [load['swapRows'], *data]]
        if len(data) != 2 or any(not s or len(s) != 28 * one(rows, 'environment')['viewportWidthPx'] for s in samples):
            raise ValueError('missing rows for the unmarked original')
        changes = [max(abs(a - b) for a, b in zip(samples[0], s)) for s in samples[1:]]
        if max(changes) > 1:
            raise ValueError('wrong initial swap for the original file')
        result.append(dict(clip=clip, differences=changes))
    return result


def first_marker(levels, clip):
    if (len(levels) != 20 or any(type(v) is not int or not (0 <= v <= 63 or 192 <= v <= 255) for v in levels)):
        raise ValueError('missing or ambiguous first frame')
    number = sum((v >= 192) << (19 - i) for i, v in enumerate(levels))
    if number != (0b10101 << 15 | clip << 12):
        raise ValueError('wrong clip or frame in initial swap')
    return number


def original_picture(rows):
    """Compare a first swap on the unmarked controls against frames 0 and 1."""
    from base64 import b64decode

    load, env = one(rows, 'load'), one(rows, 'environment')
    refs = select(rows, 'reference')
    if (rows[0]['fps'] != 30 or [r['frame'] for r in refs] != [1, 0]
            or any(r['entry'] != load['entry'] or not abs(r['position'] - r['frame'] / 30) < .00001 for r in refs)):
        raise ValueError('incorrect original reference times')
    samples = [b64decode(value, validate=True) for value in [load['swapRows'], refs[0]['rows'], refs[1]['rows']]]
    if any(not data or len(data) != 7 * 4 * env['viewportWidthPx'] for data in samples):
        raise ValueError('missing pixels in the original frame')
    first, adjacent, zero = samples

    def delta(left, right):
        return max(abs(a - b) for a, b in zip(left, right))

    result = dict(firstToZero=delta(first, zero), firstToNext=delta(first, adjacent), zeroToNext=delta(zero, adjacent))
    if result['firstToZero'] > 1 or min(result['firstToNext'], result['zeroToNext']) <= 1:
        raise ValueError('incorrect or indistinguishable initial frame')
    return result


def verify_markers(rows, expected):
    markers = [(r['generation'], r['clip'], r['frame'], r['value']) for r in select(rows, 'marker')]
    if markers != [(g, c, f, 0b10101 << 15 | c << 12 | f) for g, c, f in expected]:
        raise ValueError('missing or incorrect frame identity')


def picture_format(item, clip):
    """Keep chroma subsampling and the number of significant bits per component distinct."""
    # The fixed fixtures are 8-bit AVC, except clip 4 (Main 10).
    formats = {'yuv420p': 8, 'nv12': 8, 'yuv420p10': 10, 'yuv420p10le': 10, 'p010': 10, 'p010le': 10}
    codec, depth = ('hevc', 10) if clip == 4 else ('h264', 8)
    if (item['codec'] != codec or formats.get(item['decoded']) != depth or formats.get(item['output']) != depth
            or item['source'] and formats.get(item['source']) != depth):
        raise ValueError('unexpected codec, pixel format or bit depth')
    return dict(bitsPerComponent=depth, **{k: item[k] for k in ('codec', 'profile', 'source', 'decoded', 'output',
                                    'matrix', 'levels', 'primaries', 'transfer', 'audio', 'subtitle', 'fps', 'threads')})


def measured_formats(rows):
    plan = rows[0]
    mode = plan['mode']
    if mode == 'switch':
        return [picture_format(row, plan['clips'][k])
                for row, k in zip(select(rows, 'switch'), plan['order'], strict=True)]
    if mode in ('images', 'failure'):
        return [picture_format(row, plan['clip']) for row in select(rows, 'image')]
    formats = [picture_format(row['format'], plan['clip']) for row in select(rows, 'environment')]
    if mode == 'stream':
        tail = [picture_format(row['format'], plan['clip']) for row in select(rows, 'play')]
        if (len(formats) != 2 or formats != tail or formats[0] != formats[1]
                or int(formats[0]['audio']) <= 0 or formats[0]['subtitle'] not in ('no', 'auto', '')
                or not abs(float(formats[0]['fps']) - plan['fps']) <= .001):
            raise ValueError('changed playback format or tracks')
    return formats


def validate(rows):
    plan = rows[0]
    result = window(rows)
    mode = plan['mode']
    if mode == 'stream':
        result['stream'] = stream(rows)
        gpu = gpu_activity(select(rows, 'sample'), rows[0]['samples'], rows[0].get('gpu', False))
        if gpu:
            result['gpu'] = gpu
    elif mode == 'seek':
        result['seeks'] = seek(rows)
        verify_markers(rows, [(1, plan['clip'], round(t * plan['fps'])) for t in plan['targets']] if plan['clip'] else [])
    elif mode == 'switch':
        result['intervals'] = switches(rows)
        verified = switch_frames(rows)
        if verified:
            result['firstSwaps'] = verified
    elif mode == 'images':
        if plan['clip']:
            result['firstMarker'] = first_marker(one(rows, 'load')['swapLevels'], plan['clip'])
            verify_markers(rows, [(1, plan['clip'], plan['fps'] + i) for i in (0, 1, 0, 0)])
        else:
            result['original'] = original_picture(rows)
            verify_markers(rows, [])
        images = select(rows, 'image')
        names = [r['name'] for r in images]
        required = ['pixels', 'preview', 'a', 'b', 'reduced']
        for angle in (0, 90, 180, 270):
            for label in ('view', 'source'):
                name = f'{label}-{angle}'
                required.append(name)
                if name not in names or images[names.index(name)]['rotation'] != angle:
                    raise ValueError('wrong orientation')
        if len(plan['media']) == 2:
            required.append('subtitle')
        if (any(r['generation'] != 1 or r['width'] <= 0 or r['height'] <= 0 for r in images)
                or any(r['entry'] != one(rows, 'load')['entry'] for r in images if not r['name'].startswith('context-'))
                or len(names) != len(set(names)) or not set(required).issubset(names)
                or sum(n.startswith('split-') for n in names) != 4):
            raise ValueError('missing export comparison')
        result['images'] = names
    elif mode == 'failure':
        initial = one(rows, 'before')
        section = select(rows, 'image')
        verify_markers(rows, [(1, 1, 25)] * 2 + [(4, 2, 25)] + [(4, 2, 26)] * 5)
        if (result['path'] != 'fallback' or initial['decoder'] != (HW if plan['injection'] == 'change' else 'no')
                or [r['name'] for r in section] != ['recovered', 'next-clip', 'context-1', 'context-2']
                or any(r['decoder'] != 'no' for r in section)
                or not section[1]['epoch'] < section[2]['epoch'] < section[3]['epoch']
                or not one(rows, 'broken')['message']):
            raise ValueError('wrong decoder after recovery or missing context reconstruction')
        result['injection'] = plan['injection']
    else:
        raise ValueError('unknown decoder test')
    result['formats'] = measured_formats(rows)
    return result

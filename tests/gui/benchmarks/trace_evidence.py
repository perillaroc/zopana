"""Validation shared by switch and decoder traces. Keep incomplete JSONL files for diagnosis."""
import json
import math
from pathlib import Path
from statistics import median


def read_trace(folder, scenario):
    rows = [json.loads(line) for line in (folder / 'events.jsonl').read_text(encoding='utf-8').splitlines()]
    if (len(rows) < 3 or rows[0].get('scenario') != scenario or rows[0]['kind'] != 'begin'
            or rows[-1]['kind'] != 'done' or rows[-1]['checks'] <= 0
            or any(row['kind'] in ('begin', 'done', 'error') for row in rows[1:-1])
            or any(row['seq'] != n for n, row in enumerate(rows))
            or any(row['us'] < 0 or not math.isfinite(row['us']) for row in rows)
            or any(a['us'] > b['us'] for a, b in zip(rows, rows[1:]))):
        raise ValueError(f'{folder}: incomplete, reordered or failed trace')
    return rows


def validate_loads(rows, plan, *, interrupted=None):
    """Check the issued requests, actual loadfile and first matching swap for each planned load."""
    loads = [r for r in rows if r['kind'] == 'load']
    if not plan or len(loads) != len(plan):
        raise ValueError('missing or extra loads')
    generation = entry = request = transform = previous = 0
    interrupted = interrupted or {}
    if any(i <= 0 or i >= len(plan) or n not in (1, 2) for i, n in interrupted.items()):
        raise ValueError('bad stop or non-video interval')
    for i, (load, (name, count)) in enumerate(zip(loads, plan)):
        generation += count + interrupted.get(i, 0)
        times = [previous, load['startUs'], load['submitUs'], load['loadedUs'], load['renderUs'],
                 load['swapUs'], load['us']]
        if (count not in (1, 2) or load['requests'] != count or load['submissions'] != 1
                or load['generation'] != generation or load['submittedGeneration'] != generation
                or load['requestId'] <= request or load['entry'] <= entry or load['item'] <= 0
                or load['epoch'] <= 0 or load['transform'] <= transform or load['item'] != load['expectedItem']
                or load['swapped'] != [generation, load['epoch'], load['item'], load['entry'], load['transform']]
                or Path(load['path']).name != name or Path(load['actualPath']) != Path(load['path'])
                or any(not math.isfinite(n) for n in times) or times != sorted(times)):
            raise ValueError(f'{name}: wrong media, order, submission or first frame')
        entry, request, transform, previous = load['entry'], load['requestId'], load['transform'], load['us']
    return loads


def decoder(requested, samples):
    """Keep failed or mixed runs out of both sides of a comparison."""
    if requested not in ('no', 'd3d11va-copy') or not samples or any(not value for value in samples):
        raise ValueError('unconfirmed decoder path')
    if all(value == requested for value in samples):
        return requested
    if requested == 'd3d11va-copy' and set(samples) <= {'no', requested}:
        return 'fallback'
    raise ValueError(f'unexpected decoder: {samples}')


def increment(before, after, field):
    if ((before['generation'], before['epoch']) != (after['generation'], after['epoch'])
            or any(type(n) not in (int, float) or not math.isfinite(n) for n in (before[field], after[field]))
            or before[field] < 0 or after[field] < before[field]):
        raise ValueError(f'new interval required for {field}')
    return after[field] - before[field]


def paired(controls, values):
    """A batch calls for a repeat in the opposite order if two differences cross the same bound."""
    if (not controls or any(len(group) != 3 or not all(map(math.isfinite, group))
                            for group in [*controls, values])):
        raise ValueError('three finite paired differences required per group')
    limit = max(abs(n) for group in controls for n in group)
    direction = 0
    for sign in (1, -1):
        if sum(sign * n > limit for n in values) >= 2:
            direction = sign
    return dict(limit=limit, deltas=values, median=median(values), direction=direction)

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


def validate(plan, result, rows):
    require(result['passed'] is True and result['checks']
            and all(test['passed'] is True for test in result['checks']), 'failed or empty checks')
    detail = result['details']
    rounds, scenario, readback = plan['rounds'], plan['scenario'], plan['readback']
    require(rounds in (32, 96, 256, 512) and scenario in ('alternate', 'idle', 'reopen')
            and type(readback) is bool and plan['fault'] == detail['fault'] == 'none'
            and (detail['rounds'], detail['scenario'], detail['readback']) == (rounds, scenario, readback)
            and detail['periodMs'] == 350 and detail['processors'] > 0, 'plan')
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
    return dict(warmMiB=samples[0]['private'] / MIB, endMiB=samples[n]['private'] / MIB,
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


def review(directory):
    plan = read(directory / 'plan.json')
    result = read(directory / 'presentation.json')
    rows = [json.loads(line) for line in (directory / 'observations.jsonl').read_text(encoding='utf-8').splitlines()]
    frames, samples = validate(plan, result, rows)
    return summarize(frames, samples)


if __name__ == '__main__':
    print(json.dumps(review(Path(sys.argv[1])), indent=2))

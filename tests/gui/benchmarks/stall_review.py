"""Recheck paired timings and keep stall counts separate from performance estimates."""
import argparse
from collections import Counter
from datetime import datetime
from pathlib import Path

from stall_events import timings
from stalls import CASES, Inputs, make_plan, read, run, validate, write
from trace_evidence import paired


def common_metrics(sample):
    """Only compare data that is also collected with the recorder off."""
    result = {}
    for visit in ('first', 'repeat', 'noExport'):
        if visit not in sample:
            continue
        data = sample[visit]
        metrics = {k: v for k, v in data.items() if type(v) in (float, int) and k.endswith(('Us', 'Ms'))}
        metrics.update({k + 'Us': v for k, v in data.get('durations', {}).items() if v is not None})
        for key in ('dragIntervalsUs', 'inputIntervalsUs', 'paint', 'latency', 'heartbeat', 'dispatch'):
            for stat, number in data.get(key, {}).items():
                if stat not in ('count', 'n') and type(number) in (int, float):
                    metrics[key + '.' + stat] = number
        for key in ('frameDrops', 'decoderDrops'):
            if data.get(key) is not None:
                metrics[key] = data[key]
        metrics.update({k: v for k, v in data.get('drops', {}).items() if v is not None})
        result.update({visit + '.' + k: v for k, v in metrics.items()})
    if 'preload' in sample:
        result.update({k: sample['preload'][k] for k in ('targetUs', 'privateBytes', 'durationUs')})
    return result


def assess(pairs, values):
    """The caller supplies three self pairs, three alternating pairs and three reversed pairs."""
    if len(pairs) != 9 or len({path for pair in pairs for path in pair}) != 18:
        raise ValueError('expected 18 independent samples')
    keys = set.intersection(*(set(values[path]) for pair in pairs for path in pair))
    if not keys:
        raise ValueError('no comparable metrics')
    review = {}
    for metric in sorted(keys):
        raw = [[values[left][metric], values[right][metric]] for left, right in pairs]
        diff = [b - a for a, b in raw]
        first, second = (paired([diff[:3]], diff[i:i + 3]) for i in (3, 6))
        direction = first['direction'] if first['direction'] == second['direction'] else 0
        review[metric] = dict(raw=raw, selfDeltas=diff[:3], first=first, reverse=second, repeated=direction)
    return review


def summarize(trials):
    """Report first and repeated visits separately. Counts refer to overlapping observations only once."""
    visits = {}
    for label in ('first', 'repeat', 'noExport'):
        samples = [(path, row['visits'][label]) for path, row in trials.items()
                   if label in row.get('visits', {})]
        if not samples:
            continue
        actions = Counter()
        observed = Counter()
        buckets = Counter()
        hits = []
        sources = []
        for path, sample in samples:
            for name in ('actions', 'moves', 'matched'):
                actions[name] += sample[name]
            for name in ('merged', 'unchanged'):
                actions[name] += len(sample[name])
            if sample['stalls']:
                sources.append(path)
            for event in sample['stalls']:
                hits.append(dict(path=path, **event))
                duration = event['toUs'] - event['fromUs']
                interval = 'under50' if duration < 50000 else '50-100' if duration < 100000 else (
                    '100-1000' if duration < 1000000 else 'atLeast1000')
                buckets[interval] += 1
                observed.update(h['kind'] + '.' + h['stage'] for h in event['observations'])
        by_action = {}
        for path, sample in samples:
            for row in sample['responses']:
                by_action.setdefault(row['action'], []).append((path, row))
        durations = {}
        for action, instances in by_action.items():
            slowest, row = max(instances, key=lambda x: x[1]['responseUs'])
            durations[action] = dict(statsUs=timings([r['responseUs'] for _, r in instances]),
                                     atLeast50ms=sum(r['responseUs'] >= 50000 for _, r in instances),
                                     path=slowest, slowest=row)
        video = [s['video'] for _, s in samples if s['video']]
        stream = None
        if video:
            if len(video) != len(samples):
                raise ValueError('partially sampled playback')
            stream = {k: sum(v[k] for v in video)
                      for k in ('swaps', 'updates', 'repeated', 'skipped', 'elapsedUs', 'overTwoPeriods')}
            stream['intervals'] = sum(v['gaps']['n'] for v in video)
            stream['perMinute'] = stream['overTwoPeriods'] * 60_000_000 / stream['elapsedUs']
            stream['maxGapUs'] = max(v['gaps']['maximum'] for v in video)
        n = actions['actions']
        visits[label] = dict(processes=len(samples), affected=len(sources), sources=sources, counts=actions,
                             incidents=len(hits), perThousand=1000 * len(hits) / n, observations=observed,
                             durations=durations, firstMoveUs=timings([s['firstMoveUs'] for _, s in samples]),
                             buckets=buckets, hits=hits, video=stream)
    return visits


def groups(extra):
    order = [False, True, True, False, False, True]
    yield 'self', [False] * 6
    yield 'paired', order
    yield 'recheck', [not v for v in order]
    if extra:
        yield 'extend', [True] * 4


def campaign(root, revision, extra, build, fixtures, case, source, rounds, qt, resume=False):
    inputs = Inputs()
    for group, treatment in groups(extra):
        destination = root / group
        schedule = []
        for i, which in enumerate(treatment):
            if rounds is None:
                plan = make_plan(fixtures, case, record=which)
            else:
                plan = make_plan(fixtures, case, source=source, rounds=rounds, reload=which)
            schedule.append([str(i + 1), plan])
        log = destination / 'schedule.json'
        if resume and log.is_file():
            saved = read(log)
            if [plan for _, plan in saved] != [plan for _, plan in schedule]:
                raise ValueError('different plan on resume')
            schedule = saved
        else:
            destination.mkdir(parents=True)
            write(log, schedule)
        for i, (name, plan) in enumerate(schedule):
            folder = destination / name
            if resume and folder.exists():
                if (folder / 'summary.json').is_file():
                    validate(folder, plan, revision, inputs)
                    continue
                if read(folder / 'status.json')['exit'] is None:
                    raise ValueError('unfinished attempt')
                # A failed measurement still has its original folder and complete command log.
                if i % 2 and group != 'extend':
                    previous, prior = schedule[i - 1]
                    replacement = previous + '-repeat'
                    schedule[i - 1][0] = replacement
                    write(log, schedule)
                    run(build, destination / replacement, prior, revision, inputs, qt=qt)
                name += '-retry'
                schedule[i][0] = name
                write(log, schedule)
            print(group, name, flush=True)
            run(build, destination / name, plan, revision, inputs, qt=qt)


def analyze(root, revision, extra=True):
    """Review one scenario with either the recorder or completed reloads as the only treatment."""
    baseline = None
    previous = None
    inputs = Inputs()
    control, candidate, metrics = {}, {}, {}
    pairs = []
    attempted = []
    for group, expected in groups(extra):
        schedule = read(root / group / 'schedule.json')
        if len(schedule) != len(expected):
            raise ValueError(f'{group}: wrong sample count')
        first = None
        for i, ((name, plan), treatment) in enumerate(zip(schedule, expected)):
            folder = root / group / name
            key = folder.relative_to(root).as_posix()
            conditions = dict(plan)
            variable = 'reload' if 'rounds' in plan else 'record'
            if plan['inject'] or conditions.pop(variable) is not treatment:
                raise ValueError(f'{key}: wrong condition')
            if baseline is None:
                baseline = conditions
            if baseline != conditions:
                raise ValueError('changed trajectory')
            status = read(folder / 'status.json')
            start = datetime.fromisoformat(status['start'])
            if previous and previous > start:
                raise ValueError(f'{key}: overlap or wrong order')
            previous = datetime.fromisoformat(status['end'])
            if start >= previous:
                raise ValueError('invalid elapsed time')
            attempted.append(key)
            result = validate(folder, plan, revision, inputs)
            metrics[key] = common_metrics(result)
            (candidate if treatment else control)[key] = result
            if group == 'extend':
                continue
            if not i % 2:
                first = key
            else:
                pairs.append([first, key] if treatment or group == 'self' else [key, first])
    excluded = sorted(p.parent.relative_to(root).as_posix() for p in root.glob('*/*/status.json')
                      if p.parent.relative_to(root).as_posix() not in attempted)
    return dict(inputs=inputs.hashes, environment=inputs.config, attempts=attempted, excluded=excluded, fixed=baseline,
                pairs=pairs, timings=assess(pairs, metrics), control=summarize(control), candidate=summarize(candidate))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--revision', required=True)
    parser.add_argument('--no-extra', action='store_true')
    parser.add_argument('--resume', action='store_true', help='keep failed attempts and repeat their pairs')
    parser.add_argument('--build', type=Path, help='run a fresh campaign before review')
    parser.add_argument('--fixtures', type=Path)
    parser.add_argument('--case', choices=CASES)
    parser.add_argument('--source', type=Path)
    parser.add_argument('--rounds', type=int, choices=(0, 12, 96, 256))
    parser.add_argument('--qt', default='C:/lang/qt/6.11.3/msvc2022_64')
    args = parser.parse_args()
    if args.build:
        if (not args.fixtures or not args.case or bool(args.source) != (args.rounds is not None)
                or args.source and args.case != 'map' or args.root.exists() != args.resume):
            parser.error('expected new folder, fixtures, case and optional map preconditioning pair')
        campaign(args.root, args.revision, not args.no_extra, args.build, args.fixtures, args.case,
                 args.source, args.rounds, args.qt, args.resume)
    report = analyze(args.root, args.revision, not args.no_extra)
    write(args.root / 'review.json', report)
    for key, value in report['candidate'].items():
        print(key, value['processes'], value['incidents'], '/', value['counts']['actions'])

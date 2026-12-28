"""Compare one software / D3D11 copy-back scenario using both paths' self comparisons."""
from datetime import datetime
from pathlib import Path
from statistics import median

from decoder_evidence import HW, select
from decoder_steps import collect as collect_steps, read
from decoders import validate
from stall_events import timings
from trace_evidence import paired
from trace_runner import Inputs, collect, write

SOFTWARE = 'no'


def schedule():
    for path in (SOFTWARE, HW):
        yield from [(path, path)] * 3
    yield from [(SOFTWARE, HW), (HW, SOFTWARE), (SOFTWARE, HW)]
    yield from [(HW, SOFTWARE), (SOFTWARE, HW), (HW, SOFTWARE)]


def distribution(out, label, values):
    """A missing endpoint cannot be imputed from neighboring operations."""
    found = [v for v in values if v is not None]
    out[label + '.valid'] = len(found)
    if found and len(found) == len(values):
        out.update({label + '.' + key: value for key, value in timings(found).items() if key not in ('values', 'n')})


def metrics(summary, rows=None):
    result = {}
    if 'gpu' in summary or 'firstSwaps' in summary:
        raise ValueError('keep GPU and pixel diagnostics separate from timing pairs')
    if 'stream' in summary:
        for label, group in summary['stream'].items():
            values = {k: group[k] for k in ('cpuPct', 'firstUs', 'fileUs', 'renderUs', 'fps', 'swaps', 'elapsed')}
            values['slow'] = len(group['slow'])
            values['pending'] = group['pending']
            values['maxPendingUs'] = max(group['pendingWaitUs'], default=0)
            values.update(group['drops'])
            values.update({k + '/min': v for k, v in group['dropsPerMinute'].items()})
            for key in ('gapsUs', 'heartbeatUs'):
                values.update({key + '.' + stat: v for stat, v in group[key].items() if stat in ('median', 'p95', 'maximum')})
            for key, series in group['memory'].items():
                values.update({key + 'MiB.' + stat: v for stat, v in series.items() if stat in ('median', 'maximum')})
            result.update({label + '.' + k: v for k, v in values.items()})
    elif 'seeks' in summary:
        for i, prefix in enumerate(('paused', 'playing')):
            group = summary['seeks'][7 * i:7 * (i + 1)]
            for key in ('restartUs', 'matchUs', 'positionUs', 'resumedUs', 'settledUs'):
                name = prefix + '.' + key
                distribution(result, name, [r[key] for r in group[:6]])
                for j, r in enumerate(group):
                    if r[key] is not None:
                        result[name + ('.rapid' if j == 6 else '.' + str(j + 1))] = r[key]
            result[prefix + '.submitted'] = group[6]['submitted']
            result[prefix + '.coalesced'] = group[6]['coalesced']
        result['firstUs'] = summary['loadUs'][0]
    elif 'intervals' in summary:
        loads = summary['loadUs']
        result['firstUs'] = loads[0]
        distribution(result, 'switchUs', loads[1:])
        if len(loads) in (8, 13):
            result.update({f'case{i}Us': us for i, us in enumerate(loads[1:], 1)})
        result.update({k + '.MiB/load': v['perLoad'] for k, v in summary['intervals'].items()})
        points = select(rows, 'checkpoint')
        for key in ('privateBytes', 'workingSet'):
            values = [r[key] / 1048576 for r in points]
            result.update({f'{key}.{stat}MiB': v for stat, v in [('peak', max(values)), ('last', values[-1]),
                           ('settled', select(rows, 'settle')[0][key] / 1048576)]})
    elif 'samples' in summary:
        samples = summary['samples']
        for key in ('keyToSwapMs', 'keyToPositionMs', 'keyToRestartMs'):
            for i, r in enumerate(samples):
                if key in r:
                    result[f'step{i + 1}.{r["fromFrame"]}.{key}'] = r[key]
            for kind in ('after-seek', 'backward', 'forward'):
                distribution(result, kind + '.' + key, [r.get(key) for r in samples if r['scenario'] == kind])
        result['forwardReads'] = sum(r['positionReads'] for r in samples if r['scenario'] == 'forward')
    if not result:
        raise ValueError('no performance metrics for this mode')
    return result


def compare(values):
    """Each row is one chronological pair. Normalize the last six pairs to hardware minus software."""
    plan = list(schedule())
    if len(values) != len(plan) or any(len(pair) != 2 for pair in values):
        raise ValueError('requires 3+3 self pairs and 3+3 mixed pairs')
    samples = [sample for pair in values for sample in pair]
    keys = set.union(*(set(sample) for sample in samples))
    review, missing = {}, {}
    for name in sorted(keys):
        if any(name not in sample for sample in samples):
            missing[name] = [i for i, sample in enumerate(samples) if name not in sample]
            continue
        raw = [[a[name], b[name]] if order != (HW, SOFTWARE) else [b[name], a[name]]
               for order, (a, b) in zip(plan, values)]
        differences = [b - a for a, b in raw]
        controls = [differences[:3], differences[3:6]]
        first, reverse = [paired(controls, differences[i:i + 3]) for i in (6, 9)]
        repeated = first['direction'] if first['direction'] == reverse['direction'] else 0
        software = median(a for a, b in raw[6:])
        hardware = median(b for a, b in raw[6:])
        entry = dict(raw=raw, software=software, hardware=hardware, control=controls, first=first,
                     reverse=reverse, repeated=repeated)
        if name.endswith('.cpuPct'):
            relative = []
            for i, batch in ((6, first), (9, reverse)):
                base = median(a for a, _ in raw[i:i + 3])
                relative.append(-100 * batch['median'] / base if base > 0 else None)
            entry.update(relativeReduction=relative, practical=(repeated == -1
                         and all(batch['median'] <= -1 for batch in (first, reverse))
                         and all(p is not None and p >= 10 for p in relative)))
        review[name] = entry
    if not review:
        raise ValueError('no common measurements')
    return dict(results=review, missing=missing)


def process(folder, request, inputs, spec, revision):
    """Always reload the raw files, including the original plan and measured environment."""
    if 'steps' in spec:
        media = Path(spec['steps'])
        result = collect_steps(folder, request, inputs, media, revision=revision)
        if media.stem in ('gop-30', 'gop-90', 'gop-250'):
            frames = read(folder / '4k-frames.json')['frames']
            if [i for i, f in enumerate(frames) if f['key_frame']] != list(range(0, 540, int(media.stem[4:]))):
                raise ValueError('wrong GOP')
        rows = None
    else:
        plan = dict(spec, requested=request)
        if plan != read(folder / 'plan.json'):
            raise ValueError('changed procedure')
        rows = collect(folder, plan, revision, inputs)
        result = validate(rows)
        for env in select(rows, 'environment'):
            for key in ('qt', 'mpv', 'gpu', 'screen', 'devicePixelRatio', 'windowDpi', 'refreshHz',
                        'viewportWidthPx', 'viewportHeightPx'):
                if not env[key] or inputs.config.setdefault(key, env[key]) != env[key]:
                    raise ValueError('changed ' + key)
            processors = sum(cpu['NumberOfLogicalProcessors'] for cpu in inputs.config['processors'])
            if 'processors' in env and env['processors'] != processors:
                raise ValueError('wrong CPU normalization')
    if result['path'] != request:
        raise ValueError(f'{folder}: actual path {result["path"]} instead of {request}')
    # The same files and audio/subtitle choices are required on both paths.
    # The decoded or post-filter layout can legitimately differ between them.
    source = [{k: picture[k] for k in ('codec', 'source', 'bitsPerComponent', 'fps', 'audio', 'subtitle', 'threads')}
              for picture in result['formats']]
    if not source or inputs.config.setdefault('mediaFormats', source) != source:
        raise ValueError('inconsistent source or playback settings')
    if inputs.config.setdefault('formats/' + request, result['formats']) != result['formats']:
        raise ValueError('inconsistent decoder output')
    return metrics(result, rows)


def review(root):
    """Accept a replacement only as an entire pair with a retained record of its predecessor."""
    meta = read(root / 'campaign.json')
    attempts = meta['attempts']
    inputs = Inputs()
    valid = []
    previous = None
    used, desktops = set(), set()
    plan = list(schedule())
    for attempt, item in enumerate(attempts, 1):
        if len(valid) == len(plan) or item['pair'] != len(valid) + 1:
            raise ValueError('wrong pair order or extra attempts')
        requests = plan[len(valid)]
        if item['requests'] != list(requests) or len(item['folders']) not in (1, 2):
            raise ValueError('wrong roles')
        pair = []
        for side, (name, request) in enumerate(zip(item['folders'], requests), 1):
            folder = (root / name).resolve()
            if (folder in used or folder.parent != root.resolve()
                    or name != f'{attempt:02d}-{side}-{request}'):
                raise ValueError('duplicate process or unexpected path')
            used.add(folder)
            if (folder / 'status.json').is_file():
                status = read(folder / 'status.json')
                start, end = (datetime.fromisoformat(status[k]) for k in ('start', 'end'))
                if end <= start or previous and start < previous:
                    raise ValueError('overlapping or out-of-order processes')
                previous = end
            if item.get('status') == 'complete':
                desktop = read(folder / 'environment.json')['testDesktop']
                if not desktop or desktop in desktops:
                    raise ValueError('missing or reused background desktop')
                desktops.add(desktop)
                data = process(folder, request, inputs, meta['scenario'], meta['revision'])
                if data != read(folder / 'metrics.json'):
                    raise ValueError('saved measurements disagree with raw events')
                pair.append(data)
        if item.get('status') == 'complete':
            valid.append(pair)
        elif item.get('status') != 'failed' or not item.get('reason'):
            raise ValueError('unaccounted attempt')
    result = compare(valid)
    result.update(attempted=len(used), failures=[r for r in attempts if r['status'] != 'complete'],
                  hashes=inputs.hashes, config=inputs.config, scenario=meta['scenario'], revision=meta['revision'])
    saved = root / 'review.json'
    if not saved.exists():
        write(saved, result)
    elif read(saved) != result:
        raise ValueError('previous review disagrees with raw events')
    return result


if __name__ == '__main__':
    import argparse

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    report = review(parser.parse_args().root)
    print(report['attempted'], 'processes,', len(report['results']), 'metrics,', len(report['failures']), 'failed pairs')

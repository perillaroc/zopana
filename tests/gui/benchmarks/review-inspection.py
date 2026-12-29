"""Validate paired-frame inspection traces. All elapsed values are microseconds."""
import collections
import json
import math
from pathlib import Path
import statistics
import sys

from benchmark_inputs import Inputs
from interaction_timing import save_schedule

CASES = {'grid': ('grid.mp4', 25), '4k': ('motion-4k.mp4', 30)}
VISITS = ('first', 'repeat', 'noExport')


def check(condition, message):
    if not condition:
        raise ValueError(message)


def distribution(values):
    series = sorted(values)
    check(series and series[0] >= 0, 'missing or reversed samples')
    return dict(count=len(series), median=statistics.median(series),
                p95=series[math.ceil(.95 * len(series)) - 1], maximum=series[-1])


def gaps(times):
    return [b - a for a, b in zip(times, times[1:])]


def review(data, visit, fps):
    width = data['viewportWidthPx']
    center = (width + 1) // 2
    current = data[visit]
    states, events = current['states'], current['events']
    saving = visit != 'noExport'
    check(current['export'] == saving and min(gaps([e[0] for e in events])) >= 0, 'unexpected visit or clock')
    check(states['before']['position'] == 1 and states['before']['revision'] < states['stepped']['revision'],
          'no new frame')
    for name in ('before', 'stepped', 'ready', 'idle', 'drag', 'closed'):
        row = states[name]
        nav = row['navigation']
        split = name in ('ready', 'idle', 'drag')
        check(row['references'] == int(split or name == 'stepped') and row['overlays'] == int(split)
              and row['column'] == (center if split else -1) and not row['pending'], 'unexpected retained state')
        check(nav['players'] == 1 and not any(nav[k] for k in ('pending', 'cached', 'requests', 'readbacks')),
              'unexpected navigation work or second player')
        if name != 'before':
            check(abs(row['position'] - (1 + 1 / fps)) < .00001, 'wrong frame B')

    def rows(tag, stream=events):
        return [row for row in stream if row[1] == tag]

    def time(tag):
        found = rows(tag)
        check(len(found) == 1, f'expected one {tag}')
        return found[0][0]

    def between(a, b):
        start, end = events.index(rows(a)[0]), events.index(rows(b)[0])
        check(start <= end, f'wrong order {a}, {b}')
        return events[start:end]

    def delta(a, b):
        value = time(b) - time(a)
        check(value >= 0, f'wrong order {a}, {b}')
        return value

    def first(start, tag, end):
        matches = rows(tag, between(start, end))
        check(matches, f'missing {tag} after {start}')
        return matches[0][0] - time(start)

    durations = {}
    for tag, view in current['views'].items():
        divisor = 2 if tag == 'half' else 1
        check(view['width'] == data['displayWidth'] // divisor and view['height'] == data['displayHeight'] // divisor
              and abs(view['focusX'] - (.6 if tag == 'offset' else .5)) < 1e-6 and view['focusY'] == .5,
              'unexpected pixel target')
        durations[tag] = first(tag, 'viewSwap', tag + 'Again') if view['changed'] else None
        durations[tag + 'Again'] = None
        durations[tag + 'AgainReturn'] = delta(tag + 'Again', tag + 'AgainReturned')
        reset = tag + 'Reset'
        if view['resetChanged']:
            durations[reset] = next(e[0] for e in rows('viewSwap') if e[0] >= time(reset)) - time(reset)
        else:
            durations[reset] = None
    check(set(current['views']) == {'fit', 'offset', 'half'}, 'missing pixel test')
    durations.update(pin=delta('pin', 'pinReturned'), step=delta('step', 'stepReady'),
                     whole=first('whole', 'wholePaint', 'live'), split=first('split', 'splitPaint', 'idle'))
    check(len(rows('readBegin')) == len(rows('readEnd')) == 1 + 2 * saving
          and len(rows('joinBegin')) == len(rows('joinEnd')) == 2 * saving
          and len(rows('pixmapBegin')) == len(rows('pixmapReady')) == 2, 'unexpected full-image work')
    for action, end, start_tag, end_tag in (
            ('pin', 'pinReturned', 'readBegin', 'readEnd'), ('whole', 'live', 'pixmapBegin', 'pixmapReady'),
            ('split', 'idle', 'pixmapBegin', 'pixmapReady')):
        section = between(action, end)
        durations[action + 'Image'] = rows(end_tag, section)[0][0] - rows(start_tag, section)[0][0]
    check(delta('idle', 'drag') >= 990000, 'idle period too short')
    interactive = between('idle', 'edgesDone')
    check(not any(e[1] in ('readBegin', 'joinBegin', 'pixmapBegin') or
                  e[1].startswith(('command seek', 'command frame-')) for e in interactive), 'work during idle/drag')
    drag = between('drag', 'released')
    moves = rows('move', drag)
    targets = [(width * (50 + min(i, 80 - i)) + 50) // 100 for i in range(1, 81)]
    check([e[2] for e in moves] == [e[2] for e in rows('returned', drag)] == targets
          and gaps([e[3] for e in moves]) == [16000] * 79, 'incorrect move schedule or column')
    # Paint events can repeat or coalesce. Match only actual column changes to the latest input.
    painted, latencies = [], []
    previous, last = center, None
    for row in drag:
        if row[1] == 'move':
            last = row
        elif row[1] == 'splitPaint' and row[2] != previous:
            check(last and row[2] == last[2], 'stale column on screen')
            painted.append(row)
            latencies.append(row[0] - last[0])
            previous = row[2]
    check(len(painted) >= 2 and painted[-1][0] >= moves[-1][0] and previous == center, 'missing final center paint')
    edge_section = between('released', 'edgesDone')
    check([e[2] for e in rows('edge', edge_section)] == [0, width, 0, center], 'wrong endpoint sequence')
    durations['firstMove'] = painted[0][0] - moves[0][0]
    swaps = rows('swap', [e for e in drag if e[0] >= painted[0][0]])
    durations['firstSwapAfterPaint'] = swaps[0][0] - painted[0][0] if swaps else None
    if saving:
        for name, end in [('save', 'saveReturned'), ('copyImage', 'copyReady')]:
            section = between(name, end)
            for metric in ('read', 'join'):
                durations[name + metric.title()] = rows(metric + 'End', section)[0][0] - rows(metric + 'Begin', section)[0][0]
            durations[name] = delta(name, end)
        durations.update(encode=delta('encodeBegin', 'encoded'), flush=delta('encoded', 'flushed'),
                         callback=delta('flushed', 'callback'),
                         publish=delta('callback', 'saved'), file=delta('save', 'saved'))
    check(all(v is None or v >= 0 for v in durations.values()), 'negative duration')
    intervals = gaps([e[0] for e in painted])
    slow = drag.index(painted[intervals.index(max(intervals)) + 1])
    phases = [('whole', 'live'), ('split', 'idle'), ('idle', 'drag'), ('drag', 'released'), ('released', 'edgesDone')]
    counts = {a: dict(collections.Counter(e[1] for e in between(a, b))) for a, b in phases}
    result = dict(durations=durations, counts=counts, coalesced=80 - len(painted), lastColumn=previous,
                  dispatch=distribution(gaps([e[0] for e in moves])), paint=distribution(intervals),
                  latency=distribution(latencies), heartbeat=distribution(gaps([e[0] for e in rows('tick', drag)])),
                  slowestPaintContext=drag[max(0, slow - 12):slow + 6])
    schedule = save_schedule(events, saving)
    if schedule:
        result['saveSchedule'] = schedule
    return result


def main(root):
    inputs = Inputs()
    expected = {'zopana.exe', 'zopana_inspection_trace.exe', 'libmpv-2.dll', 'grid.mp4', 'motion-4k.mp4'}
    inputs.check(root, expected)
    result = dict(hashes=inputs.hashes, environment=inputs.config, cases={})
    for case, (media, fps) in CASES.items():
        series = []
        meta = None
        for i in range(1, 4):
            data = json.loads((root / f'{case}-{i}' / 'results.json').read_text(encoding='utf-8'))
            conditions = {k: v for k, v in data.items() if k not in VISITS}
            check(meta is None or conditions == meta, f'{case}: different environment')
            meta = conditions
            check(data['media'] == media and data['hwdec'] == 'no', 'incorrect video or decoder')
            series.append({k: review(data, k, fps) for k in VISITS})
        result['cases'][case] = dict(conditions=meta, runs=series)
    path = root / 'summary.json'
    path.write_text(json.dumps(result, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print(path)


if __name__ == '__main__':
    main(Path(sys.argv[1]))

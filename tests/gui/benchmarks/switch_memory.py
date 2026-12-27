"""Isolate reopens, seeks, burst requests, intro handling and framebuffer reads."""
from collections import Counter
from hashlib import sha256
from pathlib import Path
from statistics import median

from load_timing import load_timing
from trace_evidence import decoder, validate_loads
from gpu_memory import gpu_usage
from trace_runner import Inputs, arguments, run, write

MODES = ('idle', 'seek', 'reload', 'single', 'burst')
ROUNDS = (4, 12, 32, 96, 256, 512)
LAYERS = ('null', 'offscreen', 'blank', 'widget')
WINDOWS = ('raster', 'gl', 'gl-idle')
INTERVALS = ((12, 32), (32, 64), (64, 96), (12, 96), (96, 160), (160, 256), (256, 384), (384, 512))


def intervals(points, confirmations, loading):
    samples = {p['round']: p for p in points}
    values = {}
    for left, right in INTERVALS:
        if right not in samples:
            continue
        start, end = samples[left], samples[right]
        change = (end['privateBytes'] - start['privateBytes']) / 1048576
        seconds = (end['us'] - start['us']) / 1e6
        confirmed = sum(start['us'] < when <= end['us'] for when in confirmations)
        if confirmed != (right - left if loading else 0) or seconds <= 0:
            raise ValueError('incorrect interval boundaries')
        values[f'{left}-{right}'] = dict(deltaMiB=change, seconds=seconds, loads=confirmed,
                                        perLoad=change / confirmed if confirmed else None,
                                        perRound=change / (right - left), perMinute=change * 60 / seconds)
    return values


def validate_checkpoints(points, count, actions, rest):
    if [p['round'] for p in points] != list(range(0, count + 1, 4)) or not rest:
        raise ValueError('missing checkpoint or final sample')
    for p in points:
        i = p['round']
        if (p['privateBytes'] <= 0 or p['us'] < actions[i]['us']
                or (i < count and p['us'] >= actions[i + 1]['us'])):
            raise ValueError(f'wrong checkpoint for round {i}')
    if rest[0]['us'] < points[-1]['us'] or any(s['privateBytes'] <= 0 for s in rest):
        raise ValueError('invalid final sample')


def validate_window(rows):
    plan = rows[0]
    count, kind, workers = plan['rounds'], plan['window'], plan['workers']
    actions = [r for r in rows if r['kind'] == 'workers']
    points = [r for r in rows if r['kind'] == 'checkpoint']
    rest = [r for r in rows if r['kind'] == 'settle']
    if (count not in ROUNDS or kind not in WINDOWS or not 0 <= workers <= 32 or plan['media']
            or [r['round'] for r in actions] != list(range(count + 1)) or len(rest) != 1):
        raise ValueError('invalid window trial')
    validate_checkpoints(points, count, actions, rest)
    for i, r in enumerate(actions):
        if (r['joined'] != i * workers or (i and r['elapsedUs'] < plan['dwellMs'] * 1000)
                or (kind == 'raster' and r['swaps']) or (kind != 'raster' and not r['swaps'])
                or kind == 'gl' and i and r['swaps'] <= actions[i - 1]['swaps']):
            raise ValueError(f'wrong thread or swap count at {i}')
    return dict(intervals=intervals(points, [], False), joined=actions[-1]['joined'],
                swaps=actions[-1]['swaps'] - actions[0]['swaps'], settledMiB=rest[0]['privateBytes'] / 1048576)


def validate_layer(rows):
    plan = rows[0]
    count, layer = plan['rounds'], plan['layer']
    if layer not in LAYERS or count not in ROUNDS:
        raise ValueError('invalid layer plan')
    a, b = plan['media']
    expected = [a] + [a, b] * (count // 2)
    output = 'null' if layer in ('null', 'blank') else 'libmpv'
    loads = [r for r in rows if r['kind'] == 'layer']
    points = [r for r in rows if r['kind'] == 'checkpoint']
    rest = [r for r in rows if r['kind'] == 'settle']
    if [r['round'] for r in loads] != list(range(count + 1)) or len(rest) != 1:
        raise ValueError('incomplete layer trace')
    validate_checkpoints(points, count, loads, rest)
    entry = frames = 0
    for i, r in enumerate(loads):
        if (r['path'] != expected[i] or r['entry'] <= entry or r['output'] != output or r['decoder'] != 'no'
                or not r['audio'] or r['audio'] != loads[0]['audio']
                or (r['frames'] <= frames if output == 'libmpv' else r['frames'] != 0)
                or not abs(r['position'] - (4 if plan['seek'] else 0)) < .00001
                or not 0 < r['loadUs'] <= r['elapsedUs'] or i and r['elapsedUs'] < plan['dwellMs'] * 1000
                or r['threadSetting'] < 0 or plan['automatic'] and r['threadSetting']):
            raise ValueError(f'{layer}: unexpected state at load {i}')
        entry, frames = r['entry'], r['frames']
    return dict(intervals=intervals(points, [r['us'] for r in loads], True),
                output=output, audio=loads[0]['audio'], confirmed=len(loads),
                peakMiB=max(p['privateBytes'] for p in points) / 1048576, settledMiB=rest[0]['privateBytes'] / 1048576,
                medianLoadMs=median(r['loadUs'] for r in loads) / 1000)


def ordered_media(folder):
    """Require distinct queue paths with alternating byte-identical A and B content."""
    paths = sorted(p.resolve() for p in folder.glob('*.mp4') if p.is_file())
    if not 2 <= len(paths) <= 512 or len(paths) % 2 or len(set(paths)) != len(paths):
        raise ValueError('expected 2–512 distinct paths in pairs')
    hashes = []
    for path in paths:
        digest = sha256()
        with path.open('rb') as stream:
            for part in iter(lambda: stream.read(1024 * 1024), b''):
                digest.update(part)
        hashes.append(digest.digest())
    if hashes[0] == hashes[1] or hashes != hashes[:2] * (len(paths) // 2):
        raise ValueError('expected alternating A and B copies in filename order')
    return [p.as_posix() for p in paths]


def switch_targets(plan):
    names = [Path(p).name for p in plan['media']]
    count, mode = plan['rounds'], plan['mode']
    cycle = plan.get('cycle', 2)
    if ('cycle' not in plan and len(names) != 2
            or 'cycle' in plan and mode not in ('single', 'idle')
            or type(cycle) is not int or not 2 <= cycle <= len(names) <= 512
            or len(set(names)) != len(names) or len(names) % 2 or cycle % 2 or count % cycle):
        raise ValueError('invalid playlist cycle')
    targets = [(names[0], 1)]
    if mode in ('single', 'burst', 'reload'):
        targets += [(names[0 if mode == 'reload' else i % cycle], 2 if mode == 'burst' else 1)
                    for i in range(count)]
    return targets


def validate(rows):
    plan = rows[0]
    count, mode = plan['rounds'], plan['mode']
    if (count not in ROUNDS or mode not in MODES or plan['intro'] not in ('manual', 'auto', 'none')
            or plan['release'] not in ('short', 'hold', 'release')):
        raise ValueError('invalid switch plan')
    targets = switch_targets(plan)
    rounds = [row for row in rows if row['kind'] == 'round']
    points = [row for row in rows if row['kind'] == 'checkpoint']
    rest = [row for row in rows if row['kind'] == 'settle']
    if [row['round'] for row in rounds] != list(range(count + 1)):
        raise ValueError('incomplete or duplicate round')
    validate_checkpoints(points, count, rounds, rest)
    first = [row for row in rows if row['kind'] == 'environment']
    if len(first) != 1:
        raise ValueError('missing or duplicate environment')
    env = first[0]
    loading = mode in ('single', 'burst', 'reload')
    loads = validate_loads(rows, targets)
    if 'cycle' in plan:
        expected = {Path(p).name: Path(p) for p in plan['media']}
        items = {}
        for row, (name, _) in zip(loads, targets):
            if (Path(row['path']) != expected[name] or items.setdefault(row['item'], name) != name):
                raise ValueError('cycle changed paths or reused a queue item')
        if len(items) != (plan['cycle'] if loading else 1):
            raise ValueError('cycle changed queue identities')
    decoder('no', [env['hwdec']] + [row['decoder'] for row in loads + points])
    intro = plan['intro']
    for i, row in enumerate(rounds):
        index = i if loading else 0
        load = loads[index]
        seeks = int(intro != 'none') * (index + 1) + (2 * i if mode == 'seek' else 0)
        skips = (index + 1) if intro == 'auto' else 0
        if (row['generation'] != load['generation'] or row['entry'] != load['entry']
                or row['seeks'] != seeks or row['skips'] != skips
                or row['us'] < load['us'] or i and row['elapsedUs'] < plan['dwellMs'] * 1000
                or not 0 <= row['activeUs'] <= row['elapsedUs']
                or row['threadSetting'] < 0 or plan['automatic'] and row['threadSetting'] != 0):
            raise ValueError(f'round {i}: wrong load, position, setting or dwell')
    active = [r for r in rows if r['kind'] == 'active']
    if len(active) != (count + 1 if plan.get('playMs') else 0):
        raise ValueError('wrong active playback count')
    for i, segment in enumerate(active):
        if (segment['entry'] != rounds[i]['entry'] or segment['round'] != i
                or segment['elapsedUs'] < plan['playMs'] * 1000 or segment['frames'] <= 0 or segment['position'] <= 0):
            raise ValueError(f'unconfirmed playback at {i}')
    for point in points:
        row = rounds[point['round']]
        pos = point['position']
        auto_started = intro == 'auto' and (mode != 'seek' or not point['round'])
        at_target = 4 <= pos < 5 if auto_started else abs(pos - (0 if intro == 'none' else 4)) < .00001
        if active:
            at_target = abs(active[point['round']]['position'] - pos) < .00001
        if (point['generation'] != row['generation'] or point['entry'] != row['entry']
                or point['readback'] != plan['readback'] or point['liveFramebuffers'] != 1
                or point['viewport'] != [env['viewportWidthPx'], env['viewportHeightPx']]
                or point['navigation']['players'] != 1 or point['navigation']['readbacks']
                or point['navigation']['pending'] or point['navigation']['cached']
                or point['pending'] != 0 or point['texture'] != [960, 540]
                or not at_target):
            raise ValueError(f"round {point['round']}: invalid render state or sample")
    schedule = [(step, seconds) for step in ('pause', 'stop', 'window', 'player') for seconds in (-1, 3, 30, 120)]
    if plan['release'] == 'short':
        schedule = schedule[:2]
    if [(s['step'], s['seconds']) for s in rest] != schedule:
        raise ValueError('incomplete hold or release sequence')
    for s in rest:
        if s['seconds'] == -1:
            start = s['us']
            continue
        release = plan['release'] == 'release'
        if (s['us'] - start < s['seconds'] * 1_000_000
                or s['window'] != (not release or s['step'] in ('pause', 'stop'))
                or s['player'] != (not release or s['step'] != 'player')):
            raise ValueError('wrong release state or delay')
    gpu = gpu_usage(points + rest, plan.get("gpuMemory", False))
    release = {}
    for row in rest:
        if row['seconds'] == -1:
            before = row['privateBytes']
            release[row['step']] = {}
        else:
            release[row['step']][row['seconds']] = dict(
                recoveredMiB=(before - row['privateBytes']) / 1048576,
                above12MiB=(row['privateBytes'] - points[3]['privateBytes']) / 1048576 if count >= 12 else None)
    extra = {"gpu": gpu} if gpu else {}
    warmup = [r for r in rows if r['kind'] == 'warmup']
    mode = plan.get('timing')
    if mode and (gpu or len(warmup) != 1 or warmup[0]['us'] - warmup[0]['startUs'] < 2200000
                 or warmup[0]['us'] > loads[0]['startUs'] or plan['mode'] not in ('single', 'reload')
                 or plan['release'] != 'short' or plan.get('playMs')):
        raise ValueError('missing or altered timing control')
    if not mode and warmup:
        raise ValueError('extra wait in memory test')
    if mode and mode != 'control':
        extra['timings'] = load_timing(rows, loads)
    elif any(r['kind'] == 'timeline' for r in rows):
        raise ValueError('extra event client in memory test')
    return dict(release=release, intervals=intervals(points, [r['swapUs'] for r in loads], loading),
                attempts=sum(t[1] for t in targets), confirmed=len(loads),
                superseded=sum(t[1] - 1 for t in targets), seeks=rounds[-1]['seeks'],
                threads=Counter(row['threadSetting'] for row in rounds), peakMiB=max(p['privateBytes'] for p in points) / 1048576,
                settledMiB=rest[1]['privateBytes'] / 1048576,
                medianLoadMs=median(r['swapUs'] - r['startUs'] for r in loads) / 1000,
                firstLoadMs=(loads[0]['swapUs'] - loads[0]['startUs']) / 1000, **extra)


def main():
    parser = arguments()
    suite = parser.add_mutually_exclusive_group()
    suite.add_argument('--modes', choices=MODES, nargs='+')
    suite.add_argument('--layers', choices=LAYERS, nargs='+')
    suite.add_argument('--windows', choices=WINDOWS, nargs='+')
    parser.add_argument('--workers', type=int, default=10)
    parser.add_argument('--rounds', type=int, choices=ROUNDS, default=96)
    parser.add_argument('--intro', choices=('manual', 'auto', 'none'), default='manual')
    parser.add_argument('--release', choices=('short', 'release', 'hold'), default='short')
    parser.add_argument('--dwell-ms', type=int, default=350)
    parser.add_argument('--play-ms', type=int, default=0)
    parser.add_argument('--readback', action='store_true')
    parser.add_argument('--automatic', action='store_true')
    parser.add_argument('--cycle', type=int, help='load an ordered folder of A/B copies, cycling over its first N items')
    parser.add_argument('--gpu-memory', action='store_true', help='record process DXGI usage in a separate run')
    parser.add_argument('--timing', choices=('control', 'events', 'verbose'),
                        help='observe engine load events and UI heartbeats in a separate diagnostic run')
    args = parser.parse_args()
    if args.timing and (not args.modes or set(args.modes) - {'single', 'reload'} or args.play_ms
                        or args.release != 'short'):
        parser.error('--timing requires single or reload without active playback or staged teardown')
    if args.play_ms and (not args.modes or set(args.modes) - {'single', 'reload'} or args.intro != 'none'
                         or not 300 <= args.play_ms <= 1500 or args.play_ms >= args.dwell_ms):
        parser.error('--play-ms requires single or reload, no intro and 300–1500 ms shorter than the dwell')
    if args.gpu_memory and (args.layers or args.windows or args.timing):
        parser.error('use GPU diagnostics in dedicated full-window trials')
    if args.windows and args.automatic:
        parser.error('the window control has no decoder')
    if not 0 <= args.dwell_ms <= 2000 or not 0 <= args.workers <= 32:
        parser.error('expected a dwell of 0–2000 ms and 0–32 workers')
    if args.cycle is not None:
        if not args.modes or set(args.modes) - {'single', 'idle'}:
            parser.error('--cycle requires single or idle in a dedicated directory of A/B copies')
        media = ordered_media(args.media)
        if not 2 <= args.cycle <= len(media) or args.cycle % 2 or args.rounds % args.cycle:
            parser.error('--cycle must be an even number of items dividing the round count')
    else:
        media = [] if args.windows else [(args.media / f'长片 {clip}.mp4').resolve(strict=True).as_posix() for clip in 'AB']
    if (args.layers or args.windows) and (args.intro == 'auto' or args.readback or args.release != 'short'):
        parser.error('automatic intro, readback and staged release require the full window')
    args.output.mkdir(parents=True)
    inputs = Inputs()
    for name in args.windows or args.layers or args.modes or MODES:
        plan = dict(media=media, rounds=args.rounds, dwellMs=args.dwell_ms, automatic=args.automatic)
        if args.windows:
            plan.update(scenario='workers', window=name, workers=args.workers)
        elif args.layers:
            plan.update(scenario='layer', layer=name, seek=args.intro == 'manual')
        else:
            plan.update(scenario='switch', mode=name, intro=args.intro, readback=args.readback, release=args.release,
                        playMs=args.play_ms)
            if args.cycle is not None:
                plan['cycle'] = args.cycle
            if args.gpu_memory:
                plan['gpuMemory'] = True
            if args.timing:
                plan['timing'] = args.timing
        folder = args.output / name
        rows = run(args.build, folder, plan, args.revision, inputs, qt=args.qt, native_dpr=args.native_dpr)
        validate_run = validate_window if args.windows else validate_layer if args.layers else validate
        summary = validate_run(rows)
        write(folder / 'summary.json', summary)
        print({k: v for k, v in summary.items() if k not in ('timings', 'gpu')}, flush=True)
        if 'timings' in summary:
            print('Loads of at least one second:', summary['timings']['atLeastOneSecond'], flush=True)


if __name__ == '__main__':
    main()

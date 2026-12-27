"""Run and validate 96-round diagnostics on isolated desktops. No replacement for CTest."""
import argparse
import json
import re
from pathlib import Path
import subprocess
import sys

from benchmark_inputs import Inputs

GROUPS = ('framing', 'switch', 'mixed')
INSPECTION = ('idle-switch', 'compare-fixed', 'pin-fixed', 'compare-switch', 'pin-switch')
RESOURCES = ('privateMiB', 'handles', 'gdi', 'user')
RUNNER = Path(__file__).resolve().parents[1] / 'run-background.py'


def summary(path, group, automatic):
    data = json.loads((path / f'{group}.json').read_text(encoding='utf-8-sig'))
    info = data['details']
    if data['passed'] is not True or info['group'] != group or info['automatic'] != automatic:
        raise ValueError(f'{path}: wrong or failed run')
    samples = info['checkpointResources']
    if [s['round'] for s in samples] != list(range(4, 97, 4)):
        raise ValueError(f'{path}: incomplete checkpoint series')
    fixed = group == 'framing' or group.endswith('-fixed')
    checks = data['checks']
    if (not checks or any(c['passed'] is not True for c in checks)
            or checks[-1]['name'] != 'all 96 diagnostic rounds sampled at rest'):
        raise ValueError(f'{path}: missing or failed assertions')
    # Two queue requests in one turn normally lead to a single loadfile. Check
    # this against actual submissions, not just the change in generation.
    ready = [c['name'] for c in checks if c['name'].startswith('latest item ')]
    items = [1] if fixed else [1] + [1, 2] * 48
    log = (path / f'{group}.log').read_text(encoding='utf-8-sig')
    submitted = [line for line in log.splitlines() if line.startswith('loadfile submitted:')]
    if (ready != [f'latest item {item}, generation {2 * i + 1} loaded' for i, item in enumerate(items)]
            or len(submitted) != len(items)
            or any(not re.search(r'[/\\]长片 ' + 'AB'[item - 1] + r'\.mp4 \(', line)
                   for line, item in zip(submitted, items))
            or any(s['generation'] != (1 if fixed else 2 * s['round'] + 1) for s in samples)):
        raise ValueError(f'{path}: wrong file, submission count or generation')
    threads = 0 if automatic or fixed or info['logicalProcessors'] <= 8 else 8
    if info['firstThreadSetting'] != 0 or any(s['decoderThreadSetting'] != threads for s in samples):
        raise ValueError(f'{path}: unexpected decoder thread setting')
    if any(s['liveFramebuffers'] != 1 for s in samples):
        raise ValueError(f'{path}: incorrect framebuffer count')
    dwell = []
    if group in INSPECTION:
        dwell = [row['dwellMs'] for row in info['roundTimes']]
        if len(dwell) != 96 or min(dwell) < 350:
            raise ValueError(f'{path}: missing or short dwell')
        for row in [*samples, info['settled']]:
            if (any(row[k] for k in ('references', 'overlays', 'pending', 'navigationReads', 'dragging', 'comparing'))
                    or row['players'] != 1 or row['liveFramebuffers'] != 1 or row['decoderThreadSetting'] != threads
                    or row['textureWidth'] <= 0 or row['textureHeight'] <= 0):
                raise ValueError(f'{path}: retained reference, work or unexpected renderer state')
    if group != 'mixed' and len({(s['width'], s['height']) for s in samples}) != 1:
        raise ValueError(f'{path}: viewport changed')
    measurements = {}
    for key in RESOURCES:
        checkpoints = {str(n): samples[n // 4 - 1][key] for n in (12, 32, 64, 96)}
        checkpoints['peak'] = max(s[key] for s in samples)
        checkpoints['settled'] = info['settled'][key]
        for a, b in [('12', '32'), ('32', '64'), ('64', '96'), ('12', '96'), ('96', 'settled')]:
            checkpoints[f'{a}-{b}'] = checkpoints[b] - checkpoints[a]
        measurements[key] = checkpoints
    return dict(group=group, automatic=automatic, threadSetting=threads,
                submissions=len(submitted), loaded=len(ready), checks=len(checks),
                resources=measurements, path=str(path), dpr=info['dpr'], dwellMs=dwell,
                sizes=[[s['width'], s['height']] for s in samples],
                qt=data['qt'], mpv=info['mpv'], hwdec=info['hwdec'], refresh=info['refreshRate'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('fixtures', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--qt', default='C:/lang/qt/6.11.3/msvc2022_64')
    parser.add_argument('--native-dpr', type=float, default=2)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--groups', nargs='+', choices=GROUPS, default=GROUPS)
    mode.add_argument('--inspection', action='store_true', help='pair switch runs and isolate pin and comparison costs')
    parser.add_argument('--reverse', action='store_true', help='run groups and roles in the opposite order')
    parser.add_argument('--summarize-only', action='store_true')
    args = parser.parse_args()
    if not args.summarize_only:
        args.output.mkdir(parents=True)
    rows = []
    builds = [('baseline', args.baseline), ('candidate', args.candidate)]
    inputs = Inputs()
    sizes = {}
    if args.inspection:
        schedule = [('switch', False, role, build) for role, build in builds]
        schedule += [(name, False, 'candidate', args.candidate) for name in INSPECTION]
    else:
        schedule = [(group, automatic, role, build) for group in args.groups for automatic in (True, False)
                    for role, build in (builds if automatic else builds[::-1])]
    if args.reverse:
        schedule.reverse()
    for group, automatic, role, build in schedule:
        folder = args.output / f'{group}-{"auto" if automatic else "policy"}-{role}'
        if not args.summarize_only:
            cmd = [sys.executable, str(RUNNER), 'stress', '--', '-BuildDir', str(build),
                   '-FixtureDir', str(args.fixtures), '-ReportDir', str(folder),
                   '-LongRun', group, '-QtRoot', str(args.qt), '-NativeDpr', str(args.native_dpr)]
            if automatic:
                cmd.append('-AutomaticThreads')
            print(folder.name, flush=True)
            subprocess.run(cmd, check=True)
        row = summary(folder, group, automatic)
        inputs.check(folder, {'zopana_playback_release.exe', 'zopana.exe', 'libmpv-2.dll',
                              '长片 A.mp4', '长片 B.mp4'}, role,
                     **{key: row[key] for key in ('qt', 'mpv', 'dpr', 'hwdec', 'refresh')})
        if row['hwdec'] != 'no' or sizes.setdefault('switch' if args.inspection else group, row['sizes']) != row['sizes']:
            raise ValueError(f'{folder}: different decoder or viewport trajectory')
        rows.append(dict(role=role, **row))
        (args.output / 'summary.json').write_text(
            json.dumps(dict(hashes=inputs.hashes, config=inputs.config, runs=rows), indent=2, ensure_ascii=False) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()

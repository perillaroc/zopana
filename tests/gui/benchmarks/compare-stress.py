"""Run and validate 96-round diagnostics on isolated desktops. No replacement for CTest."""
import argparse
import json
from pathlib import Path
import subprocess
import sys

from benchmark_inputs import Inputs

GROUPS = ('framing', 'switch', 'mixed')
RESOURCES = ('privateMiB', 'handles', 'gdi', 'user')
RUNNER = Path(__file__).resolve().parents[1] / 'run-background.py'


def summary(path, group, automatic):
    data = json.loads((path / f'{group}.json').read_text(encoding='utf-8-sig'))
    info = data['details']
    if not data['passed'] or info['group'] != group or info['automatic'] != automatic:
        raise ValueError(f'{path}: wrong or failed run')
    samples = info['checkpointResources']
    if [s['round'] for s in samples] != list(range(4, 97, 4)):
        raise ValueError(f'{path}: incomplete checkpoint series')
    threads = 0 if automatic or group == 'framing' or info['logicalProcessors'] <= 8 else 8
    if info['firstThreadSetting'] != 0 or any(s['decoderThreadSetting'] != threads for s in samples):
        raise ValueError(f'{path}: unexpected decoder thread setting')
    if any(s['liveFramebuffers'] != 1 for s in samples):
        raise ValueError(f'{path}: incorrect framebuffer count')
    step = 0 if group == 'framing' else 8
    if any(b['generation'] - a['generation'] != step for a, b in zip(samples, samples[1:])):
        raise ValueError(f'{path}: unexpected media generation')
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
                resources=measurements, path=str(path), dpr=info['dpr'],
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
    parser.add_argument('--groups', nargs='+', choices=GROUPS, default=GROUPS)
    parser.add_argument('--summarize-only', action='store_true')
    args = parser.parse_args()
    if not args.summarize_only:
        args.output.mkdir(parents=True)
    rows = []
    builds = [('baseline', args.baseline), ('candidate', args.candidate)]
    inputs = Inputs()
    sizes = {}
    for group in args.groups:
        for automatic in (True, False):
            for role, build in (builds if automatic else builds[::-1]):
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
                if row['hwdec'] != 'no' or sizes.setdefault(group, row['sizes']) != row['sizes']:
                    raise ValueError(f'{folder}: different decoder or viewport trajectory')
                rows.append(dict(role=role, **row))
                (args.output / 'summary.json').write_text(
                    json.dumps(dict(hashes=inputs.hashes, config=inputs.config, runs=rows), indent=2, ensure_ascii=False) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()

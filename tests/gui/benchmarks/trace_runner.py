"""Run a single playback plan on an isolated desktop and retain failure evidence."""
import argparse
from datetime import datetime
import json
from pathlib import Path
import subprocess
import sys

from benchmark_inputs import Inputs
from trace_evidence import decoder, read_trace, validate_loads

RUNNER = Path(__file__).resolve().parents[1] / 'run-background.py'
PROGRAMS = {'zopana_playback_trace.exe', 'zopana.exe', 'libmpv-2.dll'}


def write(path, value):
    path.write_text(json.dumps(value, indent=2, ensure_ascii=False, allow_nan=False) + '\n', encoding='utf-8')


def collect(folder, plan, revision, inputs, role=''):
    status = json.loads((folder / 'status.json').read_text(encoding='utf-8'))
    env = json.loads((folder / 'environment.json').read_text(encoding='utf-8-sig'))
    if status['exit'] != 0 or not revision or env['revision'] != revision:
        raise ValueError(f'{folder}: missing completion or different revision')
    rows = read_trace(folder, plan['scenario'])
    if {k: v for k, v in rows[0].items() if k not in ('us', 'seq', 'kind')} != plan:
        raise ValueError(f'{folder}: plan mismatch')
    names = [Path(p).name for p in plan['media']]
    if len(set(names)) != len(names):
        raise ValueError('duplicate fixture name')
    inputs.check(folder, PROGRAMS | set(names), role)
    return rows


def run(build, folder, plan, revision, inputs, role='', qt='C:/lang/qt/6.11.3/msvc2022_64', native_dpr=2):
    build = build.resolve(strict=True)
    folder = folder.resolve()
    folder.mkdir(parents=True)
    write(folder / 'plan.json', plan)
    command = [sys.executable, str(RUNNER), 'trace', '--', '-BuildDir', str(build), '-ReportDir', str(folder),
               '-Revision', revision, '-QtRoot', str(qt), '-NativeDpr', str(native_dpr)]
    status = dict(command=command, start=datetime.now().astimezone().isoformat(), exit=None)
    write(folder / 'status.json', status)
    print(folder, flush=True)
    try:
        for name in PROGRAMS:
            if not (build / name).is_file():
                raise FileNotFoundError(build / name)
        with (folder / 'runner.log').open('wb') as log:
            result = subprocess.run(command, timeout=1800, stdout=log, stderr=subprocess.STDOUT)
            status['exit'] = result.returncode
            result.check_returncode()
    finally:
        status['end'] = datetime.now().astimezone().isoformat()
        write(folder / 'status.json', status)
    return collect(folder, plan, revision, inputs, role)


def arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('media', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--revision', required=True)
    parser.add_argument('--qt', type=Path, default='C:/lang/qt/6.11.3/msvc2022_64')
    parser.add_argument('--native-dpr', type=float, default=2)
    return parser


def identity(rows):
    a, b = 'switch-a.mp4', 'switch-b.mp4'
    loads = validate_loads(rows, [(a, 1), (a, 1), (b, 2)])
    env = [r for r in rows if r['kind'] == 'environment']
    if len(env) != 1 or env[0]['devicePixelRatio'] != 1:
        raise ValueError('expected one effective DPR 1 environment')
    decoder('no', [env[0]['hwdec']] + [r['decoder'] for r in loads])
    observed = [(r['generation'], r['clip'], r['frame'], r['value']) for r in rows if r['kind'] == 'marker']
    expected = [(g, clip, frame, 0b10101 << 15 | clip << 12 | frame)
                for g, clip in ((1, 1), (2, 1), (4, 2)) for frame in (0, 100)]
    if observed != expected:
        raise ValueError('missing or incorrect marker')


if __name__ == '__main__':
    args = arguments().parse_args()
    fixtures = [(args.media / f'switch-{s}.mp4').resolve(strict=True).as_posix() for s in 'ab']
    identity(run(args.build, args.output, dict(scenario='identity', media=fixtures), args.revision, Inputs(),
                 qt=args.qt, native_dpr=args.native_dpr))

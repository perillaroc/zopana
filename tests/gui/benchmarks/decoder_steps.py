"""Check decoder-specific step studies without changing the strict software comparison."""
import argparse
from datetime import datetime
import json
from pathlib import Path
import runpy
import subprocess
import sys

from benchmark_inputs import Inputs
from decoder_evidence import HW, picture_format
from trace_evidence import decoder
from trace_runner import RUNNER, write

validate_steps = runpy.run_path(str(Path(__file__).with_name('compare-steps.py')))['validate_steps']


def read(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def active_paths(events, intervals):
    if (not events or not intervals or not any(e.get('decoder') for e in events if e['event'] == 'property-change')
            or any(b['observedUs'] < a['observedUs'] for a, b in zip(events, events[1:]))):
        raise ValueError('missing or reordered decoder observations')
    paths = []
    previous = entry = generation = 0
    for item in intervals:
        if (not previous <= item['beginUs'] < item['endUs'] or item['entry'] <= entry
                or item['generation'] <= generation or item['epoch'] <= 0):
            raise ValueError('wrong step interval')
        previous, entry, generation = item['endUs'], item['entry'], item['generation']
        life = [e['event'] for e in events if e['entry'] == entry and e['event'] in ('start-file', 'file-loaded')]
        if life != ['start-file', 'file-loaded']:
            raise ValueError('missing start or file-loaded event')
        paths.extend((item['firstDecoder'], item['decoder']))
        paths.extend(e['decoder'] for e in events if e['event'] == 'property-change' and e['entry'] == entry
                     and item['beginUs'] <= e['observedUs'] <= item['endUs'])
    return paths


def collect(folder, requested, inputs, media=None, *, revision):
    status = read(folder / 'status.json')
    if (status['exit'] != 0 or status['requested'] != requested or not revision or status['revision'] != revision
            or read(folder / 'environment.json')['revision'] != revision):
        raise ValueError('missing completion, wrong request or different revision')
    lines = (folder / 'probe.log').read_text(encoding='utf-8-sig').splitlines()
    if 'COMPLETE decoder study' not in lines or not any(s.startswith('PASS ') for s in lines):
        raise ValueError('missing completion or no checks')
    info = read(folder / 'decoder.json')
    if info['requested'] != requested or info['code'] or info['setting'] != requested:
        raise ValueError('decoder option rejected')
    events = info['changes']
    keys = ('cfr', 'vfr') if media is None else ('format',)
    paths = active_paths(events, [info[k] for k in keys])
    expected = {'zopana_playback_frames.exe', 'zopana.exe', 'libmpv-2.dll'}
    if media is None:
        inputs.check(folder, expected | {'cfr.mkv', 'vfr.mkv'})
        for rate in ('cfr', 'vfr'):
            frames = read(folder / f'{rate}-frames.json')['frames']
            times = [float(r['best_effort_timestamp_time']) for r in frames]
            if (len(times) < 3 or times != sorted(set(times)) or
                    (len({round(b - a, 3) for a, b in zip(times, times[1:])}) > 1) != (rate == 'vfr')):
                raise ValueError('incorrect frame table')
            for point in ('1.20', '4.40', '7.44'):
                stem = f'{rate}-{point}'
                ref, step = [(folder / f'{stem}-{kind}.png').read_bytes() for kind in ('seek', 'step')]
                if not ref or ref != step:
                    raise ValueError('reverse step differs from independent seek')
    else:
        rows = read(folder / '4k-timings.json')
        frames = read(folder / '4k-frames.json')['frames']
        keys = [i for i, row in enumerate(frames) if row['key_frame']]
        high = media.name in ('avc-60.mp4', 'hevc-60.mp4')
        if not high and (len(frames) != 540 or any(
                abs(float(r['best_effort_timestamp_time']) - i / 30) >= .000001 for i, r in enumerate(frames))):
            raise ValueError('incorrect original 4K timestamps')
        validate_steps(folder, rows, frames, keys, high_rate=high)
        identity = ('dpr', 'refresh', 'qt', 'mpv', 'viewportWidthPx', 'viewportHeightPx')
        inputs.check(folder, expected | {media.name}, **{key: rows[0][key] for key in identity})
        for row in rows:
            if (row['entry'] != info['format']['entry'] or row['generation'] != info['format']['generation']
                    or any(row[k] != rows[0][k] for k in identity)):
                raise ValueError('mixed frame identities')
            paths.extend(row[k] for k in ('hwdec', 'decoderBefore', 'decoderAfter'))
    result = dict(path=decoder(requested, paths), observations=len(paths),
                  checks=sum(s.startswith('PASS ') for s in lines),
                  warnings=[e for e in events if e['event'] == 'log-message'])
    if media is not None:
        result['formats'] = [picture_format(info['format'], 4 if media.name == 'hevc-60.mp4' else 0)]
        result['samples'] = rows
    return result


def run(build, fixtures, folder, requested, inputs, media=None, *, revision, qt='C:/lang/qt/6.11.3/msvc2022_64'):
    folder = folder.resolve()
    if folder.exists():
        raise FileExistsError(folder)
    folder.parent.mkdir(parents=True, exist_ok=True)
    cmd = [sys.executable, str(RUNNER), 'steps', '--', '-BuildDir', str(build.resolve(strict=True)),
           '-FixtureDir', str(fixtures.resolve(strict=True)), '-ReportDir', str(folder),
           '-StudyDecoder', requested, '-Revision', revision, '-QtRoot', str(qt)]
    if media is not None:
        cmd.extend(['-Study', '-StudyMedia', str(media.resolve(strict=True))])
    else:
        cmd.append('-Cadence')
    record = dict(command=cmd, requested=requested, revision=revision,
                  start=datetime.now().astimezone().isoformat(), exit=None)
    log = folder.parent / (folder.name + '.log')
    write(folder.parent / (folder.name + '.attempt.json'), record)
    try:
        with log.open('xb') as stream:
            proc = subprocess.run(cmd, stdout=stream, stderr=subprocess.STDOUT, timeout=600)
            record['exit'] = proc.returncode
            proc.check_returncode()
    finally:
        record['end'] = datetime.now().astimezone().isoformat()
        write(folder.parent / (folder.name + '.attempt.json'), record)
        if folder.is_dir():
            write(folder / 'status.json', record)
    result = collect(folder, requested, inputs, media, revision=revision)
    write(folder / 'summary.json', result)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('fixtures', type=Path)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--revision', required=True)
    parser.add_argument('--request', choices=('no', HW), required=True)
    parser.add_argument('--media', type=Path, help='4K study file. Omit for fixed/variable cadence checks.')
    parser.add_argument('--qt', default='C:/lang/qt/6.11.3/msvc2022_64')
    args = parser.parse_args()
    result = run(args.build, args.fixtures, args.folder, args.request, Inputs(), args.media,
                 revision=args.revision, qt=args.qt)
    print(result['path'], args.folder / 'summary.json')

"""Check three 30-step runs on the original 4K fixture and three controlled GOPs."""
import argparse
from collections import defaultdict
import json
from math import isfinite
from pathlib import Path
from statistics import median
import subprocess
import sys

from benchmark_inputs import Inputs

RUNNER = Path(__file__).resolve().parents[1] / 'run-background.py'
GOPS = (30, 90, 250)


def encode(folder):
    # Split one stream of raw frames before encoding. Match the base fixture
    # settings and suppress extra scene cuts for the three controlled encodes.
    cmd = ['ffmpeg', '-nostdin', '-hide_banner', '-loglevel', 'error', '-n',
           '-f', 'lavfi', '-i', 'testsrc2=size=3840x2160:rate=30:duration=18',
           '-f', 'lavfi', '-i', 'sine=frequency=220:sample_rate=48000:duration=18',
           '-filter_complex', '[0:v]split=3[a][b][c]']
    for label, gop in zip('abc', GOPS):
        cmd.extend(['-map', f'[{label}]', '-map', '1:a', '-c:v', 'libx264', '-threads', '4',
                    '-preset', 'ultrafast', '-crf', '28', '-pix_fmt', 'yuv420p', '-g', str(gop),
                    '-sc_threshold', '0', '-c:a', 'aac', '-b:a', '96k', str(folder / f'gop-{gop}.mp4')])
    (folder / 'encode.json').write_text(json.dumps(cmd, indent=2), encoding='utf-8')
    subprocess.run(cmd, check=True)


def validate_steps(folder, samples, frames, keys):
    eligible = [i for i in keys if 2 <= i < len(frames) - 2]
    if len(eligible) < 2 or keys[0] != 0:
        raise ValueError(f'{folder}: missing keyframes')
    expected = [('after-seek', n) for n in (38, 142, 265, 347, 413, 490)]
    for key in (eligible[len(eligible) // 3], eligible[2 * len(eligible) // 3]):
        expected.extend(('after-seek', key + i) for i in range(-1, 3))
        expected.extend(('backward', key + i) for i in range(2, -2, -1))
        expected.extend(('forward', key + i) for i in range(-2, 2))
    if len(samples) != len(expected):
        raise ValueError(f'{folder}: missing steps')
    for row, (scenario, start) in zip(samples, expected):
        target = start + (1 if scenario == 'forward' else -1)
        if row['scenario'] != scenario or row['commands'] != 1 or not row['paused']:
            raise ValueError(f'{folder}: wrong operation at frame {start}')
        for name, index in [('from', start), ('target', target)]:
            distance = index - max(k for k in keys if k <= index)
            if (row[name + 'Frame'] != index or row[name + 'KeyDistance'] != distance
                    or not abs(row[name] - float(frames[index]['best_effort_timestamp_time'])) < .00001):
                raise ValueError(f'{folder}: wrong {name} at frame {start}')
        if not abs(row['confirmed'] - row['target']) < .00001:
            raise ValueError(f'{folder}: wrong position at frame {target}')
        if scenario == 'forward' and row['positionReads'] not in (0, 1):
            raise ValueError(f'{folder}: excess time reads')
        for metric in ('keyToSwapMs', 'keyToPositionMs', 'keyToRestartMs'):
            if metric == 'keyToRestartMs' and metric not in row:
                continue
            if not isfinite(row[metric]) or row[metric] < 0:
                raise ValueError(f'{folder}: invalid {metric}')


def collect(root, names):
    absolute, relative = defaultdict(list), defaultdict(list)
    frames, stats = {}, {}
    inputs = Inputs()
    viewport = None
    for name in names:
        rows = []
        for n in range(1, 4):
            folder = root / f'{name}-{n}'
            data = json.loads((folder / '4k-frames.json').read_text(encoding='utf-8-sig'))['frames']
            keys = [i for i, row in enumerate(data) if row['key_frame']]
            if (len(data) != 540 or frames.setdefault(name, keys) != keys
                    or any(not abs(float(f['best_effort_timestamp_time']) - i / 30) < .000001
                           for i, f in enumerate(data))):
                raise ValueError(f'{folder}: incomplete or inconsistent frame table')
            if name != 'original' and keys != list(range(0, 540, int(name.split('-')[1]))):
                raise ValueError(f'{folder}: unexpected spacing {keys}')
            samples = json.loads((folder / '4k-timings.json').read_text(encoding='utf-8'))
            validate_steps(folder, samples, data, keys)
            media = 'motion-4k.mp4' if name == 'original' else f'{name}.mp4'
            fields = ('dpr', 'qt', 'mpv', 'refresh', 'hwdec')
            inputs.check(folder, {'zopana_playback_frames.exe', 'zopana.exe', 'libmpv-2.dll', media},
                         **{k: samples[0][k] for k in fields})
            for i, row in enumerate(samples):
                size = (row['viewportWidthPx'], row['viewportHeightPx'])
                if viewport is None:
                    viewport = size
                if size != viewport or row['hwdec'] != 'no' or any(row[k] != inputs.config[k] for k in fields):
                    raise ValueError(f'{folder}: configuration or step mismatch')
                if i < 6:
                    absolute[f"{name}/{row['fromFrame']}"].append(row)
                else:
                    key = f"{name}/{row['scenario']}/{row['targetKeyDistance']}"
                    relative[key].append(row)
            rows.extend(samples)
        stats[name] = dict(steps=len(rows), forwardReads=sum(r['positionReads'] for r in rows if r['scenario'] == 'forward'),
                           missingRestart={s: sum('keyToRestartMs' not in r for r in rows if r['scenario'] == s)
                                           for s in ('after-seek', 'forward', 'backward')})

    def table(groups):
        result = {}
        for name, rows in groups.items():
            entry = {'n': len(rows)}
            for metric in ('keyToRestartMs', 'keyToSwapMs', 'keyToPositionMs'):
                times = [row[metric] for row in rows if metric in row]
                entry[metric] = median(times) if len(times) == len(rows) else None
            result[name] = entry
        return result

    return dict(viewport=viewport, hashes=inputs.hashes, config=inputs.config, keyframes=frames, checks=stats,
                byFrame=table(absolute), byKeyDistance=table(relative))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('fixtures', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--qt', default='C:/lang/qt/6.11.3/msvc2022_64')
    parser.add_argument('--summarize-only', action='store_true')
    args = parser.parse_args()
    names = ['original', *(f'gop-{g}' for g in GOPS)]
    if not args.summarize_only:
        args.output.mkdir(parents=True)
        encode(args.output)
        for n in range(1, 4):
            for name in (names if n != 2 else names[::-1]):
                folder = args.output / f'{name}-{n}'
                cmd = [sys.executable, str(RUNNER), 'steps', '--', '-Study', '-BuildDir', str(args.build),
                       '-FixtureDir', str(args.fixtures), '-QtRoot', str(args.qt), '-ReportDir', str(folder)]
                if name != 'original':
                    cmd += ['-StudyMedia', str(args.output / f'{name}.mp4')]
                print(folder.name, flush=True)
                subprocess.run(cmd, check=True)
    summary = collect(args.output, names)
    (args.output / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()

"""Measure thread creation, OpenGL drawing and swaps without Qt or libmpv."""
import argparse
import csv
from datetime import datetime
from hashlib import sha256
import json
from pathlib import Path
import runpy
import subprocess
import sys

DEFAULT_MODES = ('plain', 'idle', 'draw', 'present')
MODES = DEFAULT_MODES + ('never', 'halfway', 'twice')
STEPS = (12, 32, 64, 96, 160, 256, 384, 512)
COLUMNS = 'round joined swaps ms privateBytes workingSet privateRegions largest handles gdi user'.split()


def read_trial(path, mode, threads, rounds):
    if mode not in MODES or not 0 <= threads <= 32 or rounds not in (32, 96, 256, 512):
        raise ValueError('unexpected control or repetition count')
    with path.open(encoding='utf-8', newline='') as f:
        device = f.readline().strip().split('\t')
        gl = len(device) == 3 and device[0] == 'GL' and all(device)
        if (mode == 'plain' and device != ['GDI']) or (mode != 'plain' and not gl):
            raise ValueError('expected device name and version for GL only')
        reader = csv.DictReader(f)
        if reader.fieldnames != COLUMNS:
            raise ValueError('unexpected memory counters')
        rows = []
        for line in reader:
            if None in line or None in line.values():
                raise ValueError('malformed row')
            rows.append({k: int(v) for k, v in line.items()})
    if [r['round'] for r in rows] != [*range(0, rounds + 1, 4), -1, -2]:
        raise ValueError('missing measurement or teardown')
    for i, row in enumerate(rows):
        n = row['round'] if row['round'] >= 0 else rounds
        expected = int(mode in ('idle', 'draw', 'present', 'twice'))
        if mode == 'present':
            expected += n
        if mode in ('halfway', 'twice') and n >= rounds // 2:
            expected += 1
        if (row['joined'] != n * threads or row['swaps'] != expected
                or not 0 < row['largest'] <= row['privateRegions']
                or min(row['gdi'], row['user'], row['ms']) < 0
                or min(row['workingSet'], row['privateBytes'], row['handles']) <= 0
                or (i and row['ms'] - rows[i - 1]['ms'] < (3000 if row['round'] < 0 else 200))):
            raise ValueError(f'invalid sample {i} for {mode}/{threads}')
    by_round = {r['round']: r for r in rows}

    def change(start, end):
        return {name: by_round[end][name] - by_round[start][name] for name in COLUMNS[1:]}

    return dict(device=device, afterWarmup=change(12, rounds),
                firstHalf=change(0, rounds // 2), secondHalf=change(rounds // 2, rounds),
                intervals={f'{a}-{b}': change(a, b) for a, b in zip(STEPS, STEPS[1:]) if b <= rounds},
                held=change(rounds, -1), closed=change(-1, -2))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--rounds', type=int, choices=(32, 96, 256, 512), default=96)
    parser.add_argument('--workers', type=int, default=10)
    parser.add_argument('--modes', nargs='+', choices=MODES, default=DEFAULT_MODES)
    parser.add_argument('--reverse', action='store_true')
    args = parser.parse_args()
    if not 1 <= args.workers <= 32 or len(set(args.modes)) != len(args.modes):
        parser.error('expected 1–32 workers and distinct modes')
    gui = Path(__file__).resolve().parents[1]
    sys.path.insert(0, str(gui))
    run = runpy.run_path(str(gui / 'run-background.py'))['run']
    program = (args.build / 'zopana_wgl_memory.exe').resolve(strict=True)
    out = args.output.resolve()
    out.mkdir(parents=True)
    digest = sha256(program.read_bytes()).hexdigest()
    trials = [(mode, n) for mode in args.modes for n in (0, args.workers)]
    if args.reverse:
        trials.reverse()
    report = dict(program=str(program), sha256=digest, rounds=args.rounds, trials=trials, results={})
    device = None
    for mode, workers in trials:
        name = f'{mode}-{workers}'
        path = out / (name + '.csv')
        command = [str(program), mode, str(workers), str(args.rounds), str(path)]
        status = dict(start=datetime.now().astimezone().isoformat(), command=command, exit=None)

        def save():
            (out / (name + '.json')).write_text(json.dumps(status, indent=2) + '\n', encoding='utf-8')

        save()
        try:
            if sha256(program.read_bytes()).hexdigest() != digest:
                raise ValueError('different executable')
            status['exit'] = run(command)
            if status['exit'] != 0:
                raise subprocess.CalledProcessError(status['exit'], command)
        finally:
            status['end'] = datetime.now().astimezone().isoformat()
            save()
        result = read_trial(path, mode, workers, args.rounds)
        if mode != 'plain':
            if device is not None and result['device'] != device:
                raise ValueError('OpenGL renderer changed')
            device = result['device']
        report['results'][name] = result
        (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
        print(name, result['afterWarmup']['privateBytes'] / 1048576, 'MiB', flush=True)


if __name__ == '__main__':
    main()

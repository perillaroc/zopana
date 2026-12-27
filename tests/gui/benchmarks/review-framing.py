"""Flag paired latency changes beyond the measured same-build variation."""
import argparse
import json
from math import isfinite
from pathlib import Path
from statistics import median


def review(reference, trial):
    if reference['environment'] != trial['environment'] or reference['cases'].keys() != trial['cases'].keys():
        raise ValueError('different environment or scenarios')
    if 'imageBaseline' in reference or 'imageBaseline' in trial:
        if (not reference['selfCompare'] or trial['selfCompare'] or reference['stress'] or trial['stress']
                or not reference.get('imageBaseline') or reference['imageBaseline'] != trial.get('imageBaseline')
                or reference['revision'] != reference['imageBaseline']
                or reference['hashes'].keys() != trial['hashes'].keys()):
            raise ValueError('different image baselines')
        for name, digest in reference['hashes'].items():
            original = name.replace('candidate/', 'baseline/')
            if (digest != reference['hashes'][original]
                    or not name.startswith('candidate/') and digest != trial['hashes'][name]):
                raise ValueError(f'changed image baseline or fixture: {name}')
    elif 'hashes' in reference:
        if (not reference['selfCompare'] or trial['selfCompare'] or reference['stress'] or trial['stress']
                or reference['hashes'] != trial['hashes'] or reference['revision'] != trial['revision']):
            raise ValueError('the same navigator build must be used for both comparisons')
    else:
        for key in ('selection', 'inputs', 'trajectories'):
            if reference[key] != trial[key]:
                raise ValueError(f'inconsistent {key}')
        for key in ('revisions', 'players', 'executables'):
            original = reference[key]['baseline']
            if not original or original != reference[key]['candidate'] or original != trial[key]['baseline']:
                raise ValueError(f'wrong self-comparison baseline for {key}')
        for case in trial['cases'].values():
            if any('navigation' not in run for run in case['candidate']['runs']):
                raise ValueError('missing candidate navigator counters')
    rows = {}
    for name, case in trial['cases'].items():
        before = reference['cases'][name]['candidateMinusBaselineUs']
        after = case['candidateMinusBaselineUs']
        if not before or before.keys() != after.keys():
            raise ValueError('different paired metrics')
        rows[name] = {}
        for field, values in after.items():
            if len(values) != 3 or len(before[field]) != 3 or not all(map(isfinite, values + before[field])):
                raise ValueError(f'{name}/{field}: three finite pairs required')
            threshold = max(map(abs, before[field]))
            rounds = [i for i, value in enumerate(values, 1) if value > threshold]
            rows[name][field] = dict(limitUs=threshold, deltasUs=values, medianUs=median(values),
                                     above=rounds, recheck=len(rounds) >= 2)
    return rows


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path, help='same-build comparison directory')
    parser.add_argument('trial', type=Path, help='alternating comparison directory')
    args = parser.parse_args()

    def read(path):
        return json.loads((path / 'comparison.json').read_text(encoding='utf-8'))

    result = review(read(args.reference), read(args.trial))
    out = args.trial / 'review.json'
    out.write_text(json.dumps(result, indent=2, allow_nan=False) + '\n', encoding='utf-8')
    for scenario, metrics in result.items():
        print(scenario, 'recheck', [k for k, v in metrics.items() if v['recheck']])
    print(out)

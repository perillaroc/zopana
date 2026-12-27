"""Reconcile a registered CTest suite with separate desktop runs and explicit retries."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import xml.etree.ElementTree as ET

from gui.background_batch import digest, program_paths

GROUPS = ('headless', 'background', 'foreground')


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def load(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def classify(tests):
    groups = {group: {} for group in GROUPS}
    seen = set()
    for test in tests:
        name = test['name']
        require(name and name not in seen, f'empty or duplicate registered name: {name}')
        seen.add(name)
        labels = {label for item in test['properties'] if item['name'] == 'LABELS' for label in item['value']}
        require(('headless' in labels) != ('gui' in labels), f'unclassified or ambiguous: {name}')
        require('background' not in labels or 'gui' in labels, f'background without gui: {name}')
        group = 'headless' if 'headless' in labels else 'background' if 'background' in labels else 'foreground'
        require(test.get('command'), f'missing test command: {name}')
        groups[group][name] = test['command']
    require(all(groups.values()), 'expected all three CTest groups')
    return groups


def junit(path):
    suite = ET.parse(path).getroot()
    cases = suite.findall('testcase')
    require(suite.tag == 'testsuite' and cases and len(cases) == int(suite.get('tests', -1)),
            f'missing or incomplete CTest results: {path}')
    results = {}
    for case in cases:
        name = case.get('name')
        require(name and name not in results, f'empty or duplicate case {name} in {path}')
        if case.find('failure') is not None or case.find('error') is not None or case.get('status') == 'fail':
            status = 'failed'
        elif case.get('status') != 'run' or case.find('skipped') is not None:
            status = 'skipped'
        else:
            output = case.findtext('system-out') or ''
            require(not re.search(r'(?m)^\s*PASS\b[^\r\n]*\(0 checks\b', output),
                    f'{name} reports zero completed checks in {path}')
            status = 'passed'
        results[name] = status
    failures = int(suite.get('failures', 0)) + int(suite.get('errors', 0))
    if 'failures' in suite.attrib or 'errors' in suite.attrib:
        require(failures == sum(s == 'failed' for s in results.values()), f'wrong JUnit failure count: {path}')
    if 'skipped' in suite.attrib or 'disabled' in suite.attrib:
        skipped = int(suite.get('skipped', 0)) + int(suite.get('disabled', 0))
        require(skipped == sum(s == 'skipped' for s in results.values()), f'wrong JUnit skip count: {path}')
    return results


def initial_batch(history):
    # The runner keeps registration order, and all cases in one invocation
    # share the parent of their numbered report. A later run can contain
    # names that had no opportunity to start in the first invocation.
    return next((Path(items[0]['report']).parent for items in history.values() if items), None)


def background(folder, registered):
    state = load(folder / 'state.json')
    require(registered == state['identity']['commands'] and set(registered) == set(state['attempts']),
            'background batch and registered commands differ')
    history = {}
    files = set()
    runs = {}
    expected = {status: set() for status in ('passed', 'failed', 'pending', 'interrupted')}
    for name, attempts in state['attempts'].items():
        history[name] = []
        for attempt in attempts:
            prev = history[name][-1]['status'] if history[name] else None
            require(prev != 'passed' and attempt['retry'] == (prev == 'failed'), f'unexpected retry for {name}')
            status = attempt['status']
            require(status in ('passed', 'failed', 'interrupted'), f'unknown status for {name}')
            path = (folder / attempt['report']).with_suffix('.xml').resolve()
            require(path.is_relative_to(folder.resolve()) and path not in files, f'invalid evidence path for {name}')
            files.add(path)
            run = runs.setdefault(path.parent, {})
            if status != 'interrupted':
                require(name not in run, f'duplicate case in one invocation: {name}')
                cases = junit(path)
                require(set(cases) == {name}, f'wrong case in {path}')
                passed = cases[name] == 'passed' and attempt['exit'] == 0
                require(status == ('passed' if passed else 'failed'), f'{name} disagrees with its JUnit file')
                run[name] = status
            history[name].append(dict(status=status, report=str(path.relative_to(folder.resolve())),
                                      retry=attempt['retry']))
        expected[history[name][-1]['status'] if history[name] else 'pending'].add(name)
    require(expected.keys() == state['groups'].keys()
            and all(sorted(names) == sorted(state['groups'][group]) for group, names in expected.items()),
            'background summary and attempt history differ')
    # The initial run may supply a custom --junit path. Resumes and
    # retries save independent aggregates next to their numbered reports.
    for directory, cases in runs.items():
        combined = directory / 'ctest.xml'
        if combined.exists():
            require(junit(combined) == cases, f'background aggregate differs from individual cases: {combined}')
    combined = folder.parent / 'background.xml'
    if combined.exists():
        first = initial_batch(history)
        require(first is not None, 'aggregate without any background attempts')
        require(junit(combined) == runs[(folder / first).resolve()],
                'initial background aggregate differs from its individual CTest reports')
    return history


def separate(registered, main, retries):
    history = {name: [] for name in registered}
    if not main.exists() and not retries:
        return history  # Keep a group that has not run yet in the expected total.
    reports = [main, *retries]
    require(len({p.resolve() for p in reports}) == len(reports), 'repeated JUnit path')
    for n, path in enumerate(reports):
        for name, status in junit(path).items():
            require(name in history, f'{name} is not registered for {main.name}')
            if n:
                require(history[name] and history[name][-1]['status'] != 'passed', f'unexpected retry of {name}')
            history[name].append(dict(status=status, report=str(path)))
    return history


def summarize(history, batch=False):
    start = initial_batch(history) if batch else None
    first = {name: items[0]['status'] if items and (not batch or Path(items[0]['report']).parent == start)
             else 'pending' for name, items in history.items()}
    final = {name: items[-1]['status'] if items else 'pending' for name, items in history.items()}
    return dict(registered=len(history), first=dict(Counter(first.values())), final=dict(Counter(final.values())),
                firstIssues={k: v for k, v in first.items() if v != 'passed'},
                interrupted=[k for k, v in history.items() if any(a['status'] == 'interrupted' for a in v)],
                retried=[k for k, v in history.items() if any(a['status'] in ('failed', 'skipped') for a in v[:-1])],
                resumed=[k for k, v in history.items() if (v and first[k] == 'pending')
                         or any(a['status'] == 'interrupted' for a in v[:-1])],
                outstanding={k: v for k, v in final.items() if v != 'passed'})


def program_changes(expected, build):
    require(expected and build.is_dir(), 'missing build or program inventory')
    current = {p.name: digest(p) for p in program_paths(build) if p.is_file()}
    return {k: 'added' if k not in expected else 'missing' if k not in current else 'changed'
            for k in sorted(expected.keys() | current.keys()) if expected.get(k) != current.get(k)}


def reconcile(run, headless=(), foreground=(), build=None):
    registered = classify(load(run / 'registered.json')['tests'])
    histories = {
        'headless': separate(registered['headless'], run / 'headless.xml', headless),
        'background': background(run / 'background', registered['background']),
        'foreground': separate(registered['foreground'], run / 'foreground.xml', foreground)
    }
    groups = {name: summarize(history, batch=name == 'background') for name, history in histories.items()}
    changes = None
    if build:
        identity = load(run / 'background/state.json')['identity']
        changes = program_changes(identity['programs'], build)
    return dict(registered=sum(group['registered'] for group in groups.values()), groups=groups,
                complete=not changes and not any(group['outstanding'] for group in groups.values()),
                programChanges=changes, attempts=histories)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('run', type=Path)
    parser.add_argument('--build', type=Path, help='check current programs against the background batch hashes')
    for name in ('headless', 'foreground'):
        parser.add_argument('--retry-' + name, type=Path, action='append', default=[])
    parser.add_argument('--output', type=Path, help='new JSON path, defaults to RUN/coverage.json')
    args = parser.parse_args()
    result = reconcile(args.run, args.retry_headless, args.retry_foreground, args.build)
    dest = args.output or args.run / 'coverage.json'
    with dest.open('x', encoding='utf-8', newline='\n') as output:
        json.dump(result, output, ensure_ascii=False, indent=2)
        output.write('\n')
    print(json.dumps(result['groups'], ensure_ascii=False, indent=2))
    if result['programChanges']:
        print('Program changes:', result['programChanges'])
    print(dest)
    raise SystemExit(0 if result['complete'] else 1)

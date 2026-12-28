"""Persistent, name-based CTest batches. Only finished single-case JUnit files count."""
import hashlib
import json
from pathlib import Path
import re
import subprocess
import time
import uuid
import xml.etree.ElementTree as ET

GUI = Path(__file__).resolve().parent


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def registry(build, regex):
    cmd = ['ctest', '--test-dir', str(build), '-L', '^background$', '--show-only=json-v1']
    if regex:
        cmd.extend(['-R', regex])
    tests = json.loads(subprocess.check_output(cmd))['tests']
    if not tests or len({test['name'] for test in tests}) != len(tests):
        raise ValueError('Empty or duplicate background test selection')
    return tests


def program_paths(build):
    return [*build.glob('zopana*.exe'), build / 'libmpv-2.dll']


def identity(build, tests):
    revision = subprocess.check_output(['git', '-C', str(GUI), 'rev-parse', 'HEAD'], text=True).strip()
    scripts = [p for root in (GUI, GUI.parent / 'fixtures') for p in root.rglob('*')
               if p.suffix in ('.ps1', '.py')]
    # CTest embeds absolute paths. Record the commands as well as the names, so a
    # reconfigured build or a replacement package cannot silently join a batch.
    inputs = set()
    for test in tests:
        cmd = test['command']
        media = Path(cmd[cmd.index('-FixtureDir') + 1])
        if not media.is_dir():
            raise ValueError(f'Missing fixtures: {media}')
        inputs.add(media)
        inputs.update(media.parent.glob('zopana-ui-m*-v1'))
        if test['name'].startswith('gui.packaging.'):
            inputs.add(Path(cmd[cmd.index('-Archive') + 1]))
    files = [path for item in inputs for path in (item.rglob('*') if item.is_dir() else [item])
             if not path.is_dir()]
    return dict(revision=revision, build=str(build), commands={t['name']: t['command'] for t in tests},
                programs={p.name: digest(p) for p in program_paths(build)},
                scripts={p.relative_to(GUI.parent).as_posix(): digest(p) for p in scripts},
                inputs={str(p): digest(p) for p in files})


def groups(state):
    result = {key: [] for key in ('passed', 'failed', 'interrupted', 'pending')}
    for name, history in state['attempts'].items():
        result[history[-1]['status'] if history else 'pending'].append(name)
    return result


def remaining(state, retry):
    current = groups(state)
    if retry:
        return current['failed']
    return current['interrupted'] + current['pending']


def save(batch, state):
    state['groups'] = groups(state)
    temp = batch / 'state.json.tmp'
    temp.write_text(json.dumps(state, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    # On Windows a reader can briefly deny rename access to the last snapshot.
    # Keep that snapshot intact and never restart CTest to retry a file operation.
    for attempt in range(6):
        try:
            temp.replace(batch / 'state.json')
            return
        except PermissionError:
            if attempt == 5:
                raise
            time.sleep(.02 * 2 ** attempt)


def validate(state, current):
    previous = state['identity']
    for key, value in current.items():
        if previous.get(key) != value:
            changed = key
            if isinstance(value, dict):
                old = previous.get(key, {})
                changed += ': ' + ', '.join(k for k in old.keys() | value.keys() if old.get(k) != value.get(k))
            raise ValueError(f'Batch mismatch ({changed}). Start a new batch without --resume or --retry-failed.')
    if set(state['attempts']) != set(current['commands']):
        raise ValueError('Batch test names changed')


def result(path, name, code):
    try:
        cases = ET.parse(path).findall('testcase')
    except (OSError, ET.ParseError) as exc:
        raise ValueError(f'Missing or truncated JUnit: {path}') from exc
    if len(cases) != 1 or cases[0].get('name') != name:
        raise ValueError(f'Expected exactly {name} in {path}')
    case = cases[0]
    if code or case.get('status') != 'run' or any(case.find(tag) is not None for tag in ('failure', 'error', 'skipped')):
        if case.find('failure') is None:
            ET.SubElement(case, 'failure', message=f'CTest exit {code}, status {case.get("status")}')
    return case


def run_batch(args, run):
    build = args.build.resolve(strict=True)
    source = args.resume or args.retry_failed
    batch = (source or args.batch or build / 'reports' / ('background-' + uuid.uuid4().hex[:12])).resolve()
    state = json.loads((batch / 'state.json').read_text(encoding='utf-8')) if source else None
    regex = state['regex'] if source else args.regex
    tests = registry(build, regex)
    current = identity(build, tests)
    pending = state.get('leavePending', []) if source else args.leave_pending
    # Retain the complete selection and an empty history for each unavailable
    # case so coverage checks still report it as outstanding.
    held = set(pending)
    if (len(pending) != len(held) or not held < set(current['commands'])
            or (source and any(state['attempts'].get(name) for name in held))):
        raise ValueError('Expected distinct, unstarted background names and at least one runnable case')
    if source:
        validate(state, current)
    else:
        batch.mkdir(parents=True)
        state = dict(identity=current, regex=regex, attempts={t['name']: [] for t in tests})
        if pending:
            state['leavePending'] = pending
    if args.stop_on_failure:
        state['stopOnFailure'] = True
    if not source or args.stop_on_failure:
        save(batch, state)
    retry = bool(args.retry_failed)
    names = [name for name in remaining(state, retry) if name not in held]
    incomplete = 1 if held else 0
    if pending:
        print('Left pending:', ', '.join(pending), flush=True)
    print(f'Batch {batch} ({len(names)} selected)', flush=True)
    if not names:
        return incomplete
    folder = batch / (('retry-' if retry else 'run-') + uuid.uuid4().hex[:12])
    folder.mkdir()
    log = args.log or folder / 'ctest.log'
    junit = args.junit or folder / 'ctest.xml'
    if log.exists() or junit.exists() or log.resolve() == junit.resolve():
        raise ValueError('Use distinct new --log and --junit paths to preserve earlier attempts')
    suite = ET.Element('testsuite', name='Zopana background')
    failures = 0
    with log.open('x', encoding='utf-8') as combined:
        for n, name in enumerate(names, 1):
            path = folder / f'{n:03d}'
            attempt = dict(status='interrupted', report=str(path.relative_to(batch)), retry=retry)
            state['attempts'][name].append(attempt)
            save(batch, state)  # also valid if the runner is killed before CTest returns
            cmd = ['ctest', '--test-dir', str(build), '-j', '1', '-L', '^background$',
                   '-R', '^' + re.escape(name) + '$', '--no-tests=error', '--output-on-failure',
                   '--output-log', str(path.with_suffix('.log')), '--output-junit', str(path.with_suffix('.xml'))]
            print(f'[{n}/{len(names)}] {name}', flush=True)
            code = run(cmd)
            case = result(path.with_suffix('.xml'), name, code)
            failed = case.find('failure') is not None
            attempt.update(status='failed' if failed else 'passed', exit=code)
            save(batch, state)
            failures += int(failed)
            combined.write(path.with_suffix('.log').read_text(encoding='utf-8-sig', errors='replace'))
            combined.flush()
            suite.append(case)
            suite.set('tests', str(n))
            suite.set('failures', str(failures))
            suite.set('time', str(sum(float(c.get('time', 0)) for c in suite)))
            ET.ElementTree(suite).write(junit, encoding='utf-8', xml_declaration=True)
            if failed and state.get('stopOnFailure'):
                print(f'Stopping after failed case {name}', flush=True)
                break
    print(f'Completed {len(suite)}, failed {failures}. History: {batch / "state.json"}')
    return 8 if failures else incomplete

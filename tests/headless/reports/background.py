"""Exercise cancellation, retry isolation, suite coverage and build identity without a desktop."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from gui import background_batch as batch

coverage = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'verify-ctest.py'))


class BackgroundTests(unittest.TestCase):
    def test_first_stage_interruption(self):
        names = ['gui.settings.preferences'] + [f'gui.done.{n}' for n in range(21)]
        names += ['gui.playback.rotation'] + [f'gui.later.{n}' for n in range(9)]
        state = {'attempts': {name: [] for name in names}}
        for n, name in enumerate(names[:22]):
            state['attempts'][name].append(dict(status='passed' if n else 'failed'))
        state['attempts'][names[22]].append(dict(status='interrupted'))
        self.assertEqual(batch.remaining(state, False), names[22:])
        self.assertEqual(batch.remaining(state, True), names[:1])
        self.assertEqual(len(batch.groups(state)['passed']), 21)

    def test_batch_resume_and_retry(self):
        names = ['gui.one', 'gui.two', 'gui.three', 'gui.four']
        tests = [dict(name=name) for name in names]
        identity = dict(commands=dict.fromkeys(names), programs={'zopana.exe': 'A'}, revision='first')
        with tempfile.TemporaryDirectory() as temp, patch.object(batch, 'registry', return_value=tests), \
                patch.object(batch, 'identity', return_value=identity):
            root = Path(temp)
            folder = root / 'batch'
            args = argparse.Namespace(build=root, batch=folder, regex=None, log=None, junit=None,
                                      resume=None, retry_failed=None, leave_pending=[], stop_on_failure=False)
            calls = []

            def run(cmd):
                name = cmd[cmd.index('-R') + 1][1:-1].replace('\\.', '.')
                calls.append(name)
                if len(calls) == 3:
                    raise KeyboardInterrupt
                fail = len(calls) == 2
                status = 'fail' if fail else 'run'
                Path(cmd[cmd.index('--output-log') + 1]).write_text(name, encoding='utf-8')
                Path(cmd[-1]).write_text(
                    f'<testsuite><testcase name="{name}" status="{status}"/></testsuite>', encoding='utf-8')
                return 8 if fail else 0

            def load():
                return json.loads((folder / 'state.json').read_text(encoding='utf-8'))

            with self.assertRaises(KeyboardInterrupt):
                batch.run_batch(args, run)
            self.assertEqual(load()['groups'], dict(passed=names[:1], failed=names[1:2],
                                                     interrupted=names[2:3], pending=names[3:]))
            args.resume = folder
            for change in [dict(revision='next'), dict(programs={'zopana.exe': 'B'}), dict(commands={})]:
                with self.assertRaisesRegex(ValueError, 'mismatch'):
                    batch.validate(load(), {**identity, **change})
            self.assertNotIn('stopOnFailure', load())
            args.stop_on_failure = True
            self.assertEqual(batch.run_batch(args, run), 0)
            self.assertTrue(load()['stopOnFailure'])
            args.stop_on_failure = False
            self.assertEqual(batch.run_batch(args, run), 0)
            args.resume, args.retry_failed = None, folder
            self.assertEqual(batch.run_batch(args, run), 0)
            self.assertEqual(calls, names[:3] + names[2:] + names[1:2])
            self.assertEqual(load()['groups']['passed'], names)
            self.assertEqual([a['status'] for a in load()['attempts']['gui.two']], ['failed', 'passed'])
            self.assertEqual([a['status'] for a in load()['attempts']['gui.three']], ['interrupted', 'passed'])

    def test_unavailable_cases_remain_registered_and_pending(self):
        names = ['gui.one', 'gui.two', 'gui.three']
        tests = [dict(name=name, command=[name]) for name in names]
        identity = dict(commands={t['name']: t['command'] for t in tests})
        with tempfile.TemporaryDirectory() as temp, patch.object(batch, 'registry', return_value=tests), \
                patch.object(batch, 'identity', return_value=identity):
            root = Path(temp)
            folder = root / 'background'
            args = argparse.Namespace(build=root, batch=folder, regex=None, log=None, junit=None,
                                      resume=None, retry_failed=None, stop_on_failure=False)
            calls = []

            def run(cmd):
                name = cmd[cmd.index('-R') + 1][1:-1].replace('\\.', '.')
                calls.append(name)
                if len(calls) == 2:
                    raise KeyboardInterrupt
                Path(cmd[cmd.index('--output-log') + 1]).write_text(name, encoding='utf-8')
                Path(cmd[-1]).write_text(
                    f'<testsuite tests="1"><testcase name="{name}" status="run"/></testsuite>', encoding='utf-8')
                return 0

            for invalid in [['gui.unknown'], names, ['gui.two', 'gui.two']]:
                args.leave_pending = invalid
                with self.assertRaisesRegex(ValueError, 'background names'):
                    batch.run_batch(args, run)
                self.assertFalse(folder.exists())
            args.leave_pending = ['gui.two']
            with self.assertRaises(KeyboardInterrupt):
                batch.run_batch(args, run)
            args.leave_pending = []
            args.resume = folder
            self.assertEqual(batch.run_batch(args, run), 1)
            self.assertEqual(batch.run_batch(args, run), 1)
            args.resume, args.retry_failed = None, folder
            self.assertEqual(batch.run_batch(args, run), 1)
            self.assertEqual(calls, ['gui.one', 'gui.three', 'gui.three'])
            history = coverage['background'](folder, identity['commands'])
            self.assertEqual(history['gui.two'], [])
            result = coverage['summarize'](history, batch=True)
            self.assertEqual(result['registered'], 3)
            self.assertEqual(result['outstanding'], {'gui.two': 'pending'})
            self.assertEqual(result['final'], {'passed': 2, 'pending': 1})

            state = json.loads((folder / 'state.json').read_text(encoding='utf-8'))
            state['leavePending'].append('gui.one')
            batch.save(folder, state)
            with self.assertRaisesRegex(ValueError, 'unstarted'):
                batch.run_batch(args, run)

    def test_stop_on_failure_preserves_unstarted_cases(self):
        names = ['gui.one', 'gui.two', 'gui.three', 'gui.four', 'gui.held']
        commands = {name: [name] for name in names}
        tests = [dict(name=name, command=cmd) for name, cmd in commands.items()]
        with tempfile.TemporaryDirectory() as temp, patch.object(batch, 'registry', return_value=tests), \
                patch.object(batch, 'identity', return_value=dict(commands=commands)):
            root = Path(temp)
            folder = root / 'background'
            args = argparse.Namespace(build=root, batch=folder, regex=None, log=None, junit=root / 'background.xml',
                                      resume=None, retry_failed=None, leave_pending=['gui.held'], stop_on_failure=True)
            calls = []

            def run(cmd):
                name = cmd[cmd.index('-R') + 1][1:-1].replace('\\.', '.')
                calls.append(name)
                # Fail twice by exit code and once through JUnit alone.
                failure = '<failure/>' if name == 'gui.three' and calls.count(name) == 1 else ''
                Path(cmd[cmd.index('--output-log') + 1]).write_text(name, encoding='utf-8')
                Path(cmd[-1]).write_text(
                    f'<testsuite tests="1"><testcase name="{name}" status="run">{failure}</testcase></testsuite>',
                    encoding='utf-8')
                return 8 if name == 'gui.two' and calls.count(name) <= 2 else 0

            self.assertEqual(batch.run_batch(args, run), 8)
            self.assertEqual(calls, names[:2])
            self.assertEqual(coverage['junit'](args.junit), {'gui.one': 'passed', 'gui.two': 'failed'})
            first = args.junit.read_bytes()
            args.batch, args.resume = None, folder
            args.leave_pending, args.stop_on_failure, args.junit = [], False, None
            self.assertEqual(batch.run_batch(args, run), 8)
            self.assertEqual(calls, names[:3])
            args.resume, args.retry_failed = None, folder
            self.assertEqual(batch.run_batch(args, run), 8)
            self.assertEqual(calls, names[:3] + ['gui.two'])
            self.assertEqual(batch.run_batch(args, run), 1)
            args.resume, args.retry_failed = folder, None
            self.assertEqual(batch.run_batch(args, run), 1)
            self.assertEqual(calls, names[:3] + ['gui.two', 'gui.two', 'gui.three', 'gui.four'])
            self.assertEqual((root / 'background.xml').read_bytes(), first)
            history = coverage['background'](folder, commands)
            summary = coverage['summarize'](history, batch=True)
            self.assertEqual(summary['first'], {'passed': 1, 'failed': 1, 'pending': 3})
            self.assertEqual(summary['outstanding'], {'gui.held': 'pending'})
            self.assertEqual(summary['final'], {'passed': 4, 'pending': 1})
            self.assertEqual(summary['retried'], ['gui.two', 'gui.three'])
            self.assertEqual(summary['resumed'], ['gui.three', 'gui.four'])

    def test_reader_temporarily_blocks_snapshot(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(batch.time, 'sleep') as sleep:
            root = Path(temp)
            target = root / 'state.json'
            state = {'attempts': {'gui.one': []}}
            batch.save(root, state)
            initial = target.read_bytes()
            state['attempts']['gui.one'].append({'status': 'interrupted'})
            replace = Path.replace

            def locked(path, destination):
                self.assertEqual(target.read_bytes(), initial)
                if not sleep.called:
                    raise PermissionError('temporarily open')
                return replace(path, destination)

            with patch.object(Path, 'replace', locked):
                batch.save(root, state)
            sleep.assert_called_once()
            self.assertEqual(json.loads(target.read_bytes()), state)
            state['attempts']['gui.one'][0]['status'] = 'passed'
            with patch.object(Path, 'replace', side_effect=PermissionError('still open')):
                with self.assertRaises(PermissionError):
                    batch.save(root, state)
            self.assertEqual(json.loads(target.read_bytes())['groups']['interrupted'], ['gui.one'])

    def test_reject_incomplete_results(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'case.xml'
            for xml in ('', '<testsuite/>', '<testsuite><testcase name="wrong"/></testsuite>'):
                path.write_text(xml, encoding='utf-8')
                with self.assertRaises(ValueError):
                    batch.result(path, 'gui.test', 0)


class CoverageTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.registered = []
        for name, labels in [('fast', ['headless']), ('p', ['gui', 'background']),
                             ('q', ['gui', 'background']), ('r', ['gui', 'background']), ('desktop', ['gui'])]:
            self.registered.append(dict(name=name, command=[name], properties=[dict(name='LABELS', value=labels)]))
        self.write('registered.json', {'tests': self.registered})
        self.xml('headless.xml', [('fast', 'run')])
        self.xml('foreground.xml', [('desktop', 'fail')])
        self.xml('background.xml', [('p', 'fail')])
        self.xml('background/run-01/001.xml', [('p', 'fail')])
        self.xml('background/run-02/001.xml', [('q', 'run')])
        self.xml('background/run-02/002.xml', [('r', 'run')])
        self.xml('background/retry-03/001.xml', [('p', 'run')])
        self.state = dict(identity=dict(commands={'p': ['p'], 'q': ['q'], 'r': ['r']}), attempts={
            'p': [dict(status='failed', retry=False, report='run-01/001', exit=8),
                  dict(status='passed', retry=True, report='retry-03/001', exit=0)],
            'q': [dict(status='interrupted', retry=False, report='run-01/002'),
                  dict(status='passed', retry=False, report='run-02/001', exit=0)],
            'r': [dict(status='passed', retry=False, report='run-02/002', exit=0)]},
            groups=dict(passed=['p', 'q', 'r'], failed=[], pending=[], interrupted=[]))
        self.write('background/state.json', self.state)

    def write(self, name, value):
        (self.root / name).write_text(json.dumps(value), encoding='utf-8')

    def xml(self, name, items):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        rows = ''.join(f'<testcase name="{k}" status="{s}"/>' for k, s in items)
        path.write_text(f'<testsuite tests="{len(items)}">{rows}</testsuite>', encoding='utf-8')
        return path

    def test_first_attempts_survive_retries(self):
        reconcile = coverage['reconcile']
        original = reconcile(self.root)
        self.assertFalse(original['complete'])
        self.assertEqual(original['groups']['foreground']['outstanding'], {'desktop': 'failed'})
        retry = self.xml('retry.xml', [('desktop', 'run')])
        report = reconcile(self.root, foreground=[retry])
        self.assertTrue(report['complete'])
        self.assertEqual(report['registered'], 5)
        background = report['groups']['background']
        self.assertEqual(background['first'], {'failed': 1, 'interrupted': 1, 'pending': 1})
        self.assertEqual(background['resumed'], ['q', 'r'])
        self.assertEqual(background['retried'], ['p'])
        self.assertEqual(report['groups']['foreground']['firstIssues'], {'desktop': 'failed'})
        with self.assertRaises(ValueError):
            reconcile(self.root, foreground=[retry, retry])
        with self.assertRaises(ValueError):
            reconcile(self.root, headless=[self.xml('again.xml', [('fast', 'run')])])

    def test_pending_and_skipped_are_outstanding(self):
        self.state['attempts']['r'].clear()
        self.state['groups']['passed'].remove('r')
        self.state['groups']['pending'].append('r')
        self.write('background/state.json', self.state)
        self.xml('foreground.xml', [('desktop', 'notrun')])
        result = coverage['reconcile'](self.root)
        self.assertFalse(result['complete'])
        self.assertEqual(result['groups']['background']['outstanding'], {'r': 'pending'})
        self.assertEqual(result['groups']['foreground']['outstanding'], {'desktop': 'skipped'})

    def test_interruption_during_resume_counts_each_name_once(self):
        # The first run ends between cases. A later invocation is stopped mid-case.
        self.state['attempts']['q'].pop(0)
        self.state['attempts']['r'] = [
            dict(status='interrupted', retry=False, report='run-02/002'),
            dict(status='passed', retry=False, report='run-03/001', exit=0)]
        self.write('background/state.json', self.state)
        self.xml('background/run-03/001.xml', [('r', 'run')])
        self.xml('background/run-02/ctest.xml', [('q', 'run')])
        group = coverage['reconcile'](self.root)['groups']['background']
        self.assertEqual(group['first'], {'failed': 1, 'pending': 2})
        self.assertEqual(group['resumed'], ['q', 'r'])
        self.assertEqual(group['interrupted'], ['r'])
        self.assertEqual(group['retried'], ['p'])
        self.assertEqual(group['final'], {'passed': 3})
        self.xml('background/run-02/ctest.xml', [('q', 'run'), ('r', 'run')])
        with self.assertRaisesRegex(ValueError, 'aggregate'):
            coverage['reconcile'](self.root)

    def test_build_changed_between_attempts(self):
        program = self.root / 'zopana_test.exe'
        program.write_bytes(b'first')
        initial = {program.name: hashlib.sha256(b'first').hexdigest()}
        self.state['identity']['programs'] = initial
        self.write('background/state.json', self.state)
        self.xml('foreground.xml', [('desktop', 'run')])
        self.assertTrue(coverage['reconcile'](self.root, build=self.root)['complete'])
        program.write_bytes(b'second')
        result = coverage['reconcile'](self.root, build=self.root)
        self.assertFalse(result['complete'])
        self.assertEqual(result['programChanges'], {program.name: 'changed'})
        program.unlink()
        self.assertEqual(coverage['program_changes'](initial, self.root), {program.name: 'missing'})
        (self.root / 'foreground.xml').unlink()
        self.assertEqual(coverage['reconcile'](self.root)['groups']['foreground']['first'], {'pending': 1})

    def test_reject_empty_success(self):
        path = self.root / 'foreground.xml'
        for message in ('<testsuite tests="1"/>',
                        '<testsuite tests="1" failures="1"><testcase name="desktop" status="run"/></testsuite>',
                        '<testsuite tests="1" skipped="1"><testcase name="desktop" status="run"/></testsuite>',
                        '<testsuite tests="1" disabled="1"><testcase name="desktop" status="run"/></testsuite>',
                        '<testsuite tests="1"><testcase name="desktop" status="run">'
                        '<system-out>PASS 100 write (0 checks)</system-out></testcase></testsuite>'):
            path.write_text(message, encoding='utf-8')
            with self.assertRaises(ValueError):
                coverage['reconcile'](self.root)

    def test_reject_wrong_registration_and_evidence(self):
        classify = coverage['classify']
        with self.assertRaises(ValueError):
            classify(self.registered + self.registered[:1])
        for labels in ([], ['headless', 'gui'], ['headless', 'background']):
            extra = dict(name='other', command=['other'], properties=[dict(name='LABELS', value=labels)])
            with self.subTest(labels=labels), self.assertRaises(ValueError):
                classify(self.registered + [extra])
        for path, wrong in [('headless.xml', [('desktop', 'run')]), ('foreground.xml', []),
                            ('background.xml', [('p', 'run')]), ('background/run-02/001.xml', [('q', 'fail')]),
                            ('background/retry-03/001.xml', [('p', 'run')] * 2)]:
            old = (self.root / path).read_bytes()
            self.xml(path, wrong)
            with self.subTest(path=path), self.assertRaises(ValueError):
                coverage['reconcile'](self.root)
            (self.root / path).write_bytes(old)
        self.state['identity']['commands']['p'] = ['other']
        self.write('background/state.json', self.state)
        with self.assertRaises(ValueError):
            coverage['reconcile'](self.root)


if __name__ == '__main__':
    unittest.main()

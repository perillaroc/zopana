"""Exercise cancellation, retry isolation and build identity without a desktop."""
import argparse
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'gui'))
import background_batch as batch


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
                                      resume=None, retry_failed=None)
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
            self.assertEqual(batch.run_batch(args, run), 0)
            self.assertEqual(batch.run_batch(args, run), 0)
            args.resume, args.retry_failed = None, folder
            self.assertEqual(batch.run_batch(args, run), 0)
            self.assertEqual(calls, names[:3] + names[2:] + names[1:2])
            self.assertEqual(load()['groups']['passed'], names)
            self.assertEqual([a['status'] for a in load()['attempts']['gui.two']], ['failed', 'passed'])
            self.assertEqual([a['status'] for a in load()['attempts']['gui.three']], ['interrupted', 'passed'])

    def test_reject_incomplete_results(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'case.xml'
            for xml in ('', '<testsuite/>', '<testsuite><testcase name="wrong"/></testsuite>'):
                path.write_text(xml, encoding='utf-8')
                with self.assertRaises(ValueError):
                    batch.result(path, 'gui.test', 0)


if __name__ == '__main__':
    unittest.main()

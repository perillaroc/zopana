"""Fail closed on missing data, old callbacks, invalid frames and decoder fallback."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

tests = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(tests / 'gui/benchmarks'), str(tests / 'fixtures')]
from decoding import markers
from trace_evidence import decoder, increment, paired, read_trace, validate_loads
from benchmark_inputs import Inputs
from trace_runner import run


class PlaybackReports(unittest.TestCase):
    def test_markers(self):
        cells = bytes(235 if (0b10101 << 15 | 2 << 12 | frame) & (1 << bit) else 16
                      for frame in range(3) for bit in reversed(range(20)))
        markers(cells, 2, 3)
        for data, clip in ((cells, 1), (cells[20:] + cells[:20], 2), (cells[:-1], 2),
                           (cells[:11] + b'\x80' + cells[12:], 2)):
            with self.assertRaises(ValueError):
                markers(data, clip, 3)

    def test_loads(self):
        def load(i, name):
            return dict(kind='load', requests=i, submissions=1, requestId=i, generation=2 * i - 1,
                        submittedGeneration=2 * i - 1, entry=i, epoch=1, item=i, expectedItem=i, transform=i,
                        path=name, actualPath=name, swapped=[2 * i - 1, 1, i, i, i],
                        startUs=i * 10, submitUs=i * 10 + 1, loadedUs=i * 10 + 2,
                        renderUs=i * 10 + 3, swapUs=i * 10 + 4, us=i * 10 + 5)

        a, b = load(1, 'a'), load(2, 'b')
        plan = [('a', 1), ('b', 2)]
        self.assertEqual(validate_loads([a, b], plan), [a, b])
        for change in [dict(actualPath='a'), dict(expectedItem=1), dict(swapped=a['swapped']), dict(entry=1), dict(requestId=1),
                       dict(submittedGeneration=2), dict(transform=1), dict(submissions=2), dict(swapUs=21)]:
            with self.subTest(change=change), self.assertRaises(ValueError):
                validate_loads([a, dict(b, **change)], plan)
        for rows in ([a], [a, b, b], [b, a]):
            with self.assertRaises(ValueError):
                validate_loads(rows, plan)

    def test_trace_completion(self):
        rows = [dict(kind='begin', scenario='switch', seq=0, us=0),
                dict(kind='load', seq=1, us=24), dict(kind='done', seq=2, us=25, checks=8)]
        with tempfile.TemporaryDirectory() as folder:
            def read(events):
                Path(folder, 'events.jsonl').write_text('\n'.join(map(json.dumps, events)), encoding='utf-8')
                return read_trace(Path(folder), 'switch')

            self.assertEqual(read(rows), rows)
            for events in [rows[:-1], rows[1:], [rows[0], rows[2]], rows + rows, rows[:1] + rows[1:2] + rows[1:],
                           rows[:2] + [dict(rows[2], checks=0)], rows[:2] + [dict(rows[2], us=15)]]:
                with self.assertRaises(ValueError):
                    read(events)

    def test_missing_program_keeps_the_plan(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder, 'attempt')
            with self.assertRaises(FileNotFoundError):
                run(Path(folder), out, dict(scenario='identity'), 'revision', Inputs())
            self.assertIsNone(json.loads((out / 'status.json').read_text(encoding='utf-8'))['exit'])
            self.assertTrue((out / 'plan.json').exists())

    def test_decoder_and_counters(self):
        hw = 'd3d11va-copy'
        for path in ('no', hw):
            self.assertEqual(decoder(path, [path] * 2), path)
        for samples in (['no'], [hw, 'no'], ['no', hw]):
            self.assertEqual(decoder(hw, samples), 'fallback')
        for request, samples in [(hw, []), (hw, [hw, '']), ('no', [hw]), (hw, ['other'])]:
            with self.assertRaises(ValueError):
                decoder(request, samples)
        a = dict(generation=1, epoch=1, drops=2)
        self.assertEqual(increment(a, dict(a, drops=5), 'drops'), 3)
        for change in [dict(epoch=2), dict(generation=2), dict(drops=1)]:
            with self.assertRaises(ValueError):
                increment(a, dict(a, **change), 'drops')

    def test_two_sided_recheck(self):
        controls = [[1, 2, 1], [-3, 2, 1]]
        for values, direction in [([2, 3, 4], 0), ([-4, 4, -4], -1), ([4, 4, 3], 1)]:
            self.assertEqual(paired(controls, values)['direction'], direction)
        for values in ([3, 2], [float('nan'), 2, 3]):
            with self.assertRaises(ValueError):
                paired(controls, values)


if __name__ == '__main__':
    unittest.main()

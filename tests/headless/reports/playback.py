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

    def test_switch_trajectory(self):
        from switch_memory import validate
        start = dict(mode='idle', kind='begin', rounds=4, intro='none', release='short',
                     media=['a', 'b'], dwellMs=350, readback=False, automatic=False)
        load = dict(kind='load', requests=1, submissions=1, requestId=1, generation=1, submittedGeneration=1,
                    entry=1, epoch=1, item=1, expectedItem=1, transform=1, path='a', actualPath='a', swapped=[1, 1, 1, 1, 1],
                    startUs=1, submitUs=2, loadedUs=3, renderUs=4, swapUs=5, us=6, decoder='no')
        env = dict(kind='environment', hwdec='no', viewportWidthPx=960, viewportHeightPx=540)
        rounds = [dict(kind='round', generation=1, entry=1, threadSetting=0, seeks=0, skips=0, activeUs=10,
                       elapsedUs=350000, round=i, us=(i + 1) * 400000) for i in range(5)]
        point = dict(kind='checkpoint', generation=1, entry=1, liveFramebuffers=1, readback=False, decoder='no',
                     viewport=[960, 540], texture=[960, 540], privateBytes=10000, round=0, us=400001, position=0, pending=0,
                     navigation=dict(players=1, readbacks=0, pending=0, cached=0))
        last = dict(point, round=4, us=2000001)
        rest = dict(kind='settle', seconds=-1, us=2100000, step='pause', privateBytes=8000, window=True, player=True)
        rows = [start, load, env, rounds[0], point, *rounds[1:], last, rest, dict(rest, seconds=3, us=5100000)]
        self.assertEqual(validate(rows)['confirmed'], 1)
        for index, change in [(0, dict(rounds=96)), (5, dict(round=2)), (6, dict(elapsedUs=300000)),
                              (7, dict(skips=1)), (8, dict(generation=2)), (9, dict(texture=[0, 0])),
                              (9, dict(round=0)), (9, dict(liveFramebuffers=2)), (9, dict(position=1)),
                              (4, dict(us=800001)), (4, dict(pending=1)), (0, dict(playMs=500)), (-1, dict(seconds=2))]:
            bad = rows.copy()
            bad[index] = dict(rows[index], **change)
            with self.subTest(change=change), self.assertRaises(ValueError):
                validate(bad)

    def test_layer_trajectory(self):
        from switch_memory import validate_layer
        plan = dict(kind='begin', rounds=4, layer='offscreen', media=['a', 'b'], dwellMs=350, automatic=True, seek=True)
        trials = [dict(kind='layer', round=i, path=name, entry=i + 1, output='libmpv', decoder='no', audio='wasapi',
                       frames=i + 1, position=4, loadUs=100, elapsedUs=350000, threadSetting=0, us=i * 400000)
                  for i, name in enumerate(['a', 'a', 'b', 'a', 'b'])]
        points = [dict(kind='checkpoint', round=i, us=i * 400000 + 1, privateBytes=1000) for i in [0, 4]]
        def check(loads):
            return validate_layer([plan, loads[0], points[0], *loads[1:], points[1],
                                   dict(kind='settle', privateBytes=500, us=1700000)])

        self.assertEqual(check(trials)['confirmed'], 5)
        for invalid in [dict(path='a'), dict(entry=1), dict(decoder='d3d11va-copy'), dict(output='null'),
                        dict(frames=2), dict(threadSetting=8), dict(position=0), dict(elapsedUs=300000)]:
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                check([*trials[:2], dict(trials[2], **invalid), *trials[3:]])

    def test_window_control(self):
        from switch_memory import validate_window
        plan = dict(kind='begin', rounds=4, window='gl', workers=10, media=[], dwellMs=5)
        actions = [dict(kind='workers', round=i, joined=i * 10, swaps=i + 1,
                        elapsedUs=5000, us=i * 5000) for i in range(5)]
        points = [dict(kind='checkpoint', round=i, us=i * 5000 + 1, privateBytes=100) for i in (0, 4)]
        rows = [plan, actions[0], points[0], *actions[1:], points[1], dict(kind='settle', us=23000, privateBytes=100)]
        self.assertEqual(validate_window(rows)['joined'], 40)
        for changes in (dict(swaps=1), dict(joined=9), dict(round=0)):
            with self.assertRaises(ValueError):
                validate_window([*rows[:3], dict(rows[3], **changes), *rows[4:]])

    def test_native_memory(self):
        from wgl_memory import COLUMNS, read_trial

        with tempfile.TemporaryDirectory() as base:
            path = Path(base) / 'present.csv'
            lines = ['GL\tdevice\tversion', ','.join(COLUMNS)]
            for i in [*range(0, 33, 4), -1, -2]:
                n = i if i >= 0 else 32
                ms = n * 50 + (0 if i >= 0 else -i * 3000)
                lines.append(f'{i},{n * 10},{n + 1},{ms},{5000 + n},2000,1000,512,1,1,1')
            path.write_text('\n'.join(lines), encoding='utf-8')
            result = read_trial(path, 'present', 10, 32)
            self.assertEqual(result['afterWarmup']['privateBytes'], 20)
            for mode, count in [('present', 0), ('draw', 10), ('plain', 10)]:
                with self.assertRaises(ValueError):
                    read_trial(path, mode, count, 32)
            for bad in [lines[:-1], lines + lines[-1:], lines[1:], [*lines[:-1], lines[-1]+',1'],
                        [*lines[:-1], lines[-1].rsplit(',', 1)[0]], [*lines[:-1], lines[-1].replace('7600', '7599')]]:
                path.write_text('\n'.join(bad), encoding='utf-8')
                with self.assertRaises(ValueError):
                    read_trial(path, 'present', 10, 32)

    def test_single_swaps(self):
        from wgl_memory import COLUMNS, read_trial

        modes = {'never': (0, 0), 'draw': (1, 1), 'halfway': (0, 1), 'twice': (1, 2)}
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / 'swaps.csv'
            for mode, (early, late) in modes.items():
                lines = ['GL\tdevice\tversion', ','.join(COLUMNS)]
                for i in [*range(0, 33, 4), -1, -2]:
                    n = i if i >= 0 else 32
                    elapsed = n * 50 + max(-i, 0) * 3000
                    count = early if n < 16 else late
                    lines.append(f'{i},{n*10},{count},{elapsed},{5000 + n*n},2000,1000,512,1,1,1')
                path.write_text('\n'.join(lines), encoding='utf-8')
                result = read_trial(path, mode, 10, 32)
                self.assertEqual(result['firstHalf']['privateBytes'], 256)
                self.assertEqual(result['firstHalf']['swaps'], late - early)
                self.assertEqual(result['secondHalf']['privateBytes'], 768)
                self.assertEqual(result['secondHalf']['swaps'], 0)
                for other in modes.keys() - {mode}:
                    with self.assertRaises(ValueError):
                        read_trial(path, other, 10, 32)
                if early != late:
                    # A swap one checkpoint late has the correct total count.
                    lines[6] = lines[6].replace(f'16,160,{late},', f'16,160,{early},')
                    path.write_text('\n'.join(lines), encoding='utf-8')
                    with self.assertRaises(ValueError):
                        read_trial(path, mode, 10, 32)

    def test_playlist_cycles(self):
        from switch_memory import ordered_media, switch_targets

        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            files = [folder / f'{i:03d}.mp4' for i in range(4)]
            for i in (2, 1, 3, 0):
                files[i].write_bytes(bytes([i % 2]))
            plan = dict(media=ordered_media(folder), mode='single', rounds=8, cycle=4)
            self.assertEqual(plan['media'], [p.resolve().as_posix() for p in files])
            for cycle in (2, 4):
                entries = [files[0]] + files[:cycle] * (8 // cycle)
                self.assertEqual(switch_targets(dict(plan, cycle=cycle)), [(p.name, 1) for p in entries])
            self.assertEqual(switch_targets(dict(plan, mode='idle')), [(files[0].name, 1)])
            for bad in (dict(mode='burst'), dict(rounds=6), dict(cycle=0), dict(cycle=3), dict(cycle=6),
                        dict(cycle=2.0), dict(media=plan['media'][:2] * 2)):
                with self.assertRaises(ValueError):
                    switch_targets({**plan, **bad})
            files[2].write_bytes(b'wrong clip')
            with self.assertRaises(ValueError):
                ordered_media(folder)
            files[2].unlink()
            with self.assertRaises(ValueError):
                ordered_media(folder)
        with self.assertRaises(ValueError):
            switch_targets(dict(mode='single', rounds=8, media=plan['media']))

    def test_gpu_memory(self):
        from gpu_memory import gpu_usage

        key = '0x00000000_0x0000cc01'
        device = dict(name='adapter', luid=key, node=0, localBytes=12,
                      localBudget=2000, nonLocalBytes=0, nonLocalBudget=8000)

        def sample(pid, *adapters):
            return dict(gpuMemory=dict(pid=pid, adapters=list(adapters)))

        valid = sample(13, device)
        result = gpu_usage([valid, sample(13, dict(device, localBytes=40))], True)
        self.assertEqual(result['devices'][key]['values'][1]['localBytes'], 40)
        self.assertIsNone(gpu_usage([{}], False))
        with self.assertRaises(ValueError):
            gpu_usage([valid], False)
        for bad in ({}, sample(14, device), sample(13), sample(13, device, device),
                    sample(13, dict(device, name='another')), sample(13, dict(device, node=1)),
                    sample(13, dict(device, luid='0x00000000_0x0000cc02')),
                    sample(13, dict(device, nonLocalBytes=-1)), sample(13, dict(device, localBytes=True)),
                    sample(13, {k: v for k, v in device.items() if k != 'nonLocalBudget'})):
            with self.assertRaises(ValueError):
                gpu_usage([valid, bad], True)

    def test_stall_buffer(self):
        from stall_events import EVENT, HEADER, progress, read_events
        rows = [(0, -1, 0, -1, b'start'), (32, 30, 1, 2, b'move'), (38, -1, 1, -1, b'done')]
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, 'progress.bin')

            def collect(values, lost=0, size=3):
                path.write_bytes(HEADER.pack(size, lost) + b''.join(EVENT.pack(*row) for row in values))
                return read_events(path)

            self.assertEqual(collect(rows)[1]['us'], 32)
            with path.open('rb') as file:
                self.assertEqual(progress(file), (3, 0, 38, 1, 'done'))
            for args in [(rows, 1), (rows[:2],), (rows[::-1],), (rows, 0, 65537),
                         ([rows[0], (32, 30, 2, 2, b'move'), rows[2]],)]:
                with self.assertRaises(ValueError):
                    collect(*args)

    def test_stall_progress(self):
        from stall_events import action_sequence, validate_progress
        rows = [dict(us=0, serial=0, name='start'), dict(us=32, serial=1, name='move')]
        sample = [.4, 2, 0, 32, 1, 'move']
        validate_progress(rows, [sample, [.6, *sample[1:]]])
        for observed in ([], [sample, sample], [[.3, 2, 1, 32, 1, 'move']], [[.3, 2, 0, 35, 1, 'move']],
                         [sample, [.6, 1, 0, 0, 0, 'start']]):
            with self.assertRaises(ValueError):
                validate_progress(rows, observed)
        plan = dict(probe='inspection')
        self.assertIn('save', action_sequence(plan, 'first'))
        self.assertNotIn('save', action_sequence(plan, 'noExport'))

    def test_stall_accounting(self):
        from stall_events import anomalies, response_gap, segments
        stream = [dict(us=t, name=tag) for t, tag in [(10, 'move'), (20, 'returned'), (22, 'paint'),
                                                      (23, 'reuse'), (25, 'copyBegin'), (40, 'copyEnd'),
                                                      (41, 'compose'), (50, 'swap')]]
        self.assertEqual(segments(stream, 51), dict(handler=10, wait=3, paint=4, copy=15, compose=9))
        hits = [dict(fromUs=a, toUs=b) for a, b in [(50, 65), (10, 42), (30, 48)]]
        grouped = anomalies(hits)
        self.assertEqual([len(item['observations']) for item in grouped], [2, 1])
        left = dict(serial=65, dispatchUs=100000, targetUs=101234, responseUs=1234)
        right = dict(serial=66, dispatchUs=116164, targetUs=159890, responseUs=43726)
        self.assertEqual(response_gap(left, right), (16164, 58656))
        with self.assertRaises(ValueError):
            response_gap(left, dict(right, dispatchUs=143756))

    def test_navigation_timeline(self):
        from stall_events import action_sequence, incident_context, review_events
        plan = dict(probe='navigation', scenario='grid-paused', mode='image')
        rows = []
        serial = 0

        def mark(name, us, value=-1, planned=-1):
            rows.append(dict(name=name, us=us, plan=planned, serial=serial, value=value))

        mark('start', 0)
        clock = 2_100_000
        for visit in ('first', 'repeat'):
            mark(visit, clock)
            start = clock
            for index, name in enumerate(action_sequence(plan, visit)):
                serial += 1
                delay = 85000 if index == 12 and visit == 'first' else 0
                mark(name, clock, index, start + index * 16000)
                clock += delay
                mark('returned', clock + 100)
                if name == 'open':
                    mark('map', clock + 200)
                    mark('image', clock + 400)
                else:
                    mark('target', clock + 400, index)
                mark('tick', clock + 1000)
                clock += 16000
            mark('visitEnd', clock)
            clock += 350000
        mark('done', clock + 2_100_000)
        report = review_events(rows, plan)
        self.assertEqual(report['repeat']['stalls'], [])
        self.assertEqual(report['first']['matched'], 80)
        self.assertEqual(len(report['first']['stalls']), 1)
        cause = incident_context(rows, plan, 'first', 1)
        self.assertTrue(min(cause['beforeUs'], cause['afterUs']) >= 2_000_000)
        self.assertEqual({h['kind'] for h in cause['episode']['observations']},
                         {'response', 'heartbeat', 'targetGap', 'dispatchGap'})
        target = next(i for i, item in enumerate(rows) if item['name'] == 'target')
        for bad in ([r for r in rows if r['name'] != 'visitEnd'], rows[1:], rows[:-1],
                    [*rows[:target], dict(rows[target], value=-2), *rows[target+1:]]):
            with self.assertRaises(ValueError):
                review_events(bad, plan)

    def test_video_swaps(self):
        from stall_events import video_intervals

        def check(revisions):
            return video_intervals([dict(name='swap', serial=i, us=t, value=n)
                                    for i, (t, n) in enumerate(revisions)])

        stream = [(0, 10), (1000, 10), (2000, 11), (30000, 11), (68666, 12),
                  (120000, 12), (135333, 14)]
        result = check(stream)
        self.assertEqual((result['repeated'], result['skipped'], result['updates']), (3, 1, 3))
        self.assertEqual(result['gaps']['values'], [66666, 66667])
        self.assertEqual([h['revisions'] for h in result['hits']], [[12, 14]])
        for data in (stream[:3], stream + [(150000, 1)], [(0, -1)] + stream):
            with self.assertRaises(ValueError):
                check(data)

    def test_incident_gap(self):
        from stall_events import event_gap

        events = [dict(name=name, us=stamp, serial=11) for name, stamp in (
            ('tick', 100), ('column', 2600), ('compose', 2356900), ('swap', 2359900), ('tick', 2360010))]
        outside = [[1.5, 2, 0, 2600, 11, 'column'], [1.7, 2, 0, 2600, 11, 'column'],
                   [1.9, 4, 0, 2359900, 11, 'swap']]
        report = event_gap(events, 100, 2360010, outside)
        self.assertEqual(report['durationUs'], 2354300)
        self.assertEqual((report['before']['name'], report['after']['name']), ('column', 'compose'))
        self.assertEqual(report['samples'], [1.5, 1.7])
        self.assertEqual(event_gap(events, 2356900, 2359900)['durationUs'], 3000)
        for begin, end in ((99, 200), (200, 200), (201, 200), (2300, 2360011)):
            with self.assertRaises(ValueError):
                event_gap(events, begin, end)
        with self.assertRaises(ValueError):
            event_gap(events, 100, 2356900, [[1.5, 2, 0, 2600, 11, 'compose']])

    def test_stall_pairs(self):
        from stall_review import assess
        samples = {i: {'drag': 2 * (i % 2) if i < 6 else 5 * (i % 2)} for i in range(18)}
        pairs = [(i, i + 1) for i in range(0, 18, 2)]
        self.assertEqual(assess(pairs, samples)['drag']['repeated'], 1)
        self.assertEqual(assess(pairs[:6] + [(b, a) for a, b in pairs[6:]], samples)['drag']['repeated'], 0)
        for bad in (pairs[:-1], pairs[:8] + pairs[:1]):
            with self.assertRaises(ValueError):
                assess(bad, samples)

    def test_stall_preconditioning(self):
        from stalls import preload_events

        loads, events = [], [dict(us=0, name='start'), dict(us=2100000, name='tick')]
        for i in (1, 2):
            start = 2100000 + i * 100000
            loads.append(dict(generation=i, startUs=start, renderUs=start + 30000, swapUs=start + 40000))
            for j, event in enumerate(('tick', 'submit', 'loaded', 'renderEnd', 'swap', 'tick')):
                events.append(dict(name=event, value=i, us=start + j * 10000))
        events.append(dict(us=5000000, name='tick'))
        result = preload_events(loads, events)
        self.assertEqual([row['generation'] for row in result], [1, 2])
        self.assertEqual(result[0]['totalUs'], 40000)
        self.assertEqual(result[0]['heartbeat'][0], 50000)
        from load_timing import largest_gap
        self.assertEqual(largest_gap([0, 100, 110, 300], 100, 110), [10, 100, 110])
        for bad in (events[1:], events[:-1], events[:3] + events[4:], events[:5] + events[6:],
                    events[:6] + events[7:], events[:10] + events[11:]):
            with self.assertRaises(ValueError):
                preload_events(loads, bad)

    def test_checkpoint_clock(self):
        from stalls import sample_durations

        names = ['sampleBegin', 'mpvCounts', 'handleCount', 'gdiCount', 'userCount', 'memoryCount', 'sampleEnd']
        events = [dict(name=name, value=number, us=i * 1000 + step * 10)
                  for i, number in enumerate([0, 4, -1]) for step, name in enumerate(names)]
        stamps = [55, 1055, 2055]
        self.assertEqual(sample_durations([], [], 4), [])
        costs = sample_durations(events, stamps, 4)
        self.assertEqual([r['round'] for r in costs], [0, 4, -1])
        self.assertEqual(costs[1]['stagesUs']['userCount'], 10)
        for rows, times in ((events[:-1], stamps), ([], stamps), (events, []), (events, [65, 1055, 2055]),
                            (events[:3] + [dict(events[3], value=4)] + events[4:], stamps),
                            (events[:3] + [dict(events[3], us=0)] + events[4:], stamps)):
            with self.assertRaises(ValueError):
                sample_durations(rows, times, 4)

    def test_load_observer(self):
        from load_timing import load_timing
        entries = [dict(generation=n + 1, entry=n + 7, startUs=100 * n, submitUs=100 * n + 10,
                        loadedUs=100 * n + 60, renderUs=100 * n + 65, swapUs=100 * n + 70)
                   for n in range(5)]
        trace = [dict(kind='begin', mode='single', timing='events', rounds=4, release='short')]
        events = []
        for i, entry in enumerate(entries):
            if i:
                events.append(dict(event='end-file', entry=i + 6, ended=i + 6, error=0, observedUs=i * 100 + 20))
            events.append(dict(event='start-file', entry=i + 7, observedUs=i * 100 + 22))
            events.append(dict(event='file-loaded', entry=i + 7, observedUs=i * 100 + 61))
        for i, row in enumerate(events):
            row['process'] = dict(cpuUs=10 * i, reads=i, writes=0, readBytes=i * 3, writeBytes=0)
        offset = 3_000_000
        for entry in entries:
            for k in ('startUs', 'submitUs', 'loadedUs', 'renderUs', 'swapUs'):
                entry[k] += offset
        for item in events:
            item['observedUs'] += offset
        start = dict(event='poll', entry=-1, observedUs=0)
        end = dict(event='poll', entry=11, observedUs=6_000_000)
        trace.append(dict(kind='timeline', round=0, pid=33, us=offset + 80, events=[start, *events[:2]],
                          beats=[1, offset + 22, offset + 50, offset + 75]))
        trace.append(dict(kind='timeline', round=4, pid=33, us=offset + 500, events=events[2:],
                          beats=[offset + k for k in (90, 165, 180, 475)]))
        trace.append(dict(kind='timeline', round=-1, pid=33, us=6_000_001, events=[end], beats=[6_000_000]))
        report = load_timing(trace, entries)
        self.assertEqual(report['samples'][1]['readyToGuiUs'], -1)
        self.assertEqual(report['samples'][1]['guiGap'], [75, offset + 90, offset + 165])
        self.assertEqual(report['samples'][1]['startToReadyUs'], 39)
        self.assertEqual(report['samples'][1]['activity']['cpuUs'], 20)
        self.assertEqual(report['samples'][1]['activity']['readBytes'], 6)
        for change in [dict(pid=34), dict(events=events[3:]), dict(events=events[2:-1]),
                       dict(events=events[2:-1] + [dict(events[-1], process=events[0]['process'])]),
                       dict(events=events[2:-1] + [dict(events[-1], process={})]),
                       dict(beats=[81, 82, 81]), dict(events=events[2:] + events[-1:])]:
            with self.assertRaises(ValueError):
                load_timing([*trace[:-2], dict(trace[-2], **change), trace[-1]], entries)
        with self.assertRaises(ValueError):
            load_timing(trace[:-1], entries)
        with self.assertRaises(ValueError):
            load_timing([*trace[:-1], dict(trace[-1], beats=[offset + 999])], entries)

    def test_two_sided_recheck(self):
        controls = [[1, 2, 1], [-3, 2, 1]]
        for values, direction in [([2, 3, 4], 0), ([-4, 4, -4], -1), ([4, 4, 3], 1)]:
            self.assertEqual(paired(controls, values)['direction'], direction)
        for values in ([3, 2], [float('nan'), 2, 3]):
            with self.assertRaises(ValueError):
                paired(controls, values)


if __name__ == '__main__':
    unittest.main()

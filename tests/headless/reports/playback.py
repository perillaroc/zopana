"""Fail closed on missing data, old callbacks, invalid frames and decoder fallback."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

tests = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(tests / 'gui/benchmarks'), str(tests / 'fixtures'), str(tests / 'gui')]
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

    def test_framehash_pair(self):
        from decoded_planes import parameters, table, verify_graph

        source = dict(width=8, height=6, index=0, pix_fmt='yuv420p',
                      avg_frame_rate='30/1', r_frame_rate='30/1', nb_frames='2')
        info = parameters(source)
        self.assertEqual((info['bytesPerFrame'], info['format']), (72, 'nv12'))
        self.assertEqual(parameters(dict(source, avg_frame_rate='1/1', r_frame_rate='1/1'))['timebase'], '1/1')
        other = parameters(dict(source, pix_fmt='yuv420p10le'))
        self.assertEqual((other['bytesPerFrame'], other['format']), (144, 'p010le'))
        for bad in (dict(index=1), dict(width=7), dict(pix_fmt='rgb24'), dict(r_frame_rate='60/1'),
                    dict(nb_frames='0')):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                parameters(dict(source, **bad))
        text = ('#hash: SHA256\n#tb 0: 1/30\n#media_type 0: video\n#codec_id 0: rawvideo\n'
                '#dimensions 0: 8x6\n0,0,0,1,72,' + 'a'*64 + '\n0,1,1,1,72,' + 'b'*64 + '\n')
        self.assertEqual(table(text, info), ['a'*64, 'b'*64])
        for invalid in (text.replace('1/30', '1/25'), text.replace('SHA256', 'MD5'), text.replace('8x6', '6x8'),
                        text.replace('1,1,1', '1,0,1'), text.replace('72,', '70,'), text[:-2],
                        text.split('0,1,1,1')[0], text + '#codec_id 0: rawvideo\n'):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                table(invalid, info)
        log = ('[graph -1 input from stream 0:0 @ 12] w:8 h:6 pixfmt:d3d11\n'
               'Video: rawvideo, 1 reference frame, nv12\n2 frames decoded; 0 decode errors;\n')
        verify_graph(log, info, 'd3d11va')
        verify_graph(log.replace('d3d11', 'yuv420p'), info, 'software')
        for invalid in (log.replace('d3d11', 'yuv420p'), log.replace('nv12', 'p010le'), log + log,
                        log.replace('0 decode', '1 decode'), log.replace('2 frames', '20 frames'),
                        log + 'Failed setup'):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                verify_graph(invalid, info, 'd3d11va')

    def test_decoded_plane_record(self):
        from decoded_planes import ARMS, command, digest, output, parameters, review, write

        stream = dict(width=8, height=6, index=0, pix_fmt='yuv420p', nb_frames='1',
                      avg_frame_rate='25/1', r_frame_rate='25/1')
        plan = dict(file='a.mp4', sha256='a'*64, order=list(ARMS),
                    ffmpeg='ffmpeg', ffprobe='ffprobe', ffmpegHash='1'*64, ffprobeHash='2'*64)
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            write(root / 'plan.json', plan)
            for i, arm in enumerate(['video', *ARMS]):
                path = output(root, arm)
                trace = path.with_suffix('.log')
                fmt = 'd3d11' if arm == 'd3d11va' else 'yuv420p'
                if arm == 'video':
                    write(path, dict(streams=[stream]))
                    trace.touch()
                else:
                    path.write_text('#hash: SHA256\n#tb 0: 1/25\n#media_type 0: video\n#codec_id 0: rawvideo\n'
                                    '#dimensions 0: 8x6\n0,0,0,1,72,' + ('d' if arm == 'd3d11va' else 'a')*64)
                    trace.write_text(f'[graph 0 input from stream 0:0 @ 12] w:8 h:6 pixfmt:{fmt}\n'
                                     'Video: rawvideo, nv12\n1 frames decoded; 0 decode errors;')
                write(path.with_suffix('.command.json'), dict(args=command(plan, arm, parameters(stream)),
                                                              plan=digest(root / 'plan.json'),
                                                              time=f'2026-01-01T10:00:0{2*i}+00:00'))
                write(path.with_suffix('.result.json'), dict(exit=0, stdout=digest(path), stderr=digest(trace),
                                                             time=f'2026-01-01T10:00:0{2*i+1}+00:00'))
            self.assertEqual(review(root)['first'], [0])
            previous = (root / 'plan.json').read_bytes()
            for change in (dict(order=['software'] * 2), dict(ffprobeHash=''), dict(sha256='a' * 63)):
                (root / 'plan.json').write_text(json.dumps(dict(plan, **change)), encoding='utf-8')
                with self.assertRaises(ValueError):
                    review(root)
            (root / 'plan.json').write_bytes(previous)
            ledger = path.with_suffix('.command.json')
            saved = ledger.read_bytes()
            for change in (dict(time='2026-01-01T10:00:01+00:00'), dict(plan='c'*64)):
                ledger.write_text(json.dumps(dict(json.loads(saved), **change)), encoding='utf-8')
                with self.assertRaises(ValueError):
                    review(root)
            ledger.write_bytes(saved)
            path.write_text('changed')
            with self.assertRaises(ValueError):
                review(root)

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

    def test_presentation_evidence(self):
        from presentation.review import summarize, validate

        plan = dict(fault='none', rounds=32, scenario='alternate', readback=True)
        gpu = dict(error='', fallback='', uploads=0, contexts=1, destroyed=1, allocations=1, registrations=1,
                   unregistered=1, locks=34, unlocks=34, copies=33, submissions=33, adapter='test')
        details = dict(plan, presenter='d3d11', interop=gpu, pid=100, periodMs=350, processors=16,
                       loads=33, baselineRevision=2)
        report = dict(passed=True, checks=[dict(passed=True)], details=details)
        rows = []

        def sample(i, elapsed, size):
            rows.append(dict(sample=i, elapsedUs=elapsed, threads=4, handles=9, private=size << 20,
                             working=12, peakCommit=64 << 20, cpuUs=elapsed // 10,
                             gpu=dict(pid=100, adapters=[dict(luid='test', localBytes=1, nonLocalBytes=0)])))

        for i in range(33):
            clip = i % 2 + 1
            marker = (21 << 15) | (clip << 12)
            rows.append(dict(round=i, valid=True, open=True, clip=clip, paused=True, position=0, hwdec='no',
                             vo='libmpv', threads=8, submitted=i+1, completed=i+1, generation=i+1, entry=i+1,
                             revision=i*2+1, request=i+1, transform=i+1, epoch=1, drops=0, width=5, height=5,
                             startUs=i*350000+1, submittedUs=10, activeUs=11, source=marker, target=marker, equal=True))
            if not i % 4:
                sample(i, i * 350000 + 20, i + 10)
        for j in (1, 2, 3):
            sample(-j, 32 * 350000 + 20 + j * 3000000, 42 - j)
        rows[0]['drops'] = 2
        rows[2]['drops'] = 1
        result = summarize(*validate(plan, report, rows))
        self.assertEqual((result['firstDrops'], result['drops']), (2, 1))
        timed = dict(plan, traceLoads=True)
        evidence = dict(report, details=dict(details, traceLoads=True))
        timing = dict(sentUs=2, replyUs=4, readyUs=7, ticksUs=[1, 3, 8])
        observed = [dict(r, loadPhases=timing) if 'round' in r else r for r in rows]
        stages = summarize(*validate(timed, evidence, observed))
        self.assertEqual(stages['firstLoad']['loadingUs'], 5)
        self.assertEqual(stages['slowestLoad']['presentationUs'], 3)
        self.assertEqual(stages['longestGap']['longestGapUs'], 5)
        self.assertEqual(stages['lateLoads'], [])
        loop = dict(timed, eventLoop=True)
        loop_report = dict(evidence, details=dict(evidence['details'], eventLoop=True))
        validate(loop, loop_report, observed)
        for mode, result_file in [(loop, evidence), (timed, loop_report), (dict(timed, eventLoop=1), loop_report),
                                  (dict(plan, eventLoop=True), dict(report, details=dict(details, eventLoop=True)))]:
            with self.subTest(mode=mode), self.assertRaises(ValueError):
                validate(mode, result_file, observed if mode.get('traceLoads') else rows)
        with self.assertRaises(ValueError):
            validate(plan, report, observed)
        for changes in [dict(traceEngine=True), dict(traceEngine=1)]:
            with self.assertRaises(ValueError):
                validate(dict(timed, **changes), evidence, observed)
        with self.assertRaises(ValueError):
            validate(timed, evidence, [dict(observed[0], engine=[]), *observed[1:]])
        for bad in [{}, dict(timing, ticksUs=[4, 3]), dict(timing, readyUs=11), dict(timing, replyUs=1),
                    dict(timing, replyUs=12), dict(timing, ticksUs=[1, 12])]:
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                validate(timed, evidence, [dict(observed[0], loadPhases=bad), *observed[1:]])
        self.assertEqual((result['pairs'], result['changeMiB'], result['perRoundMiB']['12-32']), (33, 20, 1))
        for changed in [dict(clip=1), dict(entry=1), dict(epoch=2), dict(revision=2), dict(target=0),
                        dict(equal=False), dict(hwdec='d3d11-copy'), dict(submittedUs=-1), dict(completed=1)]:
            with self.subTest(changed=changed), self.assertRaises(ValueError):
                validate(plan, report, rows[:2] + [dict(rows[2], **changed)] + rows[3:])
        for changed in [dict(uploads=1), dict(unlocks=33), dict(registrations=2), dict(destroyed=0),
                        dict(error='lost'), dict(fallback='unavailable'), dict(adapter='other')]:
            altered = dict(report, details=dict(details, interop=dict(gpu, **changed)))
            with self.subTest(changed=changed), self.assertRaises(ValueError):
                validate(plan, altered, rows)
        for sequence in (rows[:-1], rows + rows, rows[:-1] + [dict(rows[-1], elapsedUs=2)]):
            with self.assertRaises(ValueError):
                validate(plan, report, sequence)

    def test_presentation_engine(self):
        from presentation.review import engine_timing

        def event(entry, name, time, **data):
            return dict(entry=entry, event=name, observedUs=time, **data)

        start = event(1, 'start-file', 20)
        loaded = event(1, 'file-loaded', 21)
        message = event(1, 'log-message', 22)
        end = event(1, 'end-file', 110, ended=1, error=0, reason=2)
        second = event(2, 'start-file', 114)
        done = event(2, 'file-loaded', 117)
        first = dict(round=0, open=True, startUs=10, entry=1, loadPhases=dict(sentUs=2, readyUs=9), engine=[start])
        next_load = dict(first, round=1, startUs=100, entry=2, engine=[loaded, message, end, second])
        items = engine_timing([first, next_load], [done])
        self.assertEqual(items[0]['loadedToGuiUs'], -2)
        self.assertEqual((items[1]['sentToEndUs'], items[1]['endToStartUs'], items[1]['startToLoadedUs']), (8, 4, 3))
        for change in [[message, end, second], [loaded, end, second], [loaded, message, end, end, second],
                       [loaded, message, dict(end, error=-1), second], [loaded, message, end, dict(second, entry=3)],
                       [loaded, message, dict(end, observedUs=99), second], [loaded, message, second, end]]:
            with self.subTest(events=change), self.assertRaises(ValueError):
                engine_timing([first, dict(next_load, engine=change)], [done])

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

    def test_comparison_save_schedule(self):
        from interaction_timing import save_schedule

        gui = [[0, 'save'], [13, 'joinEnd'], [15, 'saveSubmit'], [23, 'saveScheduled'], [24, 'saveReturned']]
        worker = [[19, 'saveWorker'], [27, 'saveOpened'], [29, 'encodeBegin'], [41, 'callback']]
        events = sorted(gui + worker)
        report = save_schedule(events, True)
        self.assertEqual(report['guiUs'], {'prepare': 2, 'schedule': 8, 'return': 1})
        self.assertEqual(report['workerUs'], {'start': 4, 'open': 8, 'encoder': 2})
        self.assertEqual(report['workerFromReturnUs'], -5)
        later = gui + [[24, 'saveWorker'], *worker[1:]]
        for delay in (0, 2):
            later[5][0] = 24 + delay
            self.assertEqual(save_schedule(later, True)['workerFromReturnUs'], delay)
        self.assertIsNone(save_schedule(gui[:2] + gui[-1:] + worker[-2:], True))
        self.assertIsNone(save_schedule([], False))
        with self.assertRaises(ValueError):
            save_schedule(events, False)
        for index in range(len(events)):
            with self.subTest(index=index), self.assertRaises(ValueError):
                save_schedule(events[:index] + events[index + 1:], True)
        for bad in (events + [events[-1]], gui + worker, sorted(gui + [[8, 'saveWorker'], *worker[1:]]),
                    sorted(gui + [worker[0], [30, 'saveOpened'], *worker[2:]])):
            with self.assertRaises(ValueError):
                save_schedule(bad, True)

    def test_comparison_swap_intervals(self):
        from comparison_events import drag_intervals

        def move(t, column, plan, swap):
            return [[t, 'move', column, plan], [t + 70, 'returned', column], [t + 100, 'splitPaint', column],
                    [t + 200, 'compose'], [t + swap, 'swap']]

        left = move(10, 1, 0, 3000)
        right = move(21010, 2, 16000, 8000)
        last = move(37010, 3, 32000, 2000)

        def review(events):
            return drag_intervals([[0, 'drag'], *events, [60000, 'released']])

        first, second, third = review(left + right + last)
        self.assertNotIn('swapGapUs', first)
        self.assertEqual(second['swapGapUs'], 26000)
        self.assertEqual(second['excessUs'], dict(dispatch=5000, toColumn=0, toCompose=0, compose=5000))
        self.assertEqual(third['swapGapUs'], 10000)
        self.assertEqual(third['excessUs']['compose'], -6000)
        for middle in (right[:2], right[:-1], right + [right[-1]]):
            one, two, three = review(left + middle + last)
            self.assertIn('incomplete', two)
            self.assertFalse(any('swapGapUs' in row for row in (one, two, three)))
        for invalid in (left + last, left + right[1:], left + right + right, left,
                        left + [right[0], *right[2:]], left + right[:2] + [[21110, 'splitPaint', 0], *right[3:]]):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                review(invalid)

    def test_comparison_control_submission(self):
        from comparison_events import controls, presentation

        # The split first reaches its column, then spends 151 ms painting the handle.
        def sample(serial, action, column):
            whole = action == 'whole'
            names = [action, 'returned', 'referencePaint', 'wholePaint' if whole else 'column', 'referenceDone']
            times = [0, 2100, 3400, 4000, 4010]
            values = [column if action == 'edge' else -1, -1, -1, column, 0]
            if not whole:
                names.extend(['dividerPaint', 'tick', 'dividerDone'])
                times.extend([4020, 4021, 155020])
                values.extend([-1, -1, 15625])
            names.extend(['compose', 'swap'])
            times.extend([156000, 159000])
            values.extend([-1, 7])
            return [dict(serial=serial, name=k, us=t + serial * 200000, value=v, plan=-1 if t else 0)
                    for k, t, v in zip(names, times, values, strict=True)]

        rows = {n: sample(n, name, col) for n, (name, col) in enumerate(
            [('whole', -1), ('split', 51), ('edge', 0), ('edge', 101), ('edge', 0), ('edge', 51)], 1)}
        responses = [dict(serial=n, action=seq[0]['name'], dispatchUs=seq[0]['us'],
                          targetUs=seq[3]['us'], responseUs=4000) for n, seq in rows.items()]
        visit = dict(responses=responses)
        whole, split, *edges = controls(visit, rows, 101)
        self.assertNotIn('divider', whole['stagesUs'])
        self.assertEqual((split['responseUs'], split['afterTargetUs'], split['totalUs']), (4000, 155000, 159000))
        self.assertEqual(split['stagesUs']['divider'], 151000)
        self.assertEqual(split['threadUs']['dividerDone'], 15625)
        self.assertEqual(sum(split['stagesUs'].values()), split['totalUs'])
        self.assertEqual([r['column'] for r in edges], [0, 101, 0, 51])
        for change in [dict(serial=100), dict(name='compose'), dict(us=10), dict(value=-5), dict(plan=0)]:
            with self.subTest(change=change), self.assertRaises(ValueError):
                presentation([*rows[2][:7], dict(rows[2][7], **change), *rows[2][8:]], 51)
        for stream in [rows[2][:-1], rows[2][:5] + rows[2][6:], rows[2][:5] + rows[2][3:],
                       rows[2][:-1] + [dict(rows[2][-1], value=0)]]:
            with self.assertRaises(ValueError):
                presentation(stream, 51)
        with self.assertRaises(ValueError):
            controls(visit, {k: v for k, v in rows.items() if k != 1}, 101)
        with self.assertRaises(ValueError):
            controls(dict(responses=[*responses[:4], responses[2], responses[5]]), rows, 101)
        for invalid in [100, 102, 0]:
            with self.assertRaises(ValueError):
                controls(visit, rows, invalid)
        with self.assertRaises(ValueError):
            controls(dict(responses=responses[:-1]), rows, 101)
        with self.assertRaises(ValueError):
            controls(dict(responses=[dict(responses[0], responseUs=10), *responses[1:]]), rows, 101)

    def test_presented_divider_steps(self):
        from presentation.review import divider_timing

        columns = (60, 70, 80, 90, 80, 70, 60, 50)
        moves = [dict(round=i//8 + 1, column=columns[i % 8], startUs=i*10, paintUs=i*10+1,
                      dividerUs=i*10+2, submitUs=i*10+5, endUs=i*10+10, copies=0) for i in range(96 * 8)]
        timing = divider_timing(moves, 100)
        self.assertEqual((timing['matched'], timing['medianUs']), (768, 5))
        moves[2].update(submitUs=-1, paintUs=-1)
        self.assertEqual(divider_timing(moves, 100)['matched'], 767)
        for changed in [dict(round=0), dict(column=80), dict(startUs=11), dict(paintUs=-1),
                        dict(dividerUs=16), dict(submitUs=21), dict(copies=-1)]:
            with self.subTest(changed=changed), self.assertRaises(ValueError):
                divider_timing([moves[0], dict(moves[1], **changed), *moves[2:]], 100)
        with self.assertRaises(ValueError):
            divider_timing(moves[1:], 100)

    def test_navigation_phases(self):
        from interaction_timing import opening

        events = [('open', 0), ('navArm', 200), ('returned', 230), ('padPaint', 240), ('map', 250),
                  ('padDone', 750), ('navFire', 45200), ('navBegin', 45210), ('navCurrent', 45250),
                  ('navBlit', 45300), ('navRead', 45500), ('navReadDone', 130500), ('navReady', 130600),
                  ('navPublish', 130670), ('navPublished', 130700), ('padPaint', 130780),
                  ('image', 130800), ('padDone', 131000)]
        rows = [dict(name=tag, us=stamp, value=5, serial=1) for tag, stamp in events]
        detail = opening(rows, True)
        self.assertEqual(detail['mapDoneUs'], 750)
        self.assertEqual(detail['stagesUs']['timer'], 45000)
        self.assertEqual(detail['stagesUs']['readback'], 85000)
        self.assertEqual(detail['stagesUs']['queue'], 70)
        self.assertEqual(sum(detail['stagesUs'].values()), detail['imageDoneUs'])
        self.assertNotIn('imageUs', opening(rows[:1] + rows[2:6], False))
        for i, changed in ((8, dict(us=1)), (11, dict(name='navRead')), (13, dict(value=4)),
                           (14, dict(serial=2)), (17, dict(name='tick'))):
            with self.subTest(i=i), self.assertRaises(ValueError):
                opening(rows[:i] + [dict(rows[i], **changed)] + rows[i+1:], True)
        with self.assertRaises(ValueError):
            opening(rows, False)

    def test_divider_composition(self):
        from interaction_timing import comparison

        tags = ('move', 'returned', 'referencePaint', 'column', 'referenceDone',
                'dividerPaint', 'dividerDone', 'compose', 'swap')
        groups = {i: [dict(name=k, us=1000*i+j, value=100*i, serial=i) for j, k in enumerate(tags)]
                  for i in (1, 2, 3)}
        moves = [x[0] for x in groups.values()]
        groups[3][-1]['us'] += 25000
        result = comparison(moves, groups)
        self.assertEqual(result[-1]['columnUs'], 3003)
        self.assertEqual(result[-1]['swapGapUs'], 26000)
        self.assertEqual(result[-1]['afterSwapUs'], 992)
        self.assertEqual(result[-1]['responseUs'], 25008)
        reversed_clock = dict(groups)
        reversed_clock[1] = groups[1][:-1] + [dict(groups[1][-1], us=2001)]
        with self.assertRaises(ValueError):
            comparison(moves, reversed_clock)
        self.assertEqual(result[-1]['stagesUs']['compose'], 25001)
        self.assertEqual(sum(result[-1]['stagesUs'].values()), result[-1]['swapUs'] - moves[-1]['us'])
        groups[1].pop()
        self.assertEqual(comparison(moves, groups)[0]['missing'], 'swap')
        self.assertNotIn('swapGapUs', comparison(moves, groups)[1])
        groups[1] = groups[1][:2]
        self.assertEqual(comparison(moves, groups)[0]['missing'], 'column')
        groups[2][3]['value'] = 999
        with self.assertRaises(ValueError):
            comparison(moves, groups)

    def test_interaction_plans(self):
        from stalls import make_plan

        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            clip = root / 'source.mp4'
            for path in (clip, root / 'grid.mp4', root / 'motion-4k.mp4'):
                path.touch()
            for case in ('compare-4k', 'map-4k', 'map-playing'):
                plan = make_plan(root, case, source=clip, rounds=96, reload=True, phases=True)
                self.assertEqual((plan['rounds'], plan['phases'], plan['reload']), (96, True, True))
            self.assertTrue(make_plan(root, 'map', inject='readback')['phases'])
            for case, args in [('map', dict(record=False)), ('wheel', {}), ('compare', dict(rounds=12)),
                               ('map-playing', dict(rounds=0, source=root / 'motion-4k.mp4'))]:
                with self.subTest(case=case), self.assertRaises(ValueError):
                    make_plan(root, case, phases=True, **args)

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

    def test_decoder_pairing(self):
        from decoder_review import HW, compare, distribution, schedule
        plan = list(schedule())
        self.assertEqual(plan[:6], [('no', 'no')] * 3 + [(HW, HW)] * 3)

        def samples(delta):
            result = []
            for i, order in enumerate(plan):
                v = [20 if k == 'no' else 20 + delta for k in order]
                if i < 6:
                    v[1] += .1 if i < 3 else .5
                result.append([{'first.cpuPct': x} for x in v])
            return result

        for change, repeated, practical in [(-.4, 0, False), (-1.5, -1, False), (-2, -1, True), (3, 1, False)]:
            result = compare(samples(change))['results']['first.cpuPct']
            self.assertEqual(result['first']['limit'], .5)
            self.assertEqual(result['repeated'], repeated)
            self.assertEqual(result['practical'], practical)
        data = samples(-2)
        data[-1][0]['unpaired'] = 1
        self.assertIn('unpaired', compare(data)['missing'])
        with self.assertRaises(ValueError):
            compare(data[:-1])
        data[0][0]['first.cpuPct'] = float('inf')
        with self.assertRaises(ValueError):
            compare(data)
        values = {}
        distribution(values, 'gap', [1, 2, None])
        self.assertEqual(values, {'gap.valid': 2})

    def test_review_replaced_pair(self):
        from datetime import datetime, timedelta
        from unittest.mock import patch
        from decoder_review import review, schedule, write

        def playback(folder, request, *args):
            return {'firstUs': 20 if request == 'no' else 30}

        with tempfile.TemporaryDirectory() as name, patch('decoder_review.process', side_effect=playback):
            root = Path(name)
            attempts = []
            history = dict(attempts=attempts, revision='demo', scenario={})
            plan = list(schedule())
            now = datetime(2026, 1, 1)
            for n, order in enumerate([plan[0], *plan], 1):
                folders = []
                for j, request in enumerate(order, 1):
                    path = root / f'{n:02d}-{j}-{request}'
                    path.mkdir()
                    write(path / 'status.json', dict(start=now.isoformat(), end=(now + timedelta(seconds=1)).isoformat()))
                    write(path / 'metrics.json', playback(path, request))
                    write(path / 'environment.json', dict(testDesktop=path.name))
                    now += timedelta(seconds=2)
                    folders.append(path.name)
                    if n == 1:
                        break
                attempts.append(dict(pair=max(1, n-1), requests=order, folders=folders,
                                     status='failed' if n == 1 else 'complete', reason='timeout' if n == 1 else ''))
            write(root / 'campaign.json', history)
            report = review(root)
            self.assertEqual(report['attempted'], 25)
            self.assertEqual(len(report['failures']), 1)
            self.assertEqual(review(root), report)
            for change in (dict(folders=attempts[0]['folders']), dict(pair=3), dict(status='running')):
                write(root / 'campaign.json', dict(history, attempts=[attempts[0], dict(attempts[1], **change), *attempts[2:]]))
                with self.assertRaises(ValueError):
                    review(root)
            write(root / 'campaign.json', history)
            second = root / attempts[1]['folders'][1]
            write(second / 'environment.json', dict(testDesktop=attempts[1]['folders'][0]))
            with self.assertRaisesRegex(ValueError, 'background desktop'):
                review(root)
            write(second / 'environment.json', dict(testDesktop=second.name))
            write(second / 'metrics.json', dict(firstUs=21))
            with self.assertRaisesRegex(ValueError, 'measurements'):
                review(root)

    def test_property_read_costs(self):
        from decoder_evidence import lookup_costs
        row = dict(swapUs=10, swapQueryUs=12, swapReadUs=23, readyUs=31,
                   pathReadUs=175031, decoderReadUs=175036, us=175051)
        expected = dict(picture=2, atSwap=11, wait=8, path=175000, decoder=5, record=15)
        self.assertEqual(lookup_costs(row), expected)
        self.assertEqual(sum(expected.values()), row['us'] - row['swapUs'])
        for key in row:
            for value in (None, -1, False, 1.5):
                with self.assertRaises(ValueError):
                    lookup_costs(dict(row, **{key: value}))
        with self.assertRaises(ValueError):
            lookup_costs(dict(row, pathReadUs=30))

    def test_decoder_window(self):
        from decoder_evidence import HW, window
        plan = dict(kind='begin', requested=HW, mode='seek', media=['a'])
        request = dict(kind='request', requested=HW, setting=HW, code=0)
        load = dict(kind='load', requests=1, submissions=1, requestId=1, generation=1, submittedGeneration=1,
                    entry=1, epoch=1, item=1, expectedItem=1, transform=1, path='a', actualPath='a',
                    swapped=[1, 1, 1, 1, 1], startUs=1, submitUs=2, loadedUs=3, renderUs=4, swapUs=5, us=6,
                    swapDecoder=HW, decoder=HW, swapQueryUs=5, swapReadUs=5, readyUs=5,
                    pathReadUs=5, decoderReadUs=6)
        opened = dict(event='start-file', observedUs=2, entry=1)
        event = dict(event='property-change', observedUs=4, entry=1, decoder=HW)
        loaded = dict(event='file-loaded', observedUs=3, entry=1)
        events = dict(kind='decoderEvents', changes=[opened, loaded, event])
        rows = [plan, request, load, dict(kind='environment', hwdec=HW), events, dict(kind='done', us=15)]
        self.assertEqual(window(rows)['path'], HW)
        self.assertEqual(window(rows[:2] + [dict(load, swapDecoder='no')] + rows[3:])['path'], 'fallback')
        for record in (dict(event, decoder='', observedUs=6), dict(event, decoder='other', observedUs=7)):
            with self.assertRaises(ValueError):
                window(rows[:2] + [dict(load, swapDecoder=record['decoder'])] + rows[3:])
        mixed = dict(events, changes=[opened, loaded, event, dict(event, observedUs=7, decoder='no')])
        self.assertEqual(window(rows[:4] + [mixed, rows[-1]])['path'], 'fallback')
        self.assertEqual(window(rows[:4] + [mixed, rows[-1]])['fallback'], 'mixed')
        no_video_accel = [plan, request, dict(load, decoder='no', swapDecoder='no'),
                          dict(rows[3], hwdec='no'), dict(events, changes=[opened, loaded, dict(event, decoder='no')]),
                          rows[-1]]
        self.assertEqual(window(no_video_accel)['fallback'], 'software-only')
        with self.assertRaisesRegex(ValueError, 'another directory'):
            window([dict(plan, media=['other/a']), *rows[1:]])
        missing = dict(events, changes=[opened, loaded, event, dict(event, observedUs=7, decoder='')])
        with self.assertRaises(ValueError):
            window(rows[:4] + [missing, rows[-1]])
        for bad in (dict(request, code=-1), dict(request, setting='no'), dict(request, requested='no')):
            with self.assertRaises(ValueError):
                window([plan, bad, *rows[2:]])
        for changes in ([], [event], [opened], [event, opened], [opened, event], [opened, opened, loaded, event]):
            with self.assertRaises(ValueError):
                window(rows[:4] + [dict(events, changes=changes), rows[-1]])

    def test_seek_submission(self):
        from decoder_evidence import submitted_targets
        load = dict(epoch=1, generation=3)
        final = [160000, 8, 'seek ', 4, 3, 1, 3]
        data = dict(epoch=1, playing=True, target=4, position=4.2, issuedUs=120000, us=420000,
                    dispatched=[[20000 + 50000*i, 20000 + 50000*i, 20002 + 50000*i, i+2] for i in range(3)],
                    requests=[[20001, 2], [70001, 3], [120001, 4]], progress=[[290000, 4.1, True]],
                    commands=[[60000, 7, 'seek ', 2, 3, 1, 1], final],
                    settledUs=180000, settled=[[180000, 4]], matchUs=175000)
        self.assertEqual(submitted_targets(data, load, 60), [1, 3])
        self.assertEqual(submitted_targets(dict(data, playing=False, position=4, progress=[]), load, 60), [1, 3])
        for change in (dict(matchUs=125000), dict(requests=data['requests'][:-1]), dict(epoch=2),
                       dict(progress=[[290000, 2, True]]), dict(commands=data['commands'][:1]),
                       dict(settled=[[180000, 4], [190000, 3]]), dict(settled=[[180000, 20]]),
                       dict(commands=[[*final[:-1], 2]]), dict(commands=[[*final[:3], 3, *final[4:]]])):
            with self.assertRaises(ValueError):
                submitted_targets(dict(data, **change), load, 60)

    def test_seek_endpoints(self):
        from decoder_evidence import seek_endpoints
        restart = dict(event='playback-restart', observedUs=40, entry=3)
        reading = dict(playing=True, issuedUs=20, us=220, entry=3, target=4, position=4.1,
                       restartUs=40, progress=[[60, 4, False], [130, 4.1, True]],
                       swaps=[[45, 8, 9], [90, 9, 1]], positionUs=60, matchUs=90, resumedUs=130)
        seek_endpoints(reading, [restart])
        skipped = {k: v for k, v in reading.items() if k not in ('matchUs', 'resumedUs')}
        skipped['swaps'] = [[90, 9, 2]]
        seek_endpoints(skipped, [restart])
        paused = {k: v for k, v in reading.items() if k != 'resumedUs'}
        paused.update(playing=False, position=4, progress=[[60, 4, False]])
        seek_endpoints(paused, [restart])
        for change in (dict(restartUs=41), dict(entry=4), dict(positionUs=130), dict(matchUs=45),
                       dict(resumedUs=100), dict(swaps=[[90, 9, -1]]), dict(progress=[[60, 4, True]]),
                       dict(swaps=[[45, 8, 9], [90, 8, 1]]), dict(swaps=[[90, 9, 1], [80, 10, 0]])):
            with self.assertRaises(ValueError):
                seek_endpoints(dict(reading, **change), [restart])
        for change in (dict(swaps=[]), dict(swaps=[[90, 9, 1], [110, 10, 7]]), dict(progress=[])):
            with self.assertRaises(ValueError):
                seek_endpoints(dict(paused, **change), [restart])

    def test_decoder_stream(self):
        from decoder_evidence import stream
        rows = [dict(kind='begin', samples=24, warmupMs=1000, fps=30, width=3840, height=2160)]
        for i in range(2):
            start = 10000000 * i
            rows += [dict(kind='load', us=start + 4000, startUs=start, loadedUs=start + 10, renderUs=start + 20,
                          swapUs=start + 30, entry=i + 1, generation=i + 1, epoch=1),
                     dict(kind='environment', us=start + 5000, width=3840, height=2160, processors=20,
                          viewportWidthPx=1120, viewportHeightPx=650, refreshHz=59.997, **{'pass': i})]
            first = start + 1100000
            for n in range(25):
                tick = first + n * 250000
                rows.append(dict(kind='sample', sample=n, sampleUs=tick, us=tick + 2, cpu100ns=tick * 10,
                                 position=1 + n / 4, revision=min(180, n * 250000 // 33000),
                                 swaps=min(180, n * 250000 // 33000), pending=n == 3,
                                 entry=i + 1, generation=i + 1, epoch=1,
                                 width=3840, height=2160, viewportWidthPx=1120, viewportHeightPx=650,
                                 workingSet=1024, privateBytes=2056, **{'frame-drop-count': 4,
                                                                      'decoder-frame-drop-count': 0}))
            rows.append(dict(kind='play', us=first + 6100000, swaps=[[first + 33000 * m, m] for m in range(1, 181)],
                             heartbeat=list(range(first, first + 6000000, 4000)), following=[], **{'pass': i}))
        good = stream(rows)
        self.assertEqual(good['first']['cpuPct'], 5)
        self.assertEqual(good['replay']['fps'], 30)
        self.assertEqual(good['first']['pendingWaitUs'], [9000])
        self.assertEqual(good['replay']['drops']['frame-drop-count'], 0)
        for invalid in (dict(epoch=2), dict(entry=3), dict(revision=0), dict(cpu100ns=0),
                        dict(sampleUs=rows[6]['sampleUs']-1), dict(viewportWidthPx=1115), dict(height=0),
                        dict(pending='yes'), dict(swaps=0), dict(swaps=23), dict(revision=23),
                        dict(sample=5), dict(workingSet=float('nan')), dict(privateBytes=True),
                        dict(us=rows[6]['sampleUs']-1), dict(**{'frame-drop-count': 3})):
            with self.assertRaises(ValueError):
                stream([*rows[:6], dict(rows[6], **invalid), *rows[7:]])
        for invalid in (dict(processors=0), dict(refreshHz=float('nan')), dict(refreshHz=-1)):
            with self.assertRaises(ValueError):
                stream([*rows[:2], dict(rows[2], **invalid), *rows[3:]])
        with self.assertRaises(ValueError):
            stream(rows[:-1])
        with self.assertRaises(ValueError):
            stream([r for r in rows if r['kind'] != 'environment'])


    def test_final_pending_frame(self):
        from decoder_evidence import pending_updates
        sample = dict(pending=True, swaps=1, sampleUs=30, us=31, revision=8)
        play = dict(swaps=[[20, 8]], following=[40, 9], us=45)
        self.assertEqual(pending_updates([sample], play), [10])
        for changed in ([], [25, 9], [40, 8], [46, 9], [40]):
            with self.assertRaises(ValueError):
                pending_updates([sample], dict(play, following=changed))
        with self.assertRaises(ValueError):
            pending_updates([dict(sample, pending=False)], play)

    def test_format_and_tracks(self):
        from decoder_evidence import measured_formats
        plan = dict(kind='begin', mode='stream', fps=60, clip=4)
        fmt = dict(codec='hevc', source='yuv420p10le', decoded='p010', output='p010', profile='Main 10',
                   matrix='bt.709', primaries='bt.709', transfer='bt.1886', levels='limited',
                   audio='1', subtitle='no', fps='60', threads='0')
        rows = [plan, *[dict(kind=k, format=fmt) for k in ('environment', 'play')] * 2]
        self.assertEqual([f['bitsPerComponent'] for f in measured_formats(rows)], [10, 10])
        for change in (dict(audio='no'), dict(subtitle='2'), dict(matrix='bt.601'), dict(codec='h264'),
                       dict(source='yuv420p'), dict(output='nv12'), dict(decoded=''), dict(fps='30')):
            with self.assertRaises(ValueError):
                measured_formats(rows[:-1] + [dict(kind='play', format=dict(fmt, **change))])
        with self.assertRaises(ValueError):
            measured_formats([dict(plan, clip=3), *rows[1:]])

    def test_decoder_first_marker(self):
        from decoder_evidence import first_marker
        value = 0b10101 << 15 | 3 << 12
        levels = [192 if bit == '1' else 63 for bit in f'{value:020b}']
        self.assertEqual(first_marker(levels, 3), value)
        for sample in (levels[:-1], levels[:-1] + [255], levels[:-1] + [64], [191] + levels[1:]):
            with self.assertRaises(ValueError):
                first_marker(sample, 3)
        with self.assertRaises(ValueError):
            first_marker(levels, 4)

    def test_decoder_rotation(self):
        from decoder_images import check_stripe
        plan = dict(width=200, height=100, clip=1)

        class Rotated:
            size = 160, 200

            def getpixel(self, point):
                word = 0b10101 << 15 | 1 << 12 | 25
                return (255 if point[0] == 80 and word & (1 << (19 - point[1] // 10)) else 0,) * 3

        check_stripe(Rotated(), plan, 25, 90, True)
        for frame, angle in ((25, 270), (26, 90), (25, 0)):
            with self.assertRaises(ValueError):
                check_stripe(Rotated(), plan, frame, angle, True)


    def test_decoder_step_interval(self):
        from decoder_steps import active_paths
        from decoder_evidence import HW
        from trace_evidence import decoder
        sample = dict(firstDecoder=HW, decoder=HW, entry=1, epoch=1, generation=1, beginUs=4, endUs=8)
        change = dict(event='property-change', observedUs=3, decoder='no', entry=1)
        events = [dict(event='start-file', observedUs=1, entry=1), change,
                  dict(event='file-loaded', observedUs=3, entry=1), dict(change, decoder=HW, observedUs=4)]
        self.assertEqual(decoder(HW, active_paths(events, [sample])), HW)
        for time in [5, 8]:
            self.assertEqual(decoder(HW, active_paths([*events, dict(change, observedUs=time)], [sample])), 'fallback')
        with self.assertRaises(ValueError):
            decoder(HW, active_paths([*events, dict(change, decoder='', observedUs=6)], [sample]))
        with self.assertRaises(ValueError):
            active_paths(events, [sample, sample])

    def test_decoder_reconstruction(self):
        from decoder_evidence import HW, restored_paths
        from trace_evidence import decoder

        start = dict(entry=10, epoch=1, item=3, generation=2, us=100)
        rows, events = [], []
        for i in (1, 2):
            base = i * 100
            rows.append(dict(kind='rebuilt', passNumber=i, entry=10+i, previous=9+i, startUs=base+5,
                             readyUs=base+40, us=base+60, decoder=HW))
            rows[-1]['pass'] = rows[-1].pop('passNumber')
            rows.append(dict(start, kind='image', name=f'context-{i}', entry=10+i, epoch=i+1, us=base+70, decoder=HW))
            events.extend([dict(event=ev, entry=10+i, observedUs=base+j+10) for j, ev in
                           enumerate(('start-file', 'file-loaded'))])
            events.append(dict(event='property-change', entry=10+i, observedUs=base+20, decoder=''))
        self.assertEqual(decoder(HW, restored_paths(rows, events, start)), HW)
        for item in (dict(rows[-1], item=2), dict(rows[-1], generation=3), dict(rows[-1], epoch=2),
                     dict(rows[-1], entry=11), dict(rows[-1], us=250)):
            with self.assertRaises(ValueError):
                restored_paths([*rows[:-1], item], events, start)
        late = dict(events[-1], observedUs=250, decoder='no')
        self.assertEqual(decoder(HW, restored_paths(rows, [*events, late], start)), 'fallback')
        with self.assertRaises(ValueError):
            decoder(HW, restored_paths(rows, [*events, dict(late, decoder='')], start))
        with self.assertRaises(ValueError):
            restored_paths(rows, events[1:], start)

    def test_original_swap_evidence(self):
        from base64 import b64encode
        from decoder_evidence import original_picture

        def stripe(value):
            return b64encode(bytes([value]) * 28).decode('ascii')

        plan = dict(kind='begin', fps=30)
        load = dict(kind='load', swapRows=stripe(20), entry=1)
        env = dict(kind='environment', viewportWidthPx=1)
        adjacent = dict(kind='reference', frame=1, position=1 / 30, rows=stripe(28), entry=1)
        target = dict(adjacent, frame=0, position=0, rows=stripe(21))
        rows = [plan, load, env, adjacent, target]
        self.assertEqual(original_picture(rows), dict(firstToZero=1, firstToNext=8, zeroToNext=7))
        for bad in (dict(target, entry=2), dict(target, position=1 / 30), dict(target, rows=stripe(22)),
                    dict(target, rows='')):
            with self.assertRaises(ValueError):
                original_picture([plan, load, env, adjacent, bad])
        for bad in (dict(adjacent, rows=stripe(21)), dict(adjacent, frame=2)):
            with self.assertRaises(ValueError):
                original_picture([plan, load, env, bad, target])
        with self.assertRaises(ValueError):
            original_picture([plan, dict(load, swapRows=adjacent['rows']), env, adjacent, target])

    def test_gpu_engines(self):
        from decoder_evidence import gpu_activity

        key = '0x00000000_0x0000cc01'
        device = dict(name='adapter', luid=key, node=0, localBytes=12,
                      localBudget=2000, nonLocalBytes=0, nonLocalBudget=8000)
        prefix = f'pid_13_luid_{key}_phys_0_eng_2_engtype_videodecode'
        first = dict(sampleUs=100, queryEndUs=110, us=115,
                     gpuMemory=dict(pid=13, adapters=[device]), engines={})
        valid = dict(first, engines={prefix: 10.5})
        rows = [first, valid, first, valid]
        self.assertEqual(gpu_activity(rows, 1, True)['rates'][prefix], [10.5, 10.5])
        with self.assertRaises(ValueError):
            gpu_activity(rows, 1, False)
        for bad in [first, dict(valid, queryEndUs=118), dict(valid, engines={prefix: float('nan')}),
                    dict(valid, engines={prefix: -1}), dict(valid, engines={prefix.replace('13', '14'): 1.5}),
                    dict(valid, engines={prefix.replace('cc01', 'cc02'): 2.5})]:
            with self.assertRaises(ValueError):
                gpu_activity([first, bad, first, bad], 1, True)

    def test_trace_interval_invalid_readings(self):
        sample = dict(generation=1, epoch=1, position=2.25)
        self.assertEqual(increment(sample, dict(sample, position=2.5), 'position'), .25)
        for bad in (None, True, '5', float('inf'), float('nan')):
            other = dict(sample, position=bad)
            for first, last in ((sample, other), (other, sample)):
                with self.assertRaises(ValueError):
                    increment(first, last, 'position')

    def test_switch_samples(self):
        from decoder_evidence import switch_samples

        loads = [dict(startUs=i * 500000, entry=i + 8, epoch=2, generation=i + 1) for i in range(5)]
        rounds = [dict(us=i * 500000 + 10000) for i in range(5)]
        points = [dict(loads[i], us=rounds[i]['us'] + 150000, paused=True, pending=0, errors=0, position=0,
                       round=i, workingSet=20, privateBytes=10, threads=5, handles=42) for i in (0, 4)]
        end = dict(points[-1], us=points[-1]['us'] + 3000000)
        switch_samples(points, [end], loads, rounds)
        for change in (dict(us=end['us'] - 1), dict(generation=1), dict(round=0), dict(epoch=1), dict(entry=8),
                       dict(paused=False), dict(errors=1), dict(position=1), dict(pending=1), dict(workingSet=0)):
            with self.assertRaises(ValueError):
                switch_samples(points, [dict(end, **change)], loads, rounds)
        for time in (points[0]['us'] - 1, loads[1]['startUs']):
            with self.assertRaises(ValueError):
                switch_samples([dict(points[0], us=time), points[1]], [end], loads, rounds)

    def test_switch_frame_checks(self):
        from base64 import b64encode
        from decoder_evidence import switch_frames
        from decoder_review import metrics

        with self.assertRaisesRegex(ValueError, 'separate'):
            metrics(dict(firstSwaps=[1]))

        first = dict(kind='load', entry=1)
        second = dict(kind='load', entry=2)
        spec = dict(kind='begin', clips=[3, 0], stress=False, order=[0, 1])
        rows = [spec, first, second, dict(kind='environment', viewportWidthPx=1)]
        self.assertEqual(switch_frames(rows), [])
        marker = (0b10101 << 15) | (3 << 12)
        first['swapLevels'] = [235 if marker & (1 << bit) else 16 for bit in reversed(range(20))]
        second['swapRows'] = b64encode(bytes(28)).decode('ascii')
        rows += [dict(kind='original', entry=2, rows=second['swapRows']) for _ in range(2)]
        with self.assertRaises(ValueError):
            switch_frames(rows)
        spec['switchFrames'] = True
        self.assertEqual(switch_frames(rows), [dict(clip=3, marker=marker), dict(clip=0, differences=[0, 0])])
        with self.assertRaises(ValueError):
            switch_frames(rows[:-1])
        rows[-1]['rows'] = b64encode(bytes([2]) * 28).decode('ascii')
        with self.assertRaises(ValueError):
            switch_frames(rows)
        first['swapLevels'][-1] = 235
        with self.assertRaisesRegex(ValueError, 'wrong clip'):
            switch_frames(rows)

    def test_switch_sources(self):
        from decoder_campaign import scenario
        from decoder_evidence import switches
        from decoders import make_plan

        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            for sample, ids, names in [('small', [1, 2], ['switch-a.mp4', 'switch-b.mp4']),
                                       ('mixed', [3, 4], ['avc-60.mp4', 'hevc-60.mp4'])]:
                for name in names:
                    (root / name).touch()
                plan = scenario(root, root, 'stress', sample, None)
                self.assertEqual(plan['clips'], ids)
                self.assertEqual(plan['order'], [0] + [0, 1] * 48)
                self.assertEqual([Path(p).name for p in plan['media']], names)
                self.assertTrue(plan['stress'])
                with self.assertRaisesRegex(ValueError, 'wrong duration study files'):
                    switches([dict(plan, kind='begin', media=plan['media'][::-1])])
            with self.assertRaises(ValueError):
                scenario(root, root, 'switch', 'small', None)
            with self.assertRaises(ValueError):
                make_plan(root, root, 'stress', 'small', 'no', original=root / 'switch-a.mp4')

    def test_superseded_seek(self):
        from decoder_evidence import superseded_seeks

        loads = [dict(requestId=10 * i, generation=i+1, entry=i+1, startUs=i*100, submitUs=i*100+10, us=i*100+40)
                 for i in range(8)]
        rows = []
        for i in (3, 6):
            rows.extend([dict(kind='interrupted', pending=1, generation=i, entry=i, request=i*10-1, us=i*100-5),
                         dict(kind='superseded', request=i*10-1, current=False, ok=i == 3, generation=i+1, us=i*100+5)])
        superseded_seeks(rows, loads, False)
        superseded_seeks([], loads, True)
        for change in [dict(current=True), dict(generation=3), dict(request=20), dict(us=299), dict(us=311)]:
            with self.assertRaises(ValueError):
                superseded_seeks([rows[0], dict(rows[1], **change), *rows[2:]], loads, False)
        for incomplete in (rows[:-1], rows[1:], rows + rows):
            with self.assertRaises(ValueError):
                superseded_seeks(incomplete, loads, False)
        with self.assertRaises(ValueError):
            superseded_seeks(rows, loads, True)

    def test_step_revision(self):
        from decoder_steps import collect

        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)
            status = dict(exit=0, requested='no', revision='A')
            (path / 'status.json').write_text(json.dumps(status), encoding='utf-8')
            (path / 'environment.json').write_text(json.dumps(dict(revision='B')), encoding='utf-8')
            for revision in ('A', 'B', ''):
                with self.assertRaisesRegex(ValueError, 'different revision'):
                    collect(path, 'no', Inputs(), revision=revision)

    def test_two_sided_recheck(self):
        controls = [[1, 2, 1], [-3, 2, 1]]
        for values, direction in [([2, 3, 4], 0), ([-4, 4, -4], -1), ([4, 4, 3], 1)]:
            self.assertEqual(paired(controls, values)['direction'], direction)
        for values in ([3, 2], [float('nan'), 2, 3]):
            with self.assertRaises(ValueError):
                paired(controls, values)


if __name__ == '__main__':
    unittest.main()

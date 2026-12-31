"""Exercise framing report checks with small deterministic traces, without opening a window."""
import copy
import json
from pathlib import Path
import runpy
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'gui/benchmarks'))
bench = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'gui/benchmarks/framing-evidence.py'))


def recording(case='grid-hidden'):
    playing = case.startswith('4k-')
    inputs = [[n * 25, 'wheel', 400, 250] for n in range(8)] + [[300, 'press', 200, 250]]
    moves = [[300 + 16 * n, 'move', 200 + min(n, 80 - n) * 8, 250] for n in range(1, 81)]
    inputs += moves + [[1590, 'release', 200, 250], [1600, 'preview', 0, 0], [1800, 'restore', 0, 0]]
    drag = [[t + 4, 8, x - 3000, -1550, 6400, 3600] for t, _, x, _ in moves]
    changes = [[12, 1.5, -200, -87, 1200, 675], [255, 8, -2800, -1550, 6400, 3600]]
    changes += drag + [[1610, 1, 0, 25, 800, 450], [1812, *drag[-1][1:]]]
    return {
        **dict.fromkeys(bench['CONFIG'], 1), 'media': 'motion-4k.mp4' if playing else 'grid.mp4',
        'paused': not playing, 'controls': case.endswith('-open'),
        'startPosition': 1, 'endPosition': 3 if playing else 1,
        'before': {'privateBytes': 10, 'frame-drop-count': 5, 'decoder-frame-drop-count': 3},
        'after': {'privateBytes': 7, 'frame-drop-count': 7, 'decoder-frame-drop-count': 0},
        'trace': {'inputs': inputs, 'changes': changes, 'dragIntervalsUs': [16] * 79,
                  'firstZoomUs': 12, 'settledZoomUs': 80}
    }


class FramingEvidence(unittest.TestCase):
    def test_navigator_layout_comparison(self):
        nav = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'gui/benchmarks/compare-navigation.py'))
        record = nav['record_map']
        old = dict(mapWidth=161, mapHeight=90.5625)
        new = dict(mapWidth=104 * 16 / 9, mapHeight=104)
        sizes = {}
        record(sizes, old, 'baseline', False)
        with self.assertRaises(ValueError):
            record(sizes, new, 'candidate', False)
        record(sizes, new, 'candidate', True)
        self.assertEqual(sizes, dict(baseline=old, candidate=new))
        for role, changed in (('baseline', new), ('candidate', old)):
            with self.subTest(role=role), self.assertRaises(ValueError):
                record(sizes, changed, role, True)
        for width in (0, -1, 180, float('nan'), float('inf')):
            with self.subTest(width=width), self.assertRaises(ValueError):
                record({'baseline': old}, dict(new, mapWidth=width), 'candidate', True)

    def test_navigator_path_and_cache(self):
        nav = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'gui/benchmarks/compare-navigation.py'))
        targets = [.5 + .4 * min(i, 80 - i) / 80 for i in range(1, 81)] + [.35, .65] * 6
        names = ['move'] * 80 + ['view1', 'view2'] * 6
        times = [1500000 + i * 16000 for i in range(92)]
        inputs = [[t, name, target, t] for t, name, target in zip(times, names, targets)]
        swaps = [[t + 2000, target] for t, target in zip(times, targets)]
        trace = dict(inputs=inputs, swaps=swaps, dragSwaps=80, scale=8, openUs=100, mapPaintUs=3000,
                     imagePaintUs=50000, saveReturnedUs=[50, 60], heartbeatUs=list(range(4000, 3100000, 4000)))
        points = {}
        names = ('before', 'ready', 'idle', 'drag', 'recalled', 'closed')
        for hits, name, time in zip((0, 0, 0, 80, 92, 92), names, (0, 350000, 1350000, 2770000, 3000000, 3100000)):
            n = int(name != 'before')
            stats = dict(players=1, cached=int(name not in ('before', 'closed')), peakPending=n, hits=hits,
                         requests=n, readbacks=n, published=n, canceled=0, failed=0, stale=0, pending=0)
            points[name] = dict(timeUs=time, position=1, navigation=stats, **dict.fromkeys(nav['RESOURCES'], 1))
        trace['checkpoints'] = points
        data = dict(trace=trace, scenario='grid-paused', enabled=True)
        result = nav['timing'](data)
        self.assertEqual((result['dragP95Us'], result['recallMaxUs']), (16000, 2000))
        self.assertIsNone(result['drops']['frame-drop-count'])
        for name in ('readbacks', 'players', 'cached', 'pending', 'requests', 'peakPending', 'stale'):
            modified = copy.deepcopy(data)
            modified['trace']['checkpoints']['closed']['navigation'][name] += 1
            with self.subTest(name=name), self.assertRaises(ValueError):
                nav['timing'](modified)
        for field, index in (('inputs', 5), ('swaps', 10), ('swaps', -1)):
            modified = copy.deepcopy(data)
            modified['trace'][field][index][1] = 'skip' if field == 'inputs' else .917
            with self.subTest(field=field, index=index), self.assertRaises(ValueError):
                nav['timing'](modified)
        for field, value in (('enabled', False), ('scenario', '4k-playing')):
            with self.subTest(field=field), self.assertRaises(ValueError):
                nav['timing']({**data, field: value})
        with self.assertRaises(ValueError):
            bench['resources']({'before': {}, 'after': {}, 'navigation': points['closed']['navigation']})

        points['recalled']['navigation']['hits'] = 80
        with self.assertRaises(ValueError):
            nav['timing'](data)

    def test_visible_picture_page_reuses_one_paused_image(self):
        counters = dict(players=1, requests=1, readbacks=1, published=1, pending=0, cached=1)
        data = dict(before={}, after={}, controls=True, picturePage=True, paused=True, navigation=counters)
        self.assertEqual(bench['resources'](data)['navigation'], counters)
        for change in (dict(paused=False), dict(controls=False), dict(picturePage=False, controls=False),
                       dict(navigation={**counters, 'readbacks': 2}), dict(navigation={**counters, 'pending': 1})):
            with self.subTest(change=change), self.assertRaises(ValueError):
                bench['resources']({**data, **change})

    def test_navigator_stress(self):
        nav = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'gui/benchmarks/compare-navigation.py'))
        samples = []
        for n in range(4, 97, 4):
            stats = dict(players=1, cached=0, peakPending=1, hits=n * 8, requests=n, readbacks=n, published=n,
                         canceled=0, failed=0, stale=0, pending=0)
            samples.append(dict(round=n, timeUs=1000000 * n, position=1, liveFramebuffers=1, navigation=stats,
                                **dict.fromkeys(nav['RESOURCES'], n)))
        settled = dict(samples[-1], timeUs=99000000)
        data = dict(enabled=True, trace=dict(samples=samples, settled=settled))
        self.assertEqual(nav['stress'](data)['resources']['handles']['64'], 64)
        for field, bad in [('timeUs', 96500000), ('liveFramebuffers', 2), ('position', 2), ('round', 92)]:
            with self.subTest(field=field), self.assertRaises(ValueError):
                nav['stress'](dict(enabled=True, trace=dict(samples=samples, settled={**settled, field: bad})))
        samples.pop(4)
        with self.assertRaises(ValueError):
            nav['stress'](data)

    def test_same_build_review(self):
        review = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'gui/benchmarks/review-framing.py'))['review']
        case = dict(candidateMinusBaselineUs=dict(drag=[-65, 20, 40]))
        reference = dict(environment={'gpu': 'same'}, hashes={'binary': 'same'}, revision='a',
                         cases={'paused': case}, selfCompare=True, stress=False)
        trial = dict(reference, selfCompare=False)
        for values, required in [([66, 65, -90], False), ([66, -90, 70], True), ([65, 65, 65], False)]:
            trial['cases'] = {'paused': dict(candidateMinusBaselineUs=dict(drag=values))}
            self.assertEqual(review(reference, trial)['paused']['drag']['recheck'], required)
        for field, value in [('hashes', {}), ('environment', {}), ('revision', 'b'), ('selfCompare', True)]:
            with self.subTest(field=field), self.assertRaises(ValueError):
                review(reference, {**trial, field: value})

    def test_step_trajectory(self):
        validate = runpy.run_path(str(Path(__file__).resolve().parents[2] /
                                       'gui/benchmarks/compare-steps.py'))['validate_steps']
        frames = [dict(best_effort_timestamp_time=str(n / 30)) for n in range(540)]
        keys = [0, 250, 500]
        samples = []

        def step(i, scenario='after-seek'):
            j = i + (1 if scenario == 'forward' else -1)
            samples.append({'fromFrame': i, 'targetFrame': j, 'from': i / 30, 'target': j / 30,
                            'fromKeyDistance': i % 250, 'targetKeyDistance': j % 250, 'confirmed': j / 30,
                            'paused': True, 'commands': 1, 'scenario': scenario, 'positionReads': 0,
                            'keyToSwapMs': 4, 'keyToPositionMs': 3})
        for n in (38, 142, 265, 347, 413, 490):
            step(n)
        for n in (250, 500):
            for i in (-1, 0, 1, 2):
                step(n + i)
            for i in (2, 1, 0, -1):
                step(n + i, 'backward')
            for i in (-2, -1, 0, 1):
                step(n + i, 'forward')
        validate('original', samples, frames, keys)  # A restart event can be absent.
        for key, value in [('commands', 2), ('positionReads', 2), ('targetKeyDistance', 1),
                           ('targetFrame', 500), ('confirmed', 4.3), ('keyToPositionMs', -1),
                           ('keyToRestartMs', float('nan')), ('scenario', 'backward')]:
            with self.subTest(field=key), self.assertRaises(ValueError):
                validate('original', samples[:-1] + [{**samples[-1], key: value}], frames, keys)
        with self.assertRaises(ValueError):
            validate('original', samples[:-1], frames, keys)

    def test_playback_inputs(self):
        from benchmark_inputs import Inputs
        probes = Inputs()
        meta = dict(inputs=[dict(name='fixture', sha256='a' * 64)], desktopMode='background', testDesktop='D1',
                    processors=['CPU'], graphics=['GPU'], qtLibraries=['qt'], ffmpeg='8', ffprobe='8')
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            def verify(**changes):
                (root / 'environment.json').write_text(json.dumps({**meta, **changes}), encoding='utf-8')
                probes.check(root, {'fixture'})
            verify()
            verify(testDesktop='D2')
            for change in (dict(inputs=[]), dict(inputs=meta['inputs'] * 2), dict(graphics=['GPU2']),
                           dict(testDesktop=''), dict(inputs=[dict(name='fixture', sha256='b' * 64)])):
                with self.subTest(change=change), self.assertRaises(ValueError):
                    verify(**change)

    def test_stress_checkpoints(self):
        check = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'gui/benchmarks/compare-stress.py'))
        points = [dict(round=i, generation=2 * i + 1, width=960, height=540, decoderThreadSetting=8,
                       liveFramebuffers=1, privateMiB=i, handles=4, gdi=3, user=2) for i in range(4, 97, 4)]
        details = dict(group='switch', automatic=False, logicalProcessors=20, firstThreadSetting=0,
                       checkpointResources=points, settled=points[-1], dpr=1, hwdec="no", mpv="0.42", refreshRate=60)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            items = [1] + [1, 2] * 48
            checks = [dict(name=f'latest item {item}, generation {2 * i + 1} loaded', passed=True)
                      for i, item in enumerate(items)]
            checks.append(dict(name='all 96 diagnostic rounds sampled at rest', passed=True))
            log = '\n'.join(f'loadfile submitted: C:/media/长片 {"AB"[item - 1]}.mp4 (pause=yes)' for item in items)

            def measured(events=checks, text=log):
                (root / 'switch.log').write_text(text, encoding='utf-8')
                data = dict(passed=True, details=details, checks=events, qt="6.11")
                (root / 'switch.json').write_text(json.dumps(data), encoding='utf-8')
                return check['summary'](root, 'switch', False)
            self.assertEqual(measured()['resources']['privateMiB']['12-96'], 84)
            for events, text in [([], log), (checks[:-1], log), (checks[1:], log),
                                 (checks, log.replace('长片 A', '长片 B', 1)), (checks, log.split('\n', 1)[1]),
                                 ([dict(checks[0], passed=False)] + checks[1:], log)]:
                with self.assertRaises(ValueError):
                    measured(events, text)
            for key in ('generation', 'decoderThreadSetting', 'liveFramebuffers', 'width', 'round'):
                original = points[5][key]
                points[5][key] += 1
                with self.subTest(key=key), self.assertRaises(ValueError):
                    measured()
                points[5][key] = original
            points.pop()
            with self.assertRaises(ValueError):
                measured()

    def test_preview_repetitions(self):
        measure = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'gui/benchmarks/framing-diagnostics.py'))
        data = recording()
        rounds = [dict(enter=dict(outlinePaints=1, swapUs=100 if not i else i),
                       release=dict(outlinePaints=0, swapUs=2)) for i in range(11)]
        data['trace'] = dict(previewMode='outline', rounds=rounds, restored=True)
        row = measure['preview_sample'](data)
        self.assertEqual(row['enter']['first']['swapUs'], 100)
        self.assertEqual(row['enter']['repeated']['swapUs'], 5.5)
        self.assertIsNone(row['enter']['repeated']['composeToSwapUs'])
        data['trace']['previewMode'] = 'hidden'
        with self.assertRaises(ValueError):
            measure['preview_sample'](data)
        rounds.pop()
        with self.assertRaises(ValueError):
            measure['preview_sample'](data)

    def test_diagnostic_gap_and_render(self):
        diagnostics = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'gui/benchmarks/framing-diagnostics.py'))
        data = recording()
        trace = data['trace']
        trace['stagesUs'] = {'first': dict(paint=3, swap=12)}
        trace['diagnostics'] = dict(
            schedule=[dict(dispatchedUs=t, plannedUs=t - 2, action=op) for t, op, *_ in trace['inputs']],
            events=[[3, 'paint'], [4, 'renderBegin'], [6, 'renderEnd'], [7, 'copyBegin'], [8, 'copyEnd']],
            heartbeatUs=[3, 15, 24, 50, 55])
        row = diagnostics['input_sample'](trace)
        self.assertEqual(row['maxGap']['gapUs'], 26)
        self.assertEqual([i['dispatchedUs'] for i in row['maxGap']['inputs']], [0, 25, 50, 75])
        self.assertEqual(row['stages']['renderUs'], 2)
        self.assertEqual(row['stages']['copyUs'], 1)
        self.assertEqual(row['wheelDelaysUs'], [2] * 8)
        with self.assertRaises(ValueError):
            bench['sample'](data, 'grid-hidden')
        trace['diagnostics']['events'] = [[t + 1, 'returned'] for t, *_ in trace['inputs']]
        self.assertEqual(diagnostics['drag_sample'](trace)['handlerUs'], [1] * 80)
        trace['diagnostics']['events'].pop()
        with self.assertRaises(ValueError):
            diagnostics['drag_sample'](trace)
        trace['diagnostics']['events'] = [[3, 'paint'], [4, 'reuse']]
        self.assertEqual(diagnostics['input_sample'](trace)['stages'], {'reuse': 4})
        trace['diagnostics']['schedule'].pop()
        with self.assertRaises(ValueError):
            diagnostics['input_sample'](trace)

    def test_intervals_and_missing_counters(self):
        data = recording()
        row = bench['sample'](data, 'grid-hidden')
        self.assertEqual(row['frameDrops'], 2)
        self.assertIsNone(row['decoderDrops'])  # A reset is not zero dropped frames.
        self.assertEqual(row['privateBytesDelta'], -3)
        self.assertEqual(row['wheelIntervalsUs']['max'], 25)
        self.assertEqual(row['inputIntervalsUs']['n'], 79)
        self.assertEqual(bench['distribution'](range(1, 21))['p95'], 19)
        del data['after']['frame-drop-count']
        other = bench['sample'](data, 'grid-hidden')
        self.assertIsNone(bench['aggregate']([row, other], [16, 16])['summary']['frameDrops'])

    def test_paint_and_restore(self):
        data = recording()
        trace = data['trace']
        stages = trace['stagesUs'] = {k: dict(returned=1, paint=3, swap=n)
                                      for k, n in [('first', 12), ('preview', 10), ('restore', 12)]}
        bench['sample'](data, 'grid-hidden')  # A compose signal may be absent.
        stages['first']['compose'] = 2
        with self.assertRaises(ValueError):
            bench['sample'](data, 'grid-hidden')
        stages['first']['compose'] = 5
        trace['changes'][-1][2] += 1
        with self.assertRaises(ValueError):
            bench['sample'](data, 'grid-hidden')

    def test_selection_commits_only_on_release(self):
        data = recording()
        data['selection'] = True
        events = ['press'] + ['move'] * 36 + ['release']
        data['trace'] = dict(inputs=[[n, op, n, n] for n, op in enumerate(events)],
                             paintTimesUs=[2, 6, 28], swapTimesUs=[42, 50, 70, 88],
                             firstOutlinePaintUs=1, releaseToSwapUs=5, undoAtUs=85, undoToSwapUs=3,
                             dragChanges=0, releaseChanges=1)
        data['navigation'] = dict(players=1, requests=0, readbacks=0, pending=0, cached=0)
        selected = bench['selection_sample'](data, 'grid-hidden')
        self.assertEqual(selected['releaseMs'], .005)
        self.assertEqual(selected['navigation'], data['navigation'])
        for field in ('dragChanges', 'releaseChanges', 'undoToSwapUs'):
            with self.subTest(field=field), self.assertRaises(ValueError):
                bench['selection_sample']({**data, 'trace': {**data['trace'], field: 2}}, 'grid-hidden')

    def test_alternating_series(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            order = ('baseline-1', 'candidate-1', 'candidate-2', 'baseline-2', 'baseline-3', 'candidate-3')
            for n, folder in enumerate(order):
                role = folder.split('-')[0]
                files = ('grid.mp4', 'motion-4k.mp4', 'libmpv-2.dll', 'zopana_framing_trace.exe')
                meta = dict(time=f'2026-01-01T00:00:0{n}.0000000+08:00', revision=role, graphics=[],
                            inputs=[dict(name=f, sha256=role if f.endswith('.exe') else f) for f in files])
                (root / folder).mkdir()
                (root / folder / 'environment.json').write_text(json.dumps(meta), encoding='utf-8')
                for case in bench['CASES']:
                    path = root / folder / case
                    path.mkdir()
                    (path / 'results.json').write_text(json.dumps(recording(case)), encoding='utf-8')
            group = bench['compare'](root)['cases']['4k-open']
            self.assertEqual(group['baseline']['summary']['dragIntervalsUs']['n'], 237)
            self.assertEqual(group['candidateMinusBaselineUs']['previewUs'], [0, 0, 0])
            self.assertEqual(group['maxAbsoluteDifferenceUs']['firstZoomUs'], 0)
            meta_path = root / 'candidate-2/environment.json'
            original = meta_path.read_text(encoding='utf-8')
            for field in ('desktopMode', 'grid.mp4', 'motion-4k.mp4', 'libmpv-2.dll', 'processors',
                          'qtLibraries', 'missing', 'duplicate', 'player', 'binary'):
                meta = json.loads(original)
                if field == 'desktopMode':
                    meta.update(testDesktop='ZopanaTests-1', desktopMode='background')
                elif field == 'missing':
                    meta['inputs'].pop(0)
                elif field == 'duplicate':
                    meta['inputs'].append(meta['inputs'][0])
                elif field == 'binary':
                    meta['inputs'][-1]['sha256'] = 'different'
                elif field == 'player':
                    meta['playerSha256'] = 'different'
                elif field in ('processors', 'qtLibraries'):
                    meta[field] = ['different']
                else:
                    next(item for item in meta['inputs'] if item['name'] == field)['sha256'] = 'different'
                meta_path.write_text(json.dumps(meta), encoding='utf-8')
                with self.subTest(field=field), self.assertRaises(ValueError):
                    bench['compare'](root)
            meta_path.write_text(original, encoding='utf-8')
            path = root / 'candidate-2/grid-open/results.json'
            for key in ('recorded', 'devicePixelRatio', 'trace'):
                data = recording('grid-open')
                if key == 'trace':
                    data[key]['inputs'][20][2] += 1
                else:
                    data[key] = 2
                path.write_text(json.dumps(data), encoding='utf-8')
                with self.subTest(key=key), self.assertRaises(ValueError):
                    bench['compare'](root)


if __name__ == '__main__':
    unittest.main()

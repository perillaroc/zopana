"""Run a single fixed decoder comparison in fresh background processes."""
from pathlib import Path

from decoder_review import process, review, schedule
from decoder_steps import read, run as run_steps
from decoders import make_plan
from trace_runner import Inputs, arguments, run, write


def scenario(fixtures, clips, mode, sample, gops, original=None):
    if original and mode != 'switch':
        raise ValueError('the original clip is used only in the switch case')
    if mode == 'steps':
        if sample in ('4k', 'avc', 'hevc'):
            path = make_plan(fixtures, clips, 'stream', sample, 'no')['media'][0]
        elif gops and sample in ('gop-30', 'gop-90', 'gop-250'):
            path = (gops / (sample + '.mp4')).resolve(strict=True).as_posix()
        else:
            raise ValueError('choose one of the 4K files')
        return dict(steps=path)
    if ((mode == 'switch' and sample != 'mixed')
            or (mode == 'stress' and sample not in ('small', 'mixed'))):
        raise ValueError('select mixed for switching or mixed/small for repeated switching')
    spec = make_plan(fixtures, clips, mode, 'avc' if sample == 'mixed' else sample, 'no', original)
    del spec['requested']
    return spec


def campaign(args):
    root = args.output
    spec = scenario(args.media, args.clips, args.mode, args.sample, args.gops, args.original)
    if args.sample == 'mixed' and args.mode not in ('switch', 'stress'):
        raise ValueError('mixed is for switching only')
    fixed = dict(revision=args.revision, scenario=spec, build=str(args.build.resolve(strict=True)),
                 nativeDpr=args.native_dpr, qt=str(args.qt.resolve(strict=True)))
    log = root / 'campaign.json'
    if args.resume:
        history = read(log)
        if fixed != {k: v for k, v in history.items() if k != 'attempts'}:
            raise ValueError('cannot resume with different inputs')
        attempts = history['attempts']
        if attempts and attempts[-1]['status'] == 'running':
            raise ValueError('last pair is still running or lacks an exit status')
    else:
        root.mkdir(parents=True)
        attempts = []
        history = dict(fixed, attempts=attempts)
        write(log, history)
    valid = 0
    inputs = Inputs()
    pairs = list(schedule())
    for item in attempts:
        if item['status'] == 'complete':
            if (item['pair'] != valid + 1 or len(item['folders']) != 2
                    or item['requests'] != list(pairs[valid])):
                raise ValueError('invalid completed pair')
            for name, request in zip(item['folders'], item['requests']):
                process(root / name, request, inputs, spec, args.revision)
            valid += 1
    for i, requests in enumerate(pairs[valid:], valid + 1):
        item = dict(pair=i, requests=requests, folders=[], status='running')
        attempts.append(item)
        try:
            for j, request in enumerate(requests, 1):
                folder = root / f'{len(attempts):02d}-{j}-{request}'
                print(f'pair {i}/{len(pairs)}', folder, flush=True)
                item['folders'].append(folder.name)
                write(log, history)
                if 'steps' in spec:
                    run_steps(args.build, args.media, folder, request, inputs, Path(spec['steps']),
                              revision=args.revision, qt=args.qt)
                else:
                    plan = dict(spec, requested=request)
                    run(args.build, folder, plan, args.revision, inputs, qt=args.qt, native_dpr=args.native_dpr)
                stats = process(folder, request, inputs, spec, args.revision)
                write(folder / 'metrics.json', stats)
        except Exception as exc:
            item.update(status='failed', reason=repr(exc))
            write(log, history)
            raise
        item.update(status='complete')
        write(log, history)
    review(root)


if __name__ == '__main__':
    parser = arguments()
    parser.add_argument('--mode', choices=('steps', 'switch', 'seek', 'stress', 'stream'), required=True)
    parser.add_argument('--sample', choices=('1080', '4k', 'avc', 'hevc', 'small', 'mixed', 'gop-30', 'gop-90', 'gop-250'),
                        required=True)
    parser.add_argument('--clips', type=Path, required=True)
    parser.add_argument('--original', type=Path, help='540p integration input for the switch case')
    parser.add_argument('--gops', type=Path)
    parser.add_argument('--resume', action='store_true', help='restart the last failed pair in new folders')
    campaign(parser.parse_args())

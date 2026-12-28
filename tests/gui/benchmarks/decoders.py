"""Run one explicit decoder request. Never pool an unavailable or mixed path."""
from pathlib import Path
import json
import subprocess

from decoder_evidence import HW, validate
from trace_runner import Inputs, arguments, run, write

CLIPS = {'1080': ('motion-1080.mp4', 30, 0, 1920, 1080),
         '4k': ('motion-4k.mp4', 30, 0, 3840, 2160),
         'avc': ('avc-60.mp4', 60, 3, 3840, 2160),
         'hevc': ('hevc-60.mp4', 60, 4, 3840, 2160),
         'small': ('switch-a.mp4', 25, 1, 960, 540),
         'sar': ('non-square.mp4', 25, 1, 1280, 540)}


def make_plan(fixtures, clips, mode, sample, requested, original=None):
    if original and mode != 'switch':
        raise ValueError('the 540p original can only be added to the switching study')
    if requested not in ('no', HW):
        raise ValueError('unsupported decoder')
    if mode == 'switch' or (mode == 'stress' and sample != 'small'):
        sample = 'avc'
    if mode in ('reject', 'unsupported', 'change'):
        sample = 'small'
    name, fps, clip, width, height = CLIPS[sample]
    media = [(clips if clip else fixtures) / name]
    plan = dict(scenario='decoder', requested=requested, mode=mode, fps=fps, clip=clip, width=width, height=height)
    if mode == 'stream':
        if sample not in ('1080', '4k', 'avc', 'hevc'):
            raise ValueError('streaming requires one of the motion fixtures')
        plan.update(samples=120 if fps == 60 else 24, warmupMs=2000 if fps == 60 else 1000)
    elif mode == 'seek':
        if sample == '4k':
            frames = [38, 142, 265, 347, 413, 490]
            times = [round(i / 30, 6) for i in frames]
        elif fps == 60:
            source = json.loads(media[0].with_suffix('.json').read_text(encoding='utf-8'))
            keys = source['keys']
            if keys != list(range(0, 2400, 120)) or source['clip'] != clip:
                raise ValueError('unexpected keyframe table')
            frames = [k + delta for k in (keys[1], keys[len(keys) // 2], keys[-1]) for delta in (0, 1)]
            times = [float(source['frames'][n]['best_effort_timestamp_time']) for n in frames]
        else:
            raise ValueError('select a 4K file')
        plan.update(targets=times, frames=frames)
    elif mode in ('switch', 'stress'):
        if mode == 'stress':
            if sample == 'small':
                media = [clips / name for name in ('switch-a.mp4', 'switch-b.mp4')]
            else:
                media = [clips / CLIPS[k][0] for k in ('avc', 'hevc')]
            plan.update(mode='switch', stress=True, clips=[clip, clip+1], order=[0] + [0, 1] * 48)
        else:
            media = [clips / CLIPS[k][0] for k in ('avc', 'hevc', 'small')]
            plan.update(stress=False, clips=[3, 4, 1], order=[0, 1, 1, 2, 0, 2, 1, 0])
            if original:
                media.append(original)
                plan['clips'].append(0)
                plan['order'].extend([3, 1, 3, 0, 3])
    elif mode == 'images':
        media.append(fixtures / 'external.srt')
        plan.update(nonSquare=sample == 'sar')
    elif mode in ('reject', 'unsupported', 'change'):
        if requested != HW:
            raise ValueError('fault injection requires a hardware request')
        plan.update(mode='failure', injection=mode)
        media = [clips / 'switch-a.mp4', clips / 'switch-b.mp4', fixtures / 'audio.m4a',
                 fixtures / 'broken.mkv', fixtures / 'external.srt']
    else:
        raise ValueError('unsupported scenario')
    plan['media'] = [f.resolve(strict=True).as_posix() for f in media]
    return plan


def make_sar(clips):
    # Leave pixels, timing and original marker values intact.
    source, dest = clips / 'switch-a.mp4', clips / 'non-square.mp4'
    command = ['ffmpeg', '-nostdin', '-v', 'error', '-n', '-i', str(source), '-map', '0', '-c', 'copy',
               '-bsf:v', 'h264_metadata=sample_aspect_ratio=4/3', '-aspect', '64:27', str(dest)]
    subprocess.run(command, check=True)
    info = json.loads(subprocess.check_output(['ffprobe', '-v', 'error', '-select_streams', 'v:0', '-show_streams',
                                               '-of', 'json', str(dest)]))['streams'][0]
    if (info['width'], info['height'], info['sample_aspect_ratio']) != (960, 540, '4:3'):
        raise ValueError('incorrect sample aspect ratio')
    write(dest.with_suffix('.json'), dict(command=command, stream=info))


def main():
    parser = arguments()
    parser.add_argument('--clips', type=Path, required=True)
    parser.add_argument('--original', type=Path, help='also alternate with the unmarked 540p integration file')
    parser.add_argument('--sample', choices=CLIPS, default='4k')
    parser.add_argument('--request', choices=('no', HW), required=True)
    parser.add_argument('--mode', choices=('stream', 'seek', 'switch', 'stress', 'images',
                                           'reject', 'unsupported', 'change'), required=True)
    parser.add_argument('--gpu', action='store_true', help='separate GPU diagnostic pass on streams only')
    parser.add_argument('--switch-frames', action='store_true', help='separate first swap checks for --mode switch')
    args = parser.parse_args()
    if args.switch_frames and args.mode != 'switch':
        parser.error('--switch-frames requires --mode switch')
    if args.gpu and args.mode != 'stream':
        parser.error('--gpu requires --mode stream')
    if args.mode == 'images' and args.sample == 'sar' and not (args.clips / 'non-square.mp4').exists():
        make_sar(args.clips)
    plan = make_plan(args.media, args.clips, args.mode, args.sample, args.request, args.original)
    if args.switch_frames:
        plan['switchFrames'] = True
    if args.gpu:
        plan["gpu"] = True
    rows = run(args.build, args.output, plan, args.revision, Inputs(), qt=args.qt, native_dpr=args.native_dpr)
    result = validate(rows)
    write(args.output / 'summary.json', result)
    print(result['path'], args.output / 'summary.json')


if __name__ == '__main__':
    main()

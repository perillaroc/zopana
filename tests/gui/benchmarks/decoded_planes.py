"""Check one constant-rate fixture before display conversion, using FFmpeg's D3D11 download."""
import argparse
from datetime import datetime
from fractions import Fraction
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess

PIXELS = {'yuv420p': 'nv12', 'yuv420p10le': 'p010le'}
ARMS = ('software', 'd3d11va')


def digest(path):
    result = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1 << 20), b''):
            result.update(block)
    return result.hexdigest()


def write(path, data):
    with path.open('x', encoding='utf-8', newline='\n') as stream:
        json.dump(data, stream, ensure_ascii=False, indent=2)
        stream.write('\n')


def read(path):
    return json.loads(path.read_text(encoding='utf-8'))


def parameters(stream):
    width, height = stream['width'], stream['height']
    fmt = stream['pix_fmt']
    count = int(stream['nb_frames'])
    rate = Fraction(stream['avg_frame_rate'])
    if (fmt not in PIXELS or min(width, height, count, rate) <= 0 or width % 2 or height % 2
            or stream['index'] != 0 or Fraction(stream['r_frame_rate']) != rate):
        raise ValueError('expected a constant-rate 4:2:0 video fixture in stream 0')
    return dict(width=width, height=height, count=count, timebase=f'{rate.denominator}/{rate.numerator}', source=fmt,
                format=PIXELS[fmt], bytesPerFrame=width * height * 3 // (2 if fmt == 'yuv420p' else 1))


def table(text, info):
    headers = {'#hash': 'SHA256', '#tb 0': info['timebase'], '#media_type 0': 'video', '#codec_id 0': 'rawvideo',
               '#dimensions 0': f"{info['width']}x{info['height']}"}
    seen = set()
    rows = []
    for line in text.splitlines():
        if not line:
            continue
        if line.startswith('#'):
            key, _, value = line.partition(':')
            if key in headers:
                if key in seen or headers[key] != value.strip():
                    raise ValueError(f'unexpected header {line}')
                seen.add(key)
            continue
        cells = [s.strip() for s in line.split(',')]
        i = len(rows)
        if (seen != headers.keys() or len(cells) != 6 or list(map(int, cells[:5])) != [0, i, i, 1, info['bytesPerFrame']]
                or not re.fullmatch('[a-f0-9]{64}', cells[5])):
            raise ValueError(f'invalid framehash at frame {i}')
        rows.append(cells[5])
    if not rows or len(rows) != info['count']:
        raise ValueError('incomplete or extended frame sequence')
    return rows


def verify_graph(log, info, arm):
    expected = 'd3d11' if arm == 'd3d11va' else info['source']
    graphs = re.findall(r'\[graph [^\]]*input from stream 0:0 [^\]]*\] w:(\d+) h:(\d+) pixfmt:(\w+)', log)
    if arm not in ARMS or graphs != [(str(info['width']), str(info['height']), expected)]:
        raise ValueError(f'unconfirmed {arm} decoder output {graphs}')
    counts = re.findall(r'\b(\d+) frames decoded; (\d+) decode errors;', log)
    if (not re.search(r'\bVideo: rawvideo,[^\n]*\b' + info['format'] + r'\b', log)
            or counts != [(str(info['count']), '0')] or 'Failed setup' in log):
        raise ValueError(f'unconfirmed {arm} pixel format or decode error')


def command(plan, arm, info=None):
    if arm == 'video':
        return [plan['ffprobe'], '-v', 'error', '-select_streams', 'v:0', '-show_streams', '-of', 'json', plan['file']]
    if arm not in ARMS:
        raise ValueError('unsupported decoder')
    hardware = arm == 'd3d11va'
    options = ['-hwaccel', 'd3d11va', '-hwaccel_output_format', 'd3d11'] if hardware else ['-hwaccel', 'none']
    layout = info['format']
    return [plan['ffmpeg'], '-hide_banner', '-nostdin', '-loglevel', 'verbose', '-nostats', '-xerror',
            '-filter_threads', '1', *options, '-noautorotate', '-i', plan['file'], '-map', '0:v:0', '-an', '-sn', '-dn',
            '-vf', ('hwdownload,' if hardware else '') + 'format=' + layout, '-fps_mode', 'passthrough',
            '-c:v', 'rawvideo', '-threads:v', '1', '-pix_fmt', layout, '-f', 'framehash', '-hash', 'sha256', '-']


def output(folder, arm):
    return folder / ('video.json' if arm == 'video' else arm + '.hash')


def collect(folder, plan, arm, info=None):
    path = output(folder, arm)
    log = path.with_suffix('.log')
    args = command(plan, arm, info)
    write(path.with_suffix('.command.json'), dict(time=datetime.now().astimezone().isoformat(), args=args,
                                                  plan=digest(folder / 'plan.json')))
    with path.open('xb') as stream, log.open('xb') as errors:
        trial = subprocess.run(args, stdout=stream, stderr=errors)
    write(path.with_suffix('.result.json'), dict(time=datetime.now().astimezone().isoformat(), exit=trial.returncode,
                                                 stdout=digest(path), stderr=digest(log)))
    trial.check_returncode()


def inspect(folder, plan, arm, info=None):
    path = output(folder, arm)
    log = path.with_suffix('.log')
    record = read(path.with_suffix('.result.json'))
    saved = read(path.with_suffix('.command.json'))
    if (record['exit'] != 0 or saved['plan'] != digest(folder / 'plan.json')
            or saved['args'] != command(plan, arm, info)
            or record['stdout'] != digest(path) or record['stderr'] != digest(log)):
        raise ValueError(f'incomplete or changed {arm} run')
    if arm == 'video':
        stream, = read(path)['streams']
        return parameters(stream)
    verify_graph(log.read_text(encoding='utf-8', errors='replace'), info, arm)
    return table(path.read_text(encoding='utf-8'), info)


def review(folder):
    plan = read(folder / 'plan.json')
    if (sorted(plan['order']) != sorted(ARMS)
            or not all(re.fullmatch('[0-9a-f]{64}', plan[k]) for k in ('sha256', 'ffmpegHash', 'ffprobeHash'))):
        raise ValueError('missing decoder arm or input identity')
    previous = None
    for arm in ('video', *plan['order']):
        path = output(folder, arm)
        start, end = (datetime.fromisoformat(read(path.with_suffix(suffix))['time'])
                      for suffix in ('.command.json', '.result.json'))
        if (start.tzinfo is None or end.tzinfo is None or start >= end
                or (previous is not None and previous > start)):
            raise ValueError(f'out of order {arm} run')
        previous = end
    info = inspect(folder, plan, 'video')
    left, right = [inspect(folder, plan, arm, info) for arm in ARMS]
    changed = [i for i, (a, b) in enumerate(zip(left, right, strict=True)) if a != b]
    return dict(**info, input=plan['sha256'], differences=len(changed), first=changed[:10])


def run(clip, folder, reverse):
    clip = clip.resolve(strict=True)
    folder.mkdir(parents=True)
    plan = dict(file=str(clip), sha256=digest(clip), order=list(reversed(ARMS) if reverse else ARMS))
    for tool in ('ffmpeg', 'ffprobe'):
        exe = shutil.which(tool)
        if not exe:
            raise FileNotFoundError(tool)
        plan[tool] = str(Path(exe).resolve(strict=True))
        plan[tool + 'Hash'] = digest(Path(plan[tool]))
    write(folder / 'plan.json', plan)
    collect(folder, plan, 'video')
    info = inspect(folder, plan, 'video')
    for arm in plan['order']:
        collect(folder, plan, arm, info)
        inspect(folder, plan, arm, info)
    for name, key in [('file', 'sha256'), ('ffmpeg', 'ffmpegHash'), ('ffprobe', 'ffprobeHash')]:
        if digest(Path(plan[name])) != plan[key]:
            raise ValueError(f'changed {name}')
    result = review(folder)
    write(folder / 'summary.json', result)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--clip', type=Path)
    source.add_argument('--review', action='store_true')
    parser.add_argument('--reverse', action='store_true', help='request hardware first')
    args = parser.parse_args()
    if args.review:
        if args.reverse:
            parser.error('--reverse requires --clip')
        report = review(args.folder)
        if report != read(args.folder / 'summary.json'):
            raise ValueError('summary differs from recorded frames')
    else:
        report = run(args.clip, args.folder, args.reverse)
    print(json.dumps(report))
    raise SystemExit(int(bool(report['differences'])))

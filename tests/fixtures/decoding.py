"""Generate opt-in switch and high bitrate fixtures with machine-readable frame numbers."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

# The centre stripe is 20 equal cells, MSB first: sync (10101), clip (3), frame (12).
FILES = ('switch-a', 'switch-b', 'avc-60', 'hevc-60')


def stripe(width, height, clip):
    cell = width // 20
    top = (height - cell) // 2
    filters = ['setparams=range=tv:color_primaries=bt709:color_trc=bt709:colorspace=bt709',
               f'drawbox=0:{top}:iw:{cell}:black:t=fill']
    for bit in range(20):
        if bit >= 12 and not ((0b10101 << 15 | clip << 12) & (1 << bit)):
            continue
        enable = f":enable='bitand(n,{1 << bit})'" if bit < 12 else ''
        filters.append(f'drawbox={(19 - bit) * cell}:{top}:{cell}:{cell}:white:t=fill{enable}')
    return ','.join(filters)


def markers(data, clip, count):
    if len(data) != 20 * count or not 0 < clip < 8 or not 0 < count <= 4096:
        raise ValueError('invalid marker sequence size')
    for i in range(count):
        cells = data[i * 20:(i + 1) * 20]
        number = sum((level >= 192) << (19 - j) for j, level in enumerate(cells))
        if any(63 < level < 192 for level in cells) or number != (0b10101 << 15 | clip << 12 | i):
            raise ValueError(f'clip {clip}, frame {i}: invalid marker {number:020b}')


def generate(folder, name):
    clip = FILES.index(name) + 1
    high = clip >= 3
    hevc = name == 'hevc-60'
    width, height, fps, seconds = (3840, 2160, 60, 40) if high else (960, 540, 25, 12)
    gop, count = fps * 2, fps * seconds
    fmt = 'yuv420p10le' if hevc else 'yuv420p'
    path = folder / f'{name}.mp4'
    command = ['ffmpeg', '-nostdin', '-hide_banner', '-loglevel', 'error', '-n',
               '-f', 'lavfi', '-i', f'testsrc2=size={width}x{height}:rate={fps}:duration={seconds}',
               '-f', 'lavfi', '-i', f'sine=frequency=220:sample_rate=48000:duration={seconds}',
               '-vf', stripe(width, height, clip), '-pix_fmt', fmt, '-colorspace', 'bt709',
               '-color_primaries', 'bt709', '-color_trc', 'bt709', '-color_range', 'tv',
               '-c:v', 'libx265' if hevc else 'libx264', '-preset', 'ultrafast', '-threads', '8',
               '-g', str(gop), '-bf', '2', '-c:a', 'aac', '-b:a', '96k']
    if high:
        command.extend(['-b:v', '80M', '-minrate', '80M', '-maxrate', '80M', '-bufsize', '160M'])
    if hevc:
        command.extend(['-x265-params', 'pools=8:frame-threads=3:open-gop=0:scenecut=0:strict-cbr=1:log-level=error'])
    else:
        command.extend(['-sc_threshold', '0'])
        command.extend(['-x264-params', 'nal-hrd=cbr'] if high else ['-crf', '20'])
    command.append(str(path))
    probe = ['ffprobe', '-v', 'error', '-of', 'json', '-show_streams', str(path)]
    times = ['ffprobe', '-v', 'error', '-of', 'json', '-select_streams', 'v:0',
             '-show_entries', 'frame=pts,best_effort_timestamp_time,key_frame', str(path)]
    decode = ['ffmpeg', '-nostdin', '-v', 'error', '-i', str(path), '-an', '-vf',
              f'crop=iw:4:0:{height // 2 - 2},scale=20:1:flags=neighbor,format=gray',
              '-f', 'rawvideo', '-']
    print(name, flush=True)
    subprocess.run(command, check=True)
    video, audio = json.loads(subprocess.check_output(probe))['streams']
    frames = json.loads(subprocess.check_output(times))['frames']
    keys = [n for n, f in enumerate(frames) if f['key_frame']]
    if (video['codec_name'] != ('hevc' if hevc else 'h264') or video['pix_fmt'] != fmt
            or hevc and video['profile'] != 'Main 10'
            or (video['width'], video['height']) != (width, height)
            or any(video[k] != 'bt709' for k in ('color_space', 'color_transfer', 'color_primaries'))
            or video['color_range'] != 'tv' or video['sample_aspect_ratio'] != '1:1'
            or any(side.get('rotation') for side in video.get('side_data_list', []))
            or audio['codec_name'] != 'aac' or int(audio['sample_rate']) != 48000
            or high and not 72_000_000 <= int(video['bit_rate']) <= 88_000_000
            or len(frames) != count or keys != list(range(0, count, gop))
            or any(abs(float(f['best_effort_timestamp_time']) - i / fps) > 1e-6 for i, f in enumerate(frames))):
        raise ValueError(f'{name}: format, bitrate or timeline mismatch, {video}, keys={keys}')
    data = subprocess.check_output(decode)
    markers(data, clip, count)
    with path.open('rb') as stream:
        digest = hashlib.sha256()
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    record = dict(clip=clip, fps=fps, video=video, audio=audio, frames=frames, keys=keys,
                  sha256=digest.hexdigest(), markers=hashlib.sha256(data).hexdigest(),
                  commands=[command, probe, times, decode])
    (folder / f'{name}.json').write_text(json.dumps(record, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--clips', nargs='+', choices=FILES, default=FILES)
    args = parser.parse_args()
    output = args.directory.resolve()
    output.mkdir(parents=True)
    versions = {tool: subprocess.check_output([tool, '-version'], text=True).splitlines()[0]
                for tool in ('ffmpeg', 'ffprobe')}
    (output / 'versions.json').write_text(json.dumps(versions, indent=2) + '\n', encoding='utf-8')
    for filename in args.clips:
        generate(output, filename)

"""Native 4K rulers, adjacent marked frames and an independent RGBA column oracle."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

import numpy as np
from PIL import Image, ImageDraw, ImageFont


def ruler():
    width, height = 3840, 2160
    centers = [(1920, 1080), (160, 128), (3680, 128), (3680, 2032), (160, 2032)]
    image = Image.new('RGB', (width, height), '#252525')
    draw = ImageDraw.Draw(image)
    for x in range(0, width, 64):
        draw.line((x, 0, x, height - 1), '#626262')
    for y in range(0, height, 64):
        draw.line((0, y, width - 1, y), '#626262')
    for i, (x, y) in enumerate(centers):
        draw.text((x, y - 92), f'{i}   {x}, {y}', font=ImageFont.load_default(), fill='white')
        draw.line((x - 128, y, x + 128, y), 'white')
        draw.line((x, y - 96, x, y + 96), 'white')
        draw.polygon(((x + 132, y), (x + 120, y - 6), (x + 120, y + 6)), '#fd945e')
        for offset in range(-112, 113, 8):
            draw.line((x + offset, y - (16 if offset % 32 == 0 else 8), x + offset, y), 'white')
        for n in range(64):
            color = 'black' if n % 2 else 'white'
            draw.line((x + 8 + n, y + 8, x + 8 + n, y + 71), color)
            draw.line((x - 72, y + 8 + n, x - 9, y + 8 + n), color)
    return image, centers


def marker(number):
    image = Image.new('RGB', (1280, 720))
    draw = ImageDraw.Draw(image)
    for x in range(1280):
        level = 100 + x % 120
        color = (16, level, 38) if number == 25 else (32, 46, level)
        draw.line((x, 0, x, 719), color)
    for x in range(0, 1280, 80):
        draw.line((x, 0, x, 719), '#eeeeee')
    for y in range(0, 720, 80):
        draw.line((0, y, 1279, y), '#eeeeee')
    for x in range(40, 1280, 160):
        for y in range(40, 720, 160):
            draw.text((x, y), f'{"A" if number == 25 else "B"} {number} >',
                      fill='white', font=ImageFont.load_default())
    # Every column differs, even on the static vertical grid.
    draw.rectangle((0, 350, 1279, 369), 'lime' if number == 25 else 'blue')
    draw.line((0, 360, 1279, 360), 'white')
    return image


def compare(a, b, column, actual):
    if not 0 <= column <= a.width or a.size != b.size or a.size != actual.size:
        raise ValueError('incompatible viewport images or column')
    expected = np.array(b.convert('RGBA'))
    expected[:, :column] = np.asarray(a.convert('RGBA'))[:, :column]
    diff = np.abs(expected.astype(np.int16) - np.asarray(actual.convert('RGBA')))
    bad = np.argwhere(diff.any(axis=2))
    return dict(column=column, size=a.size, differentPixels=len(bad), maxChannelError=int(diff.max()),
                firstXY=bad[0][::-1].tolist() if len(bad) else None)


def check_oracle(a, b):
    a, b = [im.crop((0, 0, 1001, 720)) for im in (a, b)]
    split = 501
    good = b.copy()
    good.paste(a.crop((0, 0, split, a.height)))
    line = good.copy()
    ImageDraw.Draw(line).line((split, 0, split, a.height - 1), 'red')
    cases = {'correct': (a, b, split, good), 'offByOne': (a, b, split + 1, good),
             'wrongFrame': (a, b, split, a), 'reversed': (b, a, split, good),
             'overlay': (a, b, split, line)}
    result = {key: compare(*args) for key, args in cases.items()}
    if any(bool(row['differentPixels']) != (key != 'correct') for key, row in result.items()):
        raise ValueError('column oracle failed its positive or negative controls')
    return result


def generate(folder):
    folder.mkdir(parents=True)
    grid, centers = ruler()
    a, b = marker(25), marker(26)
    for name, image in [('ruler', grid), ('a', a), ('b', b)]:
        image.save(folder / (name + '.png'))
    meta = dict(centers=centers, displayRotation=0, oracle=check_oracle(a, b), files={}, commands=[])
    for name, sources in [('ruler', ['ruler']), ('adjacent', ['a', 'b'])]:
        # Concatenate two constant segments at exactly frame 26, with no color conversion.
        path = folder / (name + '.mkv')
        cmd = ['ffmpeg', '-v', 'error', '-nostdin']
        for source in sources:
            cmd += ['-loop', '1', '-framerate', '25', '-t', '1.04', '-i', str(folder / (source + '.png'))]
        if len(sources) == 2:
            cmd += ['-filter_complex', '[0:v][1:v]concat=n=2:v=1:a=0']
        cmd += ['-c:v', 'libx264rgb', '-crf', '0', '-preset', 'ultrafast', '-threads', '2', str(path)]
        meta['commands'].append(cmd)
        subprocess.run(cmd, check=True)
        info = json.loads(subprocess.check_output(['ffprobe', '-v', 'error', '-of', 'json',
            '-show_entries', 'stream=width,height,pix_fmt:frame=best_effort_timestamp_time', str(path)]))
        times = [float(f['best_effort_timestamp_time']) for f in info['frames']]
        if times != [n / 25 for n in range(26 * len(sources))]:
            raise ValueError(f'{name}: unexpected frame times')
        meta[name] = info
        for frame, original in ([(25, a), (26, b)] if name == 'adjacent' else [(0, grid)]):
            decoded = subprocess.check_output(['ffmpeg', '-v', 'error', '-nostdin', '-ss', str(times[frame]),
                                              '-i', str(path), '-frames:v', '1', '-f', 'rawvideo',
                                              '-pix_fmt', 'rgb24', '-'])
            if decoded != original.tobytes():
                raise ValueError(f'{name}: frame {frame} differs from RGB source')
    meta['files'] = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(folder.iterdir())}
    (folder / 'inspection.json').write_text(json.dumps(meta, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    generate(parser.parse_args().directory.resolve())

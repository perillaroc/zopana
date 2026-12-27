"""Check PNG, copy input, optional clipboard and visible window pixels independently."""
import hashlib
import json
from pathlib import Path
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'fixtures'))
from inspection import compare


def verify(folder):
    info = json.loads((folder / 'comparison.json').read_text(encoding='utf-8'))
    width, height, dpr = info['width'], info['height'], info['dpr']
    expected = [0, 1, (width + 2) // 4, (width + 1) // 2, (3 * width + 2) // 4, width - 1, width]
    if [row['column'] for row in info['cases']] != expected:
        raise ValueError('wrong set of columns')
    hashes = {}

    def read(name):
        path = folder / (name + '.png')
        hashes[path.name] = hashlib.sha256(path.read_bytes()).hexdigest()
        image = Image.open(path).convert('RGBA')
        if image.size != (width, height):
            raise ValueError(f'{path}: size {image.size} != {(width, height)}')
        return image

    a, b = read('a'), read('b')
    for im, channel in [(a, 1), (b, 2)]:
        # Each marked frame has a different dominant channel across the full picture.
        mean = np.asarray(im, dtype=float)[:, :, :3].mean(axis=(0, 1))
        if mean[channel] <= max(np.delete(mean, channel)) + 30:
            raise ValueError(f'wrong marker color {mean}')
    rows = {}
    for row in info['cases']:
        k = row['column']
        if row['a'] != 1 or row['b'] != 1.04:
            raise ValueError(f'wrong frames at {k}')
        for suffix in ['input', 'viewport'] + (['clipboard'] if info['clipboard'] else []):
            name = f'{k}-{suffix}'
            rows[name] = compare(a, b, k, read(name))
        # Cover the divider and time label only. Expose the same columns in other cases.
        name = f'{k}-screen'
        screen = read(name)
        x0 = max(0, int(row['handleX'] * dpr) - 2)
        x1 = min(width, int((row['handleX'] + row['handleWidth']) * dpr) + 2)
        y = int((row['noticeBottom'] + 4) * dpr)
        if not x0 <= k <= x1 or y >= height / 2:
            raise ValueError(f'controls misaligned at column {k}')
        for side, box, source in [('left', (0, y, x0, height), a), ('right', (x1, y, width, height), b)]:
            if box[2] > box[0]:
                ref = source.crop(box)
                rows[name + '-' + side] = compare(ref, ref, 0, screen.crop(box))
    result = dict(hashes=hashes, checks=rows)
    (folder / 'pixel-differences.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    for name, row in rows.items():
        if row['differentPixels']:
            raise ValueError(f'{name}: {row}')
    print(f'PASS {len(rows)} pixel comparisons at DPR {dpr}, clipboard={info["clipboard"]}')


if __name__ == '__main__':
    verify(Path(sys.argv[1]))

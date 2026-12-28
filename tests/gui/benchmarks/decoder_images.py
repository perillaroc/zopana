"""Audit RGB output across confirmed decoder paths. Pillow is needed only for this diagnostic."""
import argparse
from pathlib import Path

from decoder_evidence import HW, select, validate
from decoder_steps import read
from trace_runner import Inputs, collect, write


def check_stripe(image, plan, frame, angle, viewport):
    """Read cells in source order. A reversed rotation cannot pass just by swapping dimensions."""
    width, height = image.size
    long_axis = height if angle in (90, 270) else width
    if viewport:
        across = width if angle in (90, 270) else height
        long_axis = min(long_axis, across * plan['width'] / plan['height'])
    number = 0
    for i in range(20):
        offset = (i + .5 - 10) * long_axis / 20
        x, y = {0: (offset, 0), 90: (0, offset), 180: (-offset, 0), 270: (0, -offset)}[angle]
        r, g, b = image.getpixel((int(width / 2 + x), int(height / 2 + y)))
        level = (11 * r + 16 * g + 5 * b) // 32
        if not (level <= 63 or level >= 192):
            raise ValueError(f'ambiguous marker at {angle}°, cell {i}')
        number = (number << 1) + (level >= 192)
    if number != (0b10101 << 15 | plan['clip'] << 12 | frame):
        raise ValueError(f'wrong frame or rotation at {angle}°')
    return number


def compare(software, hardware, output, revision):
    from PIL import Image, ImageChops

    inputs = Inputs()
    reference = read(software / 'plan.json')
    if reference['mode'] != 'images':
        raise ValueError('image evidence required')
    results = []
    for folder, request in ((software, 'no'), (hardware, HW)):
        plan = dict(reference, requested=request)
        if plan != read(folder / 'plan.json'):
            raise ValueError('different procedures')
        rows = collect(folder, plan, revision, inputs)
        info = validate(rows)
        if info['path'] != request:
            raise ValueError('decoder fallback is not a hardware image')
        env = select(rows, 'environment')[0]
        fields = ('qt', 'mpv', 'gpu', 'screen', 'devicePixelRatio', 'refreshHz', 'viewportWidthPx', 'viewportHeightPx')
        for field in fields:
            if inputs.config.setdefault(field, env[field]) != env[field]:
                raise ValueError('different ' + field)
        images = {}
        for item in select(rows, 'image'):
            name = item['name']
            with Image.open(folder / (name + '.png')) as source:
                if source.size != (item['width'], item['height']):
                    raise ValueError('incorrect image dimensions')
                images[name] = (item, source.convert('RGB'))
        if plan['clip']:
            for angle in (0, 90, 180, 270):
                for label in ('view', 'source'):
                    check_stripe(images[f'{label}-{angle}'][1], plan, plan['fps'], angle, label == 'view')
            for label in ('a', 'preview', 'b', 'context-1', 'context-2'):
                check_stripe(images[label][1], plan, plan['fps'] + (label == 'b'), 0, True)
        a, b = (images[k][1] for k in ('a', 'b'))
        restored = images['context-2'][1]
        if a.size != restored.size or ImageChops.difference(a, restored).getbbox():
            raise ValueError('context reconstruction changed the original viewport')
        if a.size != b.size or ImageChops.difference(a, b).getbbox() is None:
            raise ValueError('wrong reference pair')
        for x in (0, a.width, a.width // 3, (a.width + 1) // 2):
            expected = b.copy()
            if x:
                expected.paste(a.crop((0, 0, x, a.height)), (0, 0))
            actual = images['split-' + str(x)][1]
            if actual.size != expected.size or ImageChops.difference(expected, actual).getbbox() is not None:
                raise ValueError('overlay or incorrect split')
        box = ImageChops.difference(b, images['subtitle'][1]).getbbox()
        if not box or box[1] < b.height // 2:
            raise ValueError('no subtitle at the bottom')
        results.append((images, box))
    (first, text), (second, other) = results
    if set(first) != set(second) or text != other:
        raise ValueError('different views or subtitle placement')
    output.mkdir(parents=True)
    summary = {}
    for name, (data, a) in first.items():
        current, b = second[name]
        if a.size != b.size or any(data[k] != current[k] for k in ('position', 'rotation', 'generation', 'picture')):
            raise ValueError('different frame or view in ' + name)
        diff = ImageChops.difference(a, b)
        r, g, blue = diff.split()
        largest = ImageChops.lighter(ImageChops.lighter(r, g), blue)
        histogram = largest.histogram()
        count = a.width * a.height
        changed = count - histogram[0]
        if changed:
            diff.save(output / (name + '-delta.png'))
        summary[name] = dict(size=a.size, pixels=count, changed=changed, fraction=changed / count,
                             overOne=changed - histogram[1], maxChannel=largest.getextrema()[1], region=diff.getbbox())
    write(output / 'comparison.json', dict(images=summary, hashes=inputs.hashes, config=inputs.config, subtitle=text))
    return summary


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('software', type=Path)
    parser.add_argument('hardware', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--revision', required=True)
    args = parser.parse_args()
    images = compare(args.software, args.hardware, args.output, args.revision)
    print(len(images), 'images;', sum(v['changed'] for v in images.values()), 'changed pixels')

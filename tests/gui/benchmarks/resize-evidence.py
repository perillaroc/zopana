"""Measure Zopana chrome in a constant-frame-rate desktop recording of a resize."""

import argparse
import csv
import itertools
from pathlib import Path

import cv2
import numpy as np


def extent(mask):
    # Ignore thin lines in the recording background.
    runs = np.flatnonzero(np.diff(np.r_[False, mask, False])).reshape(-1, 2)
    runs = runs[runs[:, 1] - runs[:, 0] >= 6]
    if not len(runs):
        raise ValueError("No window")
    return int(runs[0, 0]), int(runs[-1, 1])


def edges(gray, scale):
    # Sample both strips away from the cursor and independent of video brightness.
    top, bottom = extent((gray[:, ::8] < 160).mean(axis=1) > .32)
    strips = np.vstack((gray[top + round(20 * scale):top + round(36 * scale):2],
                        gray[bottom - round(67 * scale):bottom - round(30 * scale):2]))
    left, right = extent((strips < 160).mean(axis=0) > .55)
    return left, top, right, bottom


def anchors(rect, scale):
    l, t, r, b = rect
    # Logo, maximize, open file, settings. Each is at a constant distance
    # from its own corner while the controls remain in the wide layout.
    return [(l + round(54 * scale), t + round(19 * scale)),
            (r - round(66 * scale), t + round(19 * scale)),
            (l + round(170 * scale), b - round(22 * scale)),
            (r - round(64 * scale), b - round(22 * scale))]


def locate(gray, x, y, patch):
    h, w = patch.shape
    x, y = x - w // 2, y - h // 2
    l, t = max(0, x - 60), max(0, y - 60)
    area = gray[t:y + h + 60, l:x + w + 60]
    matches = cv2.matchTemplate(area, patch, cv2.TM_CCOEFF_NORMED)
    _, score, _, (u, v) = cv2.minMaxLoc(matches)
    return l + u - x, t + v - y, score


def measure(clip, scale, output, edge):
    if clip.resolve() == output.resolve() or scale <= 0:
        raise ValueError("Specify a separate CSV and a positive scale")
    cap = cv2.VideoCapture(str(clip))
    fps = cap.get(cv2.CAP_PROP_FPS)
    if not cap.isOpened() or fps <= 0:
        raise ValueError(f"Cannot read {clip}")
    patches = []
    frame = 0
    with output.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.writer(stream)
        names = [corner + field for corner in ("tl", "tr", "bl", "br") for field in ("X", "Y", "Score")]
        writer.writerow(["frame", "seconds", "left", "top", "right", "bottom", *names, "error"])
        for frame in itertools.count():
            ok, image = cap.read()
            if not ok:
                break
            gray = cv2.cvtColor(image, cv2.COLOR_BGR2GRAY)
            stamp = [frame, round(frame / fps, 6)]
            try:
                rect = edges(gray, scale)
            except ValueError:
                if not patches:
                    raise
                writer.writerow(stamp)
                continue
            if not patches:
                original = rect
                radius = round(10 * scale)
                patches = [gray[y - radius:y + radius, x - radius:x + radius].copy()
                           for x, y in anchors(rect, scale)]
                if any(patch.std() < 5 for patch in patches):
                    raise ValueError("Check the initial frame and the effective display scale")
            points = anchors(rect, scale)
            offsets = [locate(gray, x, y, patch) for (x, y), patch in zip(points, patches)]
            fields = [v for dx, dy, score in offsets for v in (dx, dy, round(score, 4))]
            # Never report a failed match as zero displacement.
            error = max(max(abs(dx), abs(dy)) for dx, dy, _ in offsets)
            if edge:
                # An entire edge can move with the old image while expanding.
                # Measure the stationary sides against the initial frame too.
                expected = [v if side in edge else start for side, v, start in zip("ltrb", rect, original)]
                for (x, y), (dx, dy, _), (a, b) in zip(points, offsets, anchors(expected, scale)):
                    error = max(error, abs(x - a), abs(y - b), abs(x + dx - a), abs(y + dy - b))
            valid = all(score >= .85 for _, _, score in offsets)
            writer.writerow([*stamp, *rect, *fields, error if valid else None])
    cap.release()
    if not frame:
        raise ValueError(f"No frames in {clip}")
    return fps


def summarize(path, fps, start, end):
    with path.open(encoding="utf-8") as stream:
        rows = [row for row in csv.DictReader(stream) if start <= float(row["seconds"]) < end]
    errors = [int(row["error"]) if row["error"] else None for row in rows]
    valid = np.array([e for e in errors if e is not None])
    if not valid.size:
        raise ValueError("No usable frames in interval")
    runs = itertools.groupby(e is not None and e > 2 for e in errors)
    longest = max((len(list(group)) for bad, group in runs if bad), default=0)
    # A stationary window also has zero drift. Check that the visible size
    # changed, and never count a missing rectangle as an extra held frame.
    sizes = [(int(r["right"]) - int(r["left"]), int(r["bottom"]) - int(r["top"]))
             if r["left"] else None for r in rows]
    changes = sum(a != b for a, b in zip(sizes, sizes[1:]) if a and b)
    held = max((len(list(group)) for size, group in itertools.groupby(sizes) if size), default=0)
    print(f"valid={len(valid)}/{len(rows)} p95={np.percentile(valid, 95):.1f}px "
          f"peak={max(valid)}px over2={100 * np.mean(valid > 2):.1f}% over4={np.sum(valid > 4)} "
          f"longest={1000 * longest / fps:.1f}ms changes={changes} longestHold={1000 * held / fps:.1f}ms")
    if not changes:
        print("No visible size changes. This interval cannot establish resize stability.")
    if len(valid) != len(rows):
        print("Review unmatched frames for clipping, occlusion or flashing.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("clip", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--scale", required=True, type=float, help="recorded pixels per DIP")
    parser.add_argument("--edge", choices=["l", "r", "t", "b", "tl", "tr", "bl", "br"],
                        help="also compare fixed sides to frame zero for a single gesture")
    parser.add_argument("--start", type=float, default=0)
    parser.add_argument("--end", type=float, default=float("inf"))
    args = parser.parse_args()
    fps = measure(args.clip, args.scale, args.output, args.edge)
    summarize(args.output, fps, args.start, args.end)

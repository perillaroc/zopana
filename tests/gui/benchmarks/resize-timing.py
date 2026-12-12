"""Summarize complete resize gestures from zopana_resize_trace CSV files."""

import argparse
import csv
import statistics
import sys
from pathlib import Path


def delta(values):
    if len(values) == 2 and values[1] >= values[0]:
        return values[1] - values[0]
    return None


def gestures(rows):
    active = False
    size = None
    for row in rows:
        event, us = row["event"], int(row["us"])
        if event == "position":
            new_size = int(row["width"]), int(row["height"])
            if size == new_size:
                continue
            size = new_size
        if event == "enter":
            if active:
                raise ValueError("Missing exit before the next gesture")
            active = True
            start = us
            sizing = False
            changed = pending = None
            intervals, swaps = [], []
            counts = {"frame-drop-count": [], "decoder-frame-drop-count": []}
        elif not active:
            continue
        elif event == "sizing":
            sizing = True
        elif event in counts:
            counts[event].append(int(row["result"]))
        elif sizing and event == "position":
            if changed is not None:
                intervals.append((us - changed) / 1000)
            changed = pending = us
        elif event == "swap" and pending is not None:
            # Only pair the last change before a swap. Report sample counts
            # separately so coalesced or unfinished resizes remain visible.
            swaps.append((us - pending) / 1000)
            pending = None
        elif event == "exit":
            active = False
            if sizing:
                p95 = (statistics.quantiles(swaps, n=100, method="inclusive")[94]
                       if len(swaps) > 1 else next(iter(swaps), None))
                yield (round((us - start) / 1e6, 3), len(intervals) + int(changed is not None),
                       len(swaps), round(p95, 2) if p95 is not None else None, max(intervals, default=None),
                       delta(counts["frame-drop-count"]), delta(counts["decoder-frame-drop-count"]))
    if active:
        raise ValueError("Incomplete gesture at end of trace")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", nargs="+", type=Path)
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["trace", "gesture", "seconds", "changes", "pairedSwaps", "firstSwapP95Ms",
                     "maxChangeIntervalMs", "frameDrops", "decoderDrops"])
    for path in parser.parse_args().trace:
        with path.open(encoding="utf-8-sig", newline="") as source:
            for number, summary in enumerate(gestures(csv.DictReader(source)), 1):
                writer.writerow([path, number, *summary])

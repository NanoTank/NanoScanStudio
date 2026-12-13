#!/usr/bin/env python3
"""Screen for narrow bright gaps corroborated by two finer paper scans."""

import argparse
import json
from pathlib import Path
import resource
import time

import numpy as np

from analyze import MARGIN, crop, downsample, estimate_shift, normalized, read_ppm


STRONG = 0.10
WEAK = 0.04


def section(patch, row, coords, factor, dx, dy):
    xs = (coords + dx + 0.5) * factor - 0.5
    strips = []
    for delta in (-0.5, 0, 0.5):
        y = (row + dy + delta + 0.5) * factor - 0.5
        top = int(y)
        fraction = y - top
        line = patch[top] * (1 - fraction) + patch[top + 1] * fraction
        strips.append(np.interp(xs, np.arange(len(line)), line))
    return np.mean(strips, axis=0)


def gap_prominence(line, peak, left, right):
    # Allow half a 600-dpi sample for residual position differences.
    center = line[peak - 2:peak + 3].max()
    flank = max(line[left - 2:left + 3].min(), line[right - 2:right + 3].min())
    return max(0.0, center - flank)


def count_gaps(coarse, middle, fine, offsets):
    height, width = coarse.shape
    coords = np.arange(MARGIN, width - MARGIN, 0.25)
    if len(coords) < 40:
        raise ValueError("Use patches of at least 64 × 64 px")
    confirmed = []
    eligible = 0
    for row in range(MARGIN, height - MARGIN, 8):
        a = section(coarse, row, coords, 1, 0, 0)
        b = section(middle, row, coords, 2, *offsets[0])
        c = section(fine, row, coords, 4, *offsets[1])
        peaks = np.flatnonzero((b[1:-1] > b[:-2]) & (b[1:-1] >= b[2:])) + 1
        end_of_gap = 0
        for peak in peaks:
            if peak < max(16, end_of_gap) or peak + 16 >= len(coords):
                continue
            left = peak - 14 + b[peak - 14:peak - 3].argmin()
            right = peak + 4 + b[peak + 4:peak + 15].argmin()
            prominence = b[peak] - max(b[left], b[right])
            if prominence < STRONG:
                continue
            eligible += 1
            end_of_gap = right
            # Use the same flanks in the separately registered fine capture.
            low_prominence = gap_prominence(a, peak, left, right)
            high_prominence = gap_prominence(c, peak, left, right)
            if low_prominence <= WEAK and high_prominence >= STRONG:
                confirmed.append([float(low_prominence), float(prominence), float(high_prominence)])
    summary = {"eligible_middle": eligible, "corroborated_above_coarse": len(confirmed)}
    if confirmed:
        summary["median_prominence_coarse_middle_fine"] = np.median(confirmed, axis=0).tolist()
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("coarse", type=Path)
    parser.add_argument("middle", type=Path, help="Twice the DPI of coarse")
    parser.add_argument("fine", type=Path, help="Four times the DPI of coarse")
    parser.add_argument("--patch", action="append", nargs=4, type=int, required=True)
    args = parser.parse_args()
    start = time.perf_counter()
    try:
        a, b, c = [read_ppm(path)[0] for path in (args.coarse, args.middle, args.fine)]
        b_reduced, c_reduced = downsample(b, 2), downsample(c, 4)
        report = []
        for box in args.patch:
            reference = normalized(crop(a, box))
            shifts = [estimate_shift(reference, crop(reduced, box))
                      for reduced in (b_reduced, c_reduced)]
            patch = {"box": box, "registrations": shifts}
            report.append(patch)
            if not all(shift["usable"] for shift in shifts):
                continue
            scans = [reference.mean(axis=2)]
            for pixels, factor in ((b, 2), (c, 4)):
                scans.append(normalized(crop(pixels, [value * factor for value in box])).mean(axis=2))
            offsets = [shift["dx_dy"] for shift in shifts]
            patch["x"] = count_gaps(*scans, offsets)
            patch["y"] = count_gaps(*(scan.T for scan in scans), [pair[::-1] for pair in offsets])
    except (OSError, ValueError) as error:
        raise SystemExit(str(error) if isinstance(error, ValueError)
                         else f"Local file operation failed ({type(error).__name__})") from None
    result = {"patches": report, "analysis_seconds": time.perf_counter() - start,
              "peak_rss_kib": resource.getrusage(resource.RUSAGE_SELF).ru_maxrss}
    print(json.dumps(result, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()

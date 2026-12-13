#!/usr/bin/env python3
"""Compare matched natural edge profiles on the original and common grids."""

import argparse
import json
import math
from pathlib import Path
import resource
import time

import numpy as np

from analyze import MARGIN, crop, downsample, estimate_shift, normalized, read_ppm


PROFILE_RADIUS = 5


def crossing(x, y, level):
    indices = np.flatnonzero((y[:-1] < level) & (y[1:] >= level))
    if len(indices) != 1:
        return None
    i = indices[0]
    return x[i] + (x[i + 1] - x[i]) * (level - y[i]) / (y[i + 1] - y[i])


def profile(line, center, factor, direction):
    lo = math.ceil(center - PROFILE_RADIUS * factor)
    hi = math.floor(center + PROFILE_RADIUS * factor)
    x = (np.arange(lo, hi + 1) - center) / factor
    values = line[lo:hi + 1]
    low = np.median(values[x <= -3])
    high = np.median(values[x >= 3])
    contrast = high - low
    if contrast * direction < 0.15:
        return None
    y = (values - low) / contrast
    if np.maximum(-np.diff(y), 0).sum() > 0.25:
        return None
    left, middle, right = (crossing(x, y, level) for level in (0.1, 0.5, 0.9))
    if left is None or middle is None or right is None or abs(middle) > 2:
        return None
    overshoot = max(0, -float(y.min()), float(y.max()) - 1)
    return np.array([right - left, middle, abs(contrast), overshoot])


def measure_axis(reference, reduced, original, factor, dx, dy):
    """Use rows as profiles. Call with transposed patches for the other axis."""
    measurements = []
    eligible = 0
    height, width = reference.shape
    for row in range(MARGIN + PROFILE_RADIUS, height - MARGIN - PROFILE_RADIUS, 8):
        line = reference[row]
        slopes = np.diff(line)
        positions = np.flatnonzero(abs(slopes) >= 0.06)
        previous = -2 * PROFILE_RADIUS
        for column in positions:
            if not MARGIN + PROFILE_RADIUS <= column < width - MARGIN - PROFILE_RADIUS:
                continue
            if column - previous < 2 * PROFILE_RADIUS:
                continue
            if abs(slopes[column]) < abs(slopes[column - 2:column + 3]).max():
                continue
            sign = np.sign(slopes[column])
            if np.any(np.diff(reference[row - 1:row + 2, column:column + 2], axis=1)
                      * sign < 0.025):
                continue
            center = column + 0.5
            baseline = profile(line, center, 1, sign)
            if baseline is None:
                continue
            eligible += 1
            previous = column
            reduced_row = round(row + dy)
            original_row = round((row + dy + 0.5) * factor - 0.5)
            original_center = (center + dx + 0.5) * factor - 0.5
            common = profile(reduced[reduced_row], center + dx, 1, sign)
            native = profile(original[original_row], original_center, factor, sign)
            if common is not None and native is not None:
                measurements.append((baseline, native, common))
    return eligible, measurements


def summarize(samples, dpi):
    if not samples:
        return {"matched": 0}
    values = np.array(samples)
    median = np.median(values, axis=0)
    return {"matched": len(values),
            "median_width_um": (median[:, 0] * 25400 / dpi).tolist(),
            "median_code_contrast": median[:, 2].tolist(),
            "median_overshoot_fraction": median[:, 3].tolist(),
            "fraction_narrower_native": float(np.mean(values[:, 1, 0] < values[:, 0, 0])),
            "fraction_narrower_common": float(np.mean(values[:, 2, 0] < values[:, 0, 0]))}


def measure(reference, moving, factor, boxes, dpi, origin_offset):
    reduced = downsample(moving, factor)
    patches = []
    counts = {"x": 0, "y": 0}
    measured = {"x": [], "y": []}
    for box in boxes:
        x, y, width, height = box
        moving_box = (x + origin_offset[0], y + origin_offset[1], width, height)
        a = normalized(crop(reference, box))
        b = crop(reduced, moving_box)
        if factor == 1:
            b = normalized(b)
        registration = estimate_shift(a, b)
        patch = {"box": box, "moving_box": moving_box, "registration": registration}
        patches.append(patch)
        if not registration["usable"]:
            continue
        native_box = [coordinate * factor for coordinate in moving_box]
        native = normalized(crop(moving, native_box)).mean(axis=2)
        dx, dy = registration["dx_dy"]
        a, b = a.mean(axis=2), b.mean(axis=2)
        for axis, inputs in (("x", (a, b, native, factor, dx, dy)),
                             ("y", (a.T, b.T, native.T, factor, dy, dx))):
            eligible, samples = measure_axis(*inputs)
            counts[axis] += eligible
            measured[axis].extend(samples)
            patch[axis] = summarize(samples, dpi) | {"eligible_reference": eligible}
    return {"series": ["reference", "moving_native", "moving_reduced"],
            "factor": factor, "reference_dpi": dpi, "moving_origin_offset": origin_offset,
            "patches": patches,
            "combined": {axis: summarize(measured[axis], dpi)
                         | {"eligible_reference": counts[axis]} for axis in counts}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("moving", type=Path)
    parser.add_argument("--factor", type=int, choices=(1, 2, 4), required=True)
    parser.add_argument("--dpi", type=int, required=True, help="Verified reference DPI")
    parser.add_argument("--origin-offset", nargs=2, type=int, default=(0, 0),
                        help="Integer shift to the matching moving patch after downsampling")
    parser.add_argument("--patch", action="append", nargs=4, type=int, required=True)
    args = parser.parse_args()
    if args.dpi <= 0:
        parser.error("Use a positive reference DPI")
    start = time.perf_counter()
    try:
        reference, _ = read_ppm(args.reference)
        moving, _ = read_ppm(args.moving)
        report = measure(reference, moving, args.factor, args.patch, args.dpi, args.origin_offset)
    except (OSError, ValueError) as error:
        raise SystemExit(str(error) if isinstance(error, ValueError)
                         else f"Local file operation failed ({type(error).__name__})") from None
    report["analysis_seconds"] = time.perf_counter() - start
    report["peak_rss_kib"] = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
    print(json.dumps(report, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()

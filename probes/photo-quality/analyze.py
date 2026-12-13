#!/usr/bin/env python3
"""Local measurements on unmodified P6 RGB scans from scanimage."""

import argparse
from itertools import combinations
import json
import math
import os
from pathlib import Path
import resource
import time

import numpy as np
from PIL import Image, __version__ as pillow_version


MAX_SHIFT = 12
MARGIN = MAX_SHIFT + 3


def header_token(stream):
    char = stream.read(1)
    while char and (char.isspace() or char == b"#"):
        if char == b"#":
            stream.readline(4096)
        char = stream.read(1)
    token = bytearray()
    while char and not char.isspace():
        token.extend(char)
        if len(token) > 32:
            raise ValueError("Invalid PPM header")
        char = stream.read(1)
    if not token or not char:
        raise ValueError("Incomplete PPM header")
    if char == b"\r" and stream.peek(1)[:1] == b"\n":
        stream.read(1)
    return bytes(token)


def read_ppm(path):
    with path.open("rb") as stream:
        if header_token(stream) != b"P6":
            raise ValueError("Expected binary P6 RGB from scanimage")
        width, height, maximum = (int(header_token(stream)) for _ in range(3))
        if width <= 0 or height <= 0 or maximum not in (255, 65535):
            raise ValueError("Expected positive dimensions and 8- or 16-bit RGB")
        dtype = np.dtype("u1" if maximum == 255 else ">u2")
        offset = stream.tell()
        file_bytes = os.fstat(stream.fileno()).st_size
        if file_bytes - offset != width * height * 3 * dtype.itemsize:
            raise ValueError("PPM raster length differs from its header")
        pixels = np.memmap(stream, dtype=dtype, mode="r", offset=offset,
                           shape=(height, width, 3))
    return pixels, file_bytes


def crop(pixels, box):
    x, y, width, height = box
    if (min(x, y) < 0 or min(width, height) <= 0
            or x + width > pixels.shape[1] or y + height > pixels.shape[0]):
        raise ValueError("Patch is outside the raster")
    return pixels[y:y + height, x:x + width]


def normalized(pixels):
    return pixels.astype(np.float32) / np.iinfo(pixels.dtype).max


def histogram(pixels):
    maximum = np.iinfo(pixels.dtype).max
    levels = np.arange(maximum + 1)
    channels = {}
    for channel, index in zip("RGB", range(3)):
        counts = np.zeros(maximum + 1, dtype=np.int64)
        for start in range(0, pixels.shape[0], 128):
            rows = pixels[start:start + 128, :, index]
            counts += np.bincount(rows.ravel(), minlength=maximum + 1)
        total = int(counts.sum())
        cumulative = np.cumsum(counts)
        values = np.flatnonzero(counts)
        channels[channel] = {
            "min_max": [int(values[0]), int(values[-1])],
            "p01_p50_p99": [int(np.searchsorted(cumulative, math.ceil(p * total)))
                             for p in (0.01, 0.50, 0.99)],
            "endpoints": [int(counts[0]), int(counts[-1])],
            "distinct_codes": len(values),
            "histogram_256": counts.reshape(256, -1).sum(axis=1).tolist(),
        }
        if maximum == 65535:
            channels[channel]["fraction_on_8bit_grids"] = {
                str(step): float(counts[levels % step == 0].sum() / total)
                for step in (256, 257)
            }
    return channels


def metadata(pixels, file_bytes):
    height, width, channels = pixels.shape
    return {"width": width, "height": height, "channels": channels,
            "bits_per_channel": pixels.dtype.itemsize * 8, "file_bytes": file_bytes}


def inspect(args):
    pixels, file_bytes = read_ppm(args.scan)
    report = metadata(pixels, file_bytes)
    report["channels_rgb"] = histogram(pixels)
    report["patches"] = [{"box": box, "channels_rgb": histogram(crop(pixels, box))}
                         for box in args.patch]
    return report


def spectrum(pixels):
    intensity = pixels.mean(axis=2)
    height, width = intensity.shape
    window = np.hanning(height)[:, None] * np.hanning(width)
    return np.fft.rfft2((intensity - intensity.mean()) * window)


def estimate_shift(reference, moving):
    """Return the moving-image coordinates relative to the reference."""
    if min(reference.shape[:2]) < 64 or moving.shape != reference.shape:
        raise ValueError("Use matching registration patches of at least 64 × 64 px")
    cross = spectrum(moving) * spectrum(reference).conj()
    magnitude = np.abs(cross)
    weight = magnitude > (magnitude.max() * 1e-5)
    cross = np.divide(cross, magnitude, out=np.zeros_like(cross), where=weight)
    peak_map = np.fft.fftshift(np.fft.irfft2(cross, s=reference.shape[:2], axes=(0, 1)))
    y, x = np.unravel_index(peak_map.argmax(), peak_map.shape)
    height, width = peak_map.shape
    dx, dy = int(x) - width // 2, int(y) - height // 2
    peak = float(peak_map[y, x])
    in_range = peak > 0 and max(abs(dx), abs(dy)) < MAX_SHIFT
    if in_range:
        neighbors = ((peak_map[y, x - 1], peak_map[y, x + 1]),
                     (peak_map[y - 1, x], peak_map[y + 1, x]))
    peak_map[max(0, y - 2):y + 3, max(0, x - 2):x + 3] = 0
    second = float(peak_map.max())
    ratio = peak / second if second > 0 else None
    if not in_range:
        return {"integer_dx_dy": [dx, dy], "peak_ratio": ratio, "usable": False}

    subpixel = []
    for left, right in neighbors:
        curvature = 2 * (left - 2 * peak + right)
        subpixel.append(float((left - right) / curvature) if curvature < 0 else 0.0)
    return {"dx_dy": [dx + subpixel[0], dy + subpixel[1]],
            "peak_ratio": ratio, "usable": ratio is None or ratio >= 1.2}


def interior(pixels):
    return pixels[MARGIN:-MARGIN, MARGIN:-MARGIN]


def aligned(pixels, shift):
    dx, dy = shift
    width = pixels.shape[1] - 2 * MARGIN
    height = pixels.shape[0] - 2 * MARGIN
    return np.stack([
        np.asarray(Image.fromarray(channel).transform(
            (width, height), Image.Transform.AFFINE,
            (1, 0, MARGIN + dx, 0, 1, MARGIN + dy), Image.Resampling.BICUBIC))
        for channel in pixels.transpose(2, 0, 1)
    ], axis=2)


def downsample(pixels, factor):
    if factor == 1:
        return pixels
    height, width, _ = pixels.shape
    size = (width // factor, height // factor)
    if min(size) <= 0:
        raise ValueError("Raster too small for downsampling")
    box = (0, 0, size[0] * factor, size[1] * factor)
    output = np.empty((size[1], size[0], 3), dtype=np.float32)
    for index in range(3):
        channel = pixels[:box[3], :box[2], index].astype(np.float32)
        filtered = Image.fromarray(channel).resize(size, Image.Resampling.LANCZOS)
        output[:, :, index] = np.asarray(filtered) / np.iinfo(pixels.dtype).max
    return output


def rms(a, b):
    return np.sqrt(np.mean(np.square(a - b), axis=(0, 1), dtype=np.float64)).tolist()


def write_patch(directory, name, pixels):
    if directory is None:
        return
    height, width, _ = pixels.shape
    samples = np.rint(np.clip(pixels, 0, 1) * 65535).astype(">u2")
    with (directory / (name + ".ppm")).open("xb") as stream:
        stream.write(f"P6\n{width} {height}\n65535\n".encode("ascii"))
        samples.tofile(stream)


def compare(args):
    reference, reference_bytes = read_ppm(args.reference)
    moving, moving_bytes = read_ppm(args.moving)
    candidate = downsample(moving, args.factor)
    patches = []
    dx, dy = args.origin_offset
    for index, box in enumerate(args.patch, 1):
        x, y, width, height = box
        moving_box = (x + dx, y + dy, width, height)
        a = normalized(crop(reference, box))
        b = crop(candidate, moving_box)
        if args.factor == 1:
            b = normalized(b)
        shift = estimate_shift(a, b)
        a, raw = interior(a), interior(b)
        patch = {"box": box, "moving_box": moving_box, "shift": shift,
                 "raw_rmse_rgb": rms(a, raw)}
        write_patch(args.output_dir, f"{index}-reference", a)
        write_patch(args.output_dir, f"{index}-candidate-raw", raw)
        if shift["usable"]:
            registered = aligned(b, shift["dx_dy"])
            patch["aligned_rmse_rgb"] = rms(a, registered)
            write_patch(args.output_dir, f"{index}-candidate-aligned", registered)
        patches.append(patch)
    return {"reference": metadata(reference, reference_bytes),
            "moving": metadata(moving, moving_bytes), "lanczos_factor": args.factor,
            "moving_origin_offset": args.origin_offset,
            "candidate_width_height": list(candidate.shape[1::-1]), "patches": patches}


def repeat_metrics(reference, samples):
    differences = [a - b for a, b in combinations(samples, 2)]
    pair_sd = np.array([diff.std(axis=(0, 1), dtype=np.float64) for diff in differences])
    mean = np.mean(samples, axis=0)
    return mean, {
        "pair_difference_mean_rgb": [diff.mean(axis=(0, 1), dtype=np.float64).tolist()
                                     for diff in differences],
        "pair_difference_sd_rgb": pair_sd.tolist(),
        "single_noise_estimate_rgb": np.sqrt(np.mean(pair_sd ** 2, axis=0) / 2).tolist(),
        "single_to_holdout_rmse_rgb": [rms(reference, sample) for sample in samples],
        "average_to_holdout_rmse_rgb": rms(reference, mean),
    }


def repeat(args):
    identities = [path.stat() for path in (args.reference, *args.scans)]
    if len({(info.st_dev, info.st_ino) for info in identities}) != 4:
        raise ValueError("Provide four separately captured files")
    reference, reference_bytes = read_ppm(args.reference)
    scans = [read_ppm(path) for path in args.scans]
    if any((scan.shape, scan.dtype) != (reference.shape, reference.dtype) for scan, _ in scans):
        raise ValueError("Repeat scans must have the same dimensions and bit depth")

    registrations = []
    for box in args.detail:
        a = normalized(crop(reference, box))
        estimates = [estimate_shift(a, normalized(crop(scan, box))) for scan, _ in scans]
        registrations.append({"box": box, "shifts": estimates})
    shifts = registrations[0]["shifts"]
    # Require consistent translations on at least two separated detail patches.
    stable = all(shift["usable"] for group in registrations for shift in group["shifts"])
    if stable:
        offsets = np.array([[s["dx_dy"] for s in group["shifts"]] for group in registrations])
        stable = bool(np.max(np.ptp(offsets, axis=0)) <= 0.25)
    patches = []
    for label, boxes in (("detail", args.detail), ("flat", args.flat)):
        for index, box in enumerate(boxes, 1):
            a = interior(normalized(crop(reference, box)))
            samples = [normalized(crop(scan, box)) for scan, _ in scans]
            mean, raw = repeat_metrics(a, [interior(sample) for sample in samples])
            patch = {"kind": label, "box": box, "unaligned": raw}
            prefix = f"{label}-{index}"
            write_patch(args.output_dir, f"{prefix}-reference", a)
            write_patch(args.output_dir, f"{prefix}-average-raw", mean)
            if stable:
                registered = [aligned(sample, shift["dx_dy"])
                              for sample, shift in zip(samples, shifts)]
                mean, patch["aligned"] = repeat_metrics(a, registered)
                write_patch(args.output_dir, f"{prefix}-average-aligned", mean)
            patches.append(patch)
    return {"reference": metadata(reference, reference_bytes),
            "repeats": [metadata(scan, size) for scan, size in scans],
            "registration": registrations, "translation_consistent": stable, "patches": patches}


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    data = commands.add_parser("inspect", help="Report dimensions, bit depth and RGB histograms")
    data.add_argument("scan", type=Path)
    data.add_argument("--patch", action="append", nargs=4, type=int, default=[])
    data.set_defaults(run=inspect)
    comparison = commands.add_parser("compare", help="Compare selected patches on a common grid")
    comparison.add_argument("reference", type=Path)
    comparison.add_argument("moving", type=Path)
    comparison.add_argument("--factor", type=int, choices=(1, 2, 4), default=1)
    comparison.add_argument("--origin-offset", nargs=2, type=int, default=(0, 0),
                            help="Integer shift to the matching moving patch after downsampling")
    comparison.add_argument("--patch", action="append", nargs=4, type=int, required=True)
    comparison.set_defaults(run=compare)
    repeats = commands.add_parser("repeat", help="Evaluate three repeats against a separate capture")
    repeats.add_argument("reference", type=Path)
    repeats.add_argument("scans", type=Path, nargs=3)
    repeats.add_argument("--detail", action="append", nargs=4, type=int, required=True)
    repeats.add_argument("--flat", action="append", nargs=4, type=int, required=True)
    repeats.set_defaults(run=repeat)
    for subparser in (comparison, repeats):
        subparser.add_argument("--output-dir", type=Path, help="New directory for local PPM patches")
    args = parser.parse_args()
    if args.command == "repeat" and len({tuple(box) for box in args.detail}) < 2:
        parser.error("Provide at least two separated detail patches")
    if args.command != "inspect":
        boxes = args.patch if args.command == "compare" else args.detail + args.flat
        if any(min(box[2:]) < 64 for box in boxes):
            parser.error("Use patches of at least 64 × 64 px for compare and repeat")
    return args


def main():
    args = parse_args()
    output_dir = getattr(args, "output_dir", None)
    start = time.perf_counter()
    try:
        if output_dir is not None:
            output_dir.mkdir(mode=0o700)
        report = args.run(args)
    except (OSError, ValueError) as error:
        raise SystemExit(str(error) if isinstance(error, ValueError)
                         else f"Local file operation failed ({type(error).__name__})") from None
    report["analysis_seconds"] = time.perf_counter() - start
    report["peak_rss_kib"] = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
    report["versions"] = {"numpy": np.__version__, "pillow": pillow_version}
    print(json.dumps(report, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()

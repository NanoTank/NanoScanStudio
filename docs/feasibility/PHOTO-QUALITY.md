# Phase 0.5 — Experimental photo quality

The protocol and local probes are ready for a reflective paper photograph.
Physical capture and evaluation are pending. The
[research requirements](../REQUIREMENTS.md#research-and-exclusions) govern
the decision to adopt each technique.

## Specimen and capture plan

Choose a flat, detailed paper print. Use a roughly 50 × 50 mm area containing
fine subject detail, edges in both directions, and smooth areas across the
tonal range. Leave a small margin around the features used for comparison.
Note whether the print shows a visible raster or surface texture.

1. Align the photograph with the platen and record the scanner-relative
   rectangle privately. Keep the platen, backing, orientation, positioning,
   cover and warm-up conditions constant. Keep the original in place when
   switching routes. Record acquisition order and any automatic device
   calibration or delay that can be observed.
2. Select the flatbed and color mode. Turn off automatic sharpening, noise
   reduction, contrast, levels, exposure, color correction, descreening and
   other enhancements where controls permit. Preserve fixed exposure,
   brightness, contrast and gamma settings across runs. Record the state of
   inaccessible or undocumented controls as unknown. Use the same highest
   *shared* delivered depth for controlled comparisons. Separately record
   any higher-depth capability and its effect on available settings.
3. Use route A for the primary series. The nominal pixel sizes for exactly
   50 × 50 mm are about 1181², 2362² and 4724² pixels. Read back the source,
   mode, axes, DPI, depth and all four geometry edges after configuring the
   job, following the [geometry probe](SCANNER-GEOMETRY.md). A driver can
   round settings or lack independent axis controls. Record requested and
   effective values and restrict comparisons to verified common coverage.
4. Compare the two previously identified SANE routes to the same hardware.
   Start with one capture via B at the shared setting nearest 1200 dpi.
   Use the existing A capture if its effective settings match. If B has no
   equivalent setting, document the mismatch and limit any comparison to a
   labeled end-to-end route comparison. Match encoding where known and
   report unknown processing and compression. [Previous route checks](SANE-VS-KSANECORE.md)

| Route | Request | Captures | Purpose |
| --- | --- | ---: | --- |
| A | 600 dpi | 1 | Detail and raster baseline |
| A | 1200 dpi | 1 + 3 | Native 1200-dpi comparison and three unchanged repeats. The first is a separate reference for repeat analysis. |
| A | 2400 dpi | 1 | Detail at the higher grid and Lanczos downsampling to 1200 dpi |
| B | Nearest comparable setting to 1200 dpi | 1 | Initial route comparison |

Omit unsupported modes after read-back. If a preliminary difference is
promising, repeat only the affected setting and route to test that
difference. Add a resolution only if it answers a specific question that
the three planned settings leave unresolved. Reopen with the same option
order for each repeat. A backend comparison that rests on one capture
per route is exploratory.

### Local capture

Use the [capture probe](../../probes/photo-quality/capture.sh) from the
repository root. It requires Bash, `scanimage`, GNU `timeout` and
`/usr/bin/time`. A preflight calls `scanimage --all-options` without
starting a scan. The capture replays the same option sequence in a new
session with the same SANE configuration, with a default deadline of
300 seconds (`NANOSCAN_PHOTO_TIMEOUT` overrides it). The deadline bounds
failed or stalled acquisitions. Partial files stay local in the failed
run directory. Use a new run label when retrying.

Keep the device aliases, original files, read-back, command arguments,
timings and derived image crops in a private directory outside the
repository. Use `scanimage -L` only if a route must be rediscovered.
Use literal backend option names and backend-defined values. The numbers
below show an example 50 mm region. Replace the first two with the
measured origin. Supply the verified depth and applicable enhancement
controls after source, mode and resolution. A source fixed by the backend
needs no source option. Backends with separate axes can use their
verified pair of resolution options. The geometry wrapper expects
millimeter-valued `-l -t -x -y` options.

```bash
ulimit -c 0
umask 077
PHOTO_RUN=$(mktemp -d)
read -rs NANOSCAN_PHOTO_DEVICE
export NANOSCAN_PHOTO_DEVICE

bash probes/photo-quality/capture.sh options "$PHOTO_RUN/A-1200" 12 18 50 50 \
    --source=Flatbed --mode=Color --resolution=1200
less "$PHOTO_RUN/A-1200/options.txt" "$PHOTO_RUN/A-1200/options.log"
# Run this only after checking read-back and placing the photograph.
bash probes/photo-quality/capture.sh scan "$PHOTO_RUN/A-1200"
```

Compare the delivered metadata with read-back and the backend's capture
log. When a setting changes or cannot be verified in the capture session,
record that limitation. Reserve `A-1200-r1` through `A-1200-r3` for the
repeat series. The private run also holds wall time in seconds and peak
RSS in KiB. Acquisition wall time includes device open, setup, scan,
transfer, and writing the file. Any separate hardware scan time needs its
own observation and method. Record versions and selected options for each
route using labels A and B in shared findings.

## Measurements

Use the [analysis probe](../../probes/photo-quality/analyze.py) with
Python 3, NumPy and Pillow. It reads binary P6 RGB with 8- or 16-bit
samples, validates the raster byte count, and preserves full input
precision. The JSON reports contain dimensions, depth, file bytes and
measurement data as applicable, plus wall time and process peak RSS on
Linux. Use `--output-dir` only for local, comparable 16-bit PPM crops.
For paths lacking P6 RGB, record the format limitation before adapting the
probe. Python packages are used for this experiment only.

```bash
PHOTO_ANALYZE=probes/photo-quality/analyze.py
A1200="$PHOTO_RUN/A-1200/capture/image.ppm"
A2400="$PHOTO_RUN/A-2400/capture/image.ppm"

python3 -B "$PHOTO_ANALYZE" inspect "$A1200" --patch 400 400 256 256 \
    > "$PHOTO_RUN/A-1200-image.json"
python3 -B "$PHOTO_ANALYZE" compare "$A1200" "$A2400" --factor 2 \
    --patch 400 400 256 256 --patch 1400 1400 256 256 \
    --output-dir "$PHOTO_RUN/native-vs-downsampled" > "$PHOTO_RUN/compare.json"
python3 -B "$PHOTO_ANALYZE" repeat "$A1200" \
    "$PHOTO_RUN/A-1200-r"{1,2,3}/capture/image.ppm \
    --detail 400 400 256 256 --detail 1400 1400 256 256 --flat 900 600 128 128 \
    --output-dir "$PHOTO_RUN/repeat-crops" > "$PHOTO_RUN/repeat.json"
```

Choose patch coordinates on the actual, coarsest grid for each comparison.
The examples are placeholders. Coordinates are `x y width height` in
pixels, with origin at the upper left. Use matching physical regions and
multiple separated detail patches. The probe trims 15 px from each patch
edge for like-for-like output. Avoid physical image borders. The
translation estimate assumes closely aligned, comparable images at the
same scale. For a systematic scale, rotation, or local warp, record the
mismatch and restrict the analysis to locally matched crops with known
coverage. If the two captures differ materially in aspect, crop origin or
effective X/Y sampling, establish a separate physical mapping before
running a paired measurement.

### Detail, edges and backend comparison

- Inspect selected fine structures (for example lines, tiny lettering
  and fabric) at equal physical size. For an enlarged 600- or 1200-dpi
  baseline use the same documented, unsharpened interpolation and scale.
  Keep the original 2400-dpi crops available at their native grid so that
  downsampling cannot hide detail gained above the 1200-dpi grid. Compare
  600 with 1200 and optionally 600 with 2400 using factors 2 and 4 for
  the common lower grid. Compare B at the same effective DPI with factor
  1. Treat a raw or aligned RGB RMSE as an overall difference that
  includes tone, noise, and geometry.
- Prespecify low-contrast lines, texture regions and two isolated edges in
  different directions. Record which line pairs are separately visible
  and which details recur in independent data. In an unsharpened crop,
  measure short profiles perpendicular to each straight edge over the
  same physical distance. Compare separation of nearby peaks, edge
  transitions, and overshoot/undershoot relative to local plateaus. A
  higher gradient, halo, or stronger paper grain can make an image look
  sharper without recovering subject detail. Rasterized printing can
  also generate moiré when sampled at a different grid.
- Judge paired crops with fixed viewing conditions and identical display
  scaling. Blind the labels for visual ranking where practical. The
  result describes the chosen print and settings. A calibrated reflective
  spatial target and a validated edge/SFR method are needed for an
  absolute optical-resolution claim. [FADGI technical guidelines](https://www.digitizationguidelines.gov/guidelines/digitize-technical.html)

### Repeats, averaging and subpixel eligibility

- Use separated textured patches for registration and at least one smooth
  patch for noise. Prefer smooth dark, midtone and light areas if available.
  The probe reports X/Y offsets in pixels relative to the reference
  (positive where features sit farther right/down in the moving capture).
  It uses phase correlation with a Hann window and interpolates the peak.
  The 12 px search guard, 1.2 peak-ratio screen and 0.25 px spread between
  patches are exploratory defaults. Report low-signal, periodic or
  inconsistent patches as ambiguous. Convert offsets to physical units
  using the accepted axis-specific DPI.
- Report the mean and standard deviation of each RGB repeat-pair
  difference, before and after registration. In smooth patches under
  independent, equal-noise conditions, `sqrt(mean(pair SD²) / 2)`
  estimates single-capture temporal noise. Mean differences reveal
  drift. Fixed-pattern and correlated noise can persist. Bicubic alignment
  can itself suppress noise. Compare both raw and registered averages
  against the separate reference, and check detail/edges for blur or
  ghosting. The reference has its own noise, and lower squared error
  against it alone is insufficient to show that detail survived.
- Inspect fractional shifts modulo one pixel in **both** axes.
  Near-identical phases, variation in just one axis, warping, or shifts
  within registration uncertainty justify deferral of two-dimensional
  reconstruction. Three repeat inputs leave a 2× two-dimensional grid
  short of four independent well-distributed phase classes. If the
  shifts appear diverse and stable across detail patches, verify with an
  independent acquisition, then prototype shift-and-add over a cropped
  common area. Track sample coverage. Compare against identically
  upsampled single and average baselines and an independent higher-DPI
  capture that itself shows additional detail (or a suitable target).
  Keep the reference capture out of the reconstruction. Require repeatable
  isolated structures absent in the interpolation baselines, with
  resources reported. The initial probe screens for this opportunity.

### Downsampling, tone, precision and color

- Compare the native 1200-dpi acquisition with the same field cropped
  from the 2400-dpi acquisition and reduced 2:1 on both axes with
  antialiased Lanczos. The probe discards at most one trailing native
  pixel per axis for this factor, then measures actual per-patch
  alignment. Use the same edge and structure checks and check smooth
  regions for noise and aliasing. Record the extra capture, processing
  and storage cost. Lanczos can ring near edges. The analysis uses
  float32 in the delivered code values and does no intermediate integer
  rounding. Code values may be nonlinear. If a trustworthy transfer
  function is available, repeat filtering and averaging in linear light
  where the choice might change the conclusion.
- Report RGB histograms and 1st, 50th and 99th percentiles over the full
  crop and over selected dark/light patches. Count exact minimum and
  maximum code occurrences and examine plateaus near the endpoints.
  Print content can touch an endpoint naturally, while internal clipping
  can occur at other codes. Use calibrated gray steps for claims about
  actual dynamic range or transfer response. Report clipping observed in
  the delivered file.
- Distinguish the requested mode, backend-delivered bits per channel,
  PPM packing, and evidence of useful precision. Check distinct values
  and whether 16-bit samples fall on common 8-bit-expanded grids
  (multiples of 256 or 257). Off-grid values may come from processing
  or noise. ADC precision and effective bits require suitable reference
  data and access to the relevant pipeline. If a real 16-bit path is
  exposed and a paired comparison is justified, acquire the same
  geometry, resolution and tone settings in both modes. Evaluate
  smooth ramps, repeat noise, clipping and loss in a high-precision
  edit followed by final quantization. [SANE image transmission](https://sane-project.gitlab.io/standard/environment.html#image-transmission)
- PPM carries no ICC profile. Record the backend's encoding or available
  profile separately. Embedding a profile identifies an encoding and
  conversion changes the values. Compare a verified scanner input
  profile against the known baseline color workflow only for the
  matching device, route, settings and illumination. With an available
  reflective IT8 target and matching reference measurements
  (typically IT8.7/2), capture with corrections fixed, sample interior
  patches, then build a profile and convert to reference Lab under the
  same color-management conventions. Use held-out measured patches or
  an independent calibrated target to assess accuracy. A separate
  capture checks repeatability. Report median and upper-percentile
  ΔE00 for the baseline and profiled output, neutral tone behavior,
  clipping, profile creation time and conversion cost. Without the
  target/reference pair, defer accuracy and IT8 evaluation. [ICC guidance on device profiles](https://www.color.org/creatingprofiles/)

## Evaluation record

The rows below define what to record. For each physical run, add the
effective settings, dimensions, RGB depth, acquisition time, file bytes
and peak RSS. Record the analysis time, peak RSS and combined bytes for
each technique. Include the number and conditions of independent runs.

| Investigation | Evidence and reproducibility required | Resources and hardware dependence | Integration decision before physical measurements |
| --- | --- | --- | --- |
| Actual detail at higher DPI | Repeatable subject structures on matched fields, assessed against interpolation and edge artifacts | Nominal doubling yields about four times as many samples at the same extent; optics, print and backend matter | Keep higher capture optional pending evidence of additional useful detail |
| Backend routes | Same device and comparable settings with documented remaining differences; confirm meaningful advantages independently | Drivers, transport and hidden processing can vary | Defer image-quality preference |
| Noise and reproducibility | RGB pair differences, drift and local X/Y offsets on fixed scans | Extra captures; sensor, mechanism, exposure and transport | Keep measurement as validation |
| Multisampling and averaging | Lower variation on flat patches with preserved isolated detail and stable geometry | Three extra scans and alignment; fixed-pattern noise may persist | Defer adoption pending measured benefit |
| Subpixel reconstruction | Stable distinct phases and independently corroborated extra detail | Additional captures, registration and coverage; scanner movement and optics matter | Screen first; defer reconstruction if shifts or reference are insufficient |
| High-resolution capture with downsampling | Repeatable detail or noise/aliasing advantage at a common output grid | High-DPI capture, intermediate data and filtering; effective optical detail matters | Defer adoption pending advantage over native capture |
| Histogram, tonal range and clipping | Repeat endpoint and near-endpoint behavior, using references where needed | Small compute cost; exposure, paper and backend tone processing matter | Use as diagnostics; defer automatic correction |
| Usable precision at higher bit depth | Repeatable useful distinctions in smooth tones or a high-precision processing chain | 16-bit RGB payload is twice 8-bit RGB at the same dimensions; device delivery and encoding matter | Preserve delivered depth in the investigation; defer claims about native ADC precision |
| ICC profile and IT8 | Independent reference patches establish ΔE00 gain; repeat capture checks profile stability | Target and reference data, matching scanner/route/mode, profiling and conversion | Defer accuracy claims and integration decision pending calibrated evidence |

Only share reviewed aggregate findings. Keep private captures, image
patches, options, manifests and raw JSON out of Git. Remove disposable
capture and analysis output after its last need and retain the probe
sources and reproducible procedure.

## Preparation checks

Synthetic rasters verified 8- and 16-bit decoding, endpoint histograms,
rejection of a truncated raster, known integer and fractional shifts,
repeat noise estimates, and the Lanczos comparison. An isolated SANE
`test` device verified option read-back, 16-bit RGB capture, recording
resource use, refusal to overwrite a capture, and isolation of a partial
capture on failure. These checks cover the probes and leave physical
scanner behavior and photo quality to the planned measurements.

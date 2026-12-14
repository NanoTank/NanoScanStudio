# Phase 0.5 — Experimental photo quality

Phase 0.5 tested a reflective paper photograph and a fine-print insert on
the same flatbed. The insert showed small printed gaps more clearly at
1200 dpi than at 600 dpi. The sampled photograph showed no corroborated
gain on the same gap test. A 2400-dpi capture reduced to 1200 dpi gave
similar edge profiles to native 1200 dpi and required about four times
the capture storage. Averaging three scans reduced differences in smooth
photo patches, with a small edge-width cost on the unregistered average.
The [research requirements](../REQUIREMENTS.md#research-and-exclusions)
govern the integration decisions below.
The [accepted architecture](../ARCHITECTURE.md#photo-quality-and-color)
records how these findings affect later implementation.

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
- The [edge probe](../../probes/photo-quality/edges.py) measures 10–90%
  transition widths on matched near-axis natural edges, in the reference,
  native higher-DPI capture and common-grid downsample. It screens for
  an isolated, mostly monotone transition with sufficient contrast,
  retains both the width and overshoot, and reports the matched profile
  count. Its physical widths use nominal pixel pitch at the accepted DPI.
  The [gap probe](../../probes/photo-quality/fine-gaps.py) checks for small
  bright gaps between local dark flanks. It screens for at least 0.10
  code-range prominence at 2× and 4× and at most 0.04 in a linearly
  interpolated view of the coarse scan. These are exploratory tests for
  relative detail. Several profiles can sample the same printed feature.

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

## Physical measurements

### Acquisition and coverage

The paper photograph and printed insert each occupied a requested
50 × 50 mm region. The 300-dpi previews showed textured and smooth
patches on the photo and frequent near-axis edges on the insert. Both
regions were retained without repositioning. The photo preview also
served as the first route A sample at the shared setting.

Route A used `brother4` (brscan4 0.4.11), FlatBed and 24bit Color[Fast].
It offered the three main resolutions. For the photo it read back
19.9982 mm left, 24.9977 mm top and 49.9954 mm width and height. Route B
used `airscan` (sane-airscan 0.99.36), Flatbed and Color. Its highest shared
setting was 300 dpi. It read back the requested photo rectangle of
20, 25, 50 and 50 mm. The route B scan intent stayed unset, brightness,
contrast and shadow were zero, highlight was 100 and gamma was 1.
Brightness and contrast were inactive in route A color mode. Neither
route exposed active sharpening, denoising, descreening or bit-depth
controls. Any internal enhancement, color processing or transport
quantization remains unknown. Acquisition used scanimage 1.2.1.

Every delivered file was P6 RGB with 8 bits per channel. Wall time
includes open, setup, scan, transfer and file writing. RSS is the capture
process's peak memory. Storage reports PPM bytes per capture.

| Original and route | DPI | Capture count | Pixels | Seconds | File bytes | Peak RSS (KiB) |
| --- | ---: | ---: | --- | ---: | ---: | ---: |
| Photo A | 300 | 2 | 592 × 591 | 14.76–19.29 | 1,049,651 | 7,948–8,136 |
| Photo B | 300 | 2 | 591 × 591 | 12.19–12.20 | 1,047,878 | 11,212–11,696 |
| Photo A | 600 | 1 | 1184 × 1182 | 18.37 | 4,198,501 | 7,948 |
| Photo A | 1200 | 4 | 2352 × 2363 | 40.41–40.43 | 16,673,365 | 7,808–8,072 |
| Photo A | 2400 | 1 | 4704 × 4725 | 40.38 | 66,679,237 | 7,708 |
| Insert A | 300 preview | 1 | 592 × 590 | 16.30 | 1,047,875 | 7,752 |
| Insert A | 600 | 1 | 1184 × 1181 | 21.34 | 4,194,949 | 7,480 |
| Insert A | 1200 | 1 | 2352 × 2362 | 43.44 | 16,666,309 | 8,056 |
| Insert A | 2400 | 1 | 4704 × 4725 | 43.36 | 66,679,237 | 8,132 |

Different raster edges and phase-correlation shifts show why matching
read-back dimensions alone is insufficient. The 600/1200 comparisons
needed about 7–8 pixels of X registration on the 600-dpi grid. At
1200/2400 the photo's two accepted patches needed about −0.65 to −0.60
px in X and +0.22 to +0.30 px in Y. On the insert the Y shifts were
about +5.2 px. Comparisons used only the verified interiors.

### Relative detail and 2400 → 1200 dpi

The table gives median natural-edge widths in nominal µm, as
**reference / native higher DPI / higher DPI reduced to the reference
grid**. X and Y describe the direction in which a profile crosses an
edge. The earlier thresholding and nearest cross-profile sampling can
affect small differences. Profile counts do not represent separate scans.

| Specimen and comparison | X width (profiles) | Y width (profiles) | Accepted patches |
| --- | --- | --- | ---: |
| Photo, 600 vs 1200 | 187 / 184 / 189 (117) | 179 / 173 / 174 (169) | 4 of 4 |
| Insert, 600 vs 1200 | 156 / 137 / 148 (234) | 129 / 112 / 116 (231) | 4 of 4 |
| Photo, 1200 vs 2400 | 106 / 107 / 102 (8) | 106 / 106 / 106 (174) | 2 of 4 |
| Insert, 1200 vs 2400 | 105 / 103 / 104 (1098) | 79 / 78 / 78 (2244) | 4 of 4 |

On the insert, 1200 dpi made the matched transitions about 12–13%
narrower than at 600 dpi in both directions. Three Y-profile
observations in two separated patches met the gap test. Their
prominence was about 0.026–0.029 of full code range at 600 dpi and about
0.10–0.11 in both independent higher-DPI captures. This supports an
improvement in separability of these printed details. The sampled
photo patches had no confirmed gap of this type. Their 600→1200
differences were small and do not establish additional subject detail.

For 2400→1200, the aligned RGB differences in accepted patches ranged
from 1.65 to 2.17 codes on the photo and 1.85 to 2.32 codes on the
insert. Native and reduced 2400-dpi edges had similar contrast and
widths to native 1200 dpi. Small width and overshoot changes do not
establish new detail or a repeatable advantage from downsampling. At
2400 dpi each source file occupied about four times the bytes. On this
scanner the observed 1200- and 2400-dpi capture times were similar.
The Lanczos comparison itself took 0.43–0.52 s and peaked at about
417 MiB of RSS for the selected 50 mm crop, including decode and
resampling with NumPy 2.3.5 and Pillow 12.1.1. This working-set size
matters for larger areas. No calibrated resolution target was available.

### Reproducibility, noise and averaging

The 1200-dpi photo reference was followed by three repeats. Across
the four detail patches the second repeat was shifted by about
−0.5 px in X (roughly 11 µm at the nominal pitch), and the other two
were close to zero. Y estimates stayed within 0.12 px of zero.
Two patches met registration confidence for all repeats. The
four-patch test withheld a global alignment because the other two
included ambiguous peaks. A diagnostic using only the two confident
patches produced very similar smooth-region errors after alignment.
There was one useful fractional phase in X and no comparable spread in
Y. A 2× two-dimensional reconstruction trial had insufficient input.

Estimated single-capture temporal variation in three smooth patches
was 0.88–1.87 codes per channel under the independent, equal-noise
assumption. The largest absolute mean repeat-pair drift in those
patches was 0.19 codes. Movement, compression and spatial processing
can contribute to the differences. The observed variability therefore
describes the delivered image stream.

Across the dark, midtone and light patches, the unregistered average
reduced RMSE against the held-out scan by about 17–20% compared with
the mean single-scan RMSE in each channel. This metric includes
reference noise. On four detail patches, matched median edge widths
for reference / unregistered average were 113 / 119 µm in X (16
profiles) and 109 / 110 µm in Y (410 profiles). The cost was about
121 extra capture seconds and 50,020,095 extra PPM bytes. Repeat
analysis took about 0.25 s at 102 MiB peak RSS. The modest smooth-area
benefit and observed edge softening favor restricting averaging to a
later optional investigation.

### Backend comparison, tone, precision and color

The route comparison first mapped the shared photo area using a
coarse offset of (−28, −25) pixels from A to B, or approximately
(−2.37, −2.12) mm at 300 dpi, followed by local refinement. One
new capture via each route confirmed the large offset and tone
differences. Including both pairs, the four patches had 5.2–13.4
codes of aligned RGB RMSE. Route B had wider median natural edges in
both tests. For example, the X median was 305 / 351 µm (A / B, 20
profiles) in the first pair and 312 / 411 µm (24 profiles) on repeat.
Differences may include sampling, unexposed processing and encoding.
The runs support an end-to-end route comparison at 300 dpi.

For the first matched 550 × 550 px area, exact zero-code shares in
R/G/B were 14.59/12.96/13.32% for route A and 13.57/12.09/13.35% for
route B. In the repeated pair they were 14.58/12.91/13.22% and
13.57/11.78/13.35%. Route A's 1200-dpi full crop had zero shares of
12.99/10.97/10.97% and 1st/50th/99th percentiles of
0/80/220, 0/77/213 and 0/78/206 in RGB order. The 600- and 2400-dpi
full crops also concentrated 11.6–13.8% of channel samples at code 0.
The only full-scale code across the photo runs was one red sample
in the second route B capture. This is substantial shadow-end
saturation in the delivered codes. Print content and
unexposed processing limit any inference about where signal was lost.
The test does not determine the scanner's dynamic range.

The tested modes delivered no higher-depth option. The probe preserved
the delivered 8-bit values and used float32 for filtering, resampling and
averaging. In the three smooth patches, 66.3–66.9% of averages between
the three repeats fell between integer input codes. The float32
result differed from the exact integer sum divided by three by less
than 0.00003 input codes. Intermediate fractions and 16-bit diagnostic
storage preserve arithmetic precision. ADC precision and the precision of
internal scanner processing remain unknown. No compatible characterized
input profile or calibrated IT8 reference pair was supplied. ICC or IT8
accuracy, ΔE00 and correction costs are therefore unmeasured.

### Integration decisions

| Investigation | Evidence and reproducibility | Cost and hardware dependence | Decision |
| --- | --- | --- | --- |
| Actual detail at higher DPI | 1200 dpi separated a few fine insert gaps also visible at 2400. Photo patches showed no corresponding incremental detail. | More pixels and storage; print structure, optics and backend sampling matter. | Keep 1200 dpi selectable for fine originals. Defer routine 2400-dpi capture. |
| Backend routes | Matched 300-dpi captures differed in spatial origin, tone and natural edges. Comparability above 300 was unavailable. | Depends on route, transport and hidden processing; capture costs in the table. | Preserve explicit route selection and validate physical coverage. Defer a general image-quality preference. |
| Noise and reproducibility | Four photo captures quantified temporal differences and a half-pixel X shift. | Extra acquisitions; source, transport and sensor are inseparable here. | Keep repeat checks as validation. |
| Averaging | Reduced smooth-region RMSE against a separate capture, with slight raw-average edge softening. | Three extra captures, intermediate bytes and reliable registration. | Defer general integration; retain a candidate for noise-limited work. |
| Subpixel reconstruction | Phase diversity was insufficient in Y and confidence varied across patches. | Needs suitable device motion, additional diverse samples and an independent reference. | Defer reconstruction. |
| Capture then downsample | Similar native and common-grid edges on both specimens. | About four times the input storage and about 417 MiB comparison peak RSS. | Defer automatic oversampling. |
| Histogram, tonal span and clipping | The shadow endpoint was heavily populated across both routes and all photo resolutions. Reference tonal range was unavailable. | Inexpensive software measurement; exposure, print content and route settings matter. | Use diagnostic histograms and clipping indicators. Defer automatic correction. |
| Higher bit depth and processing precision | All captures delivered 8-bit RGB. The probe uses fractional processing. | Availability and real precision depend on the complete capture path. | Preserve delivered depth and intermediate precision. Defer claims of higher native precision. |
| ICC profile and IT8 | Reflective reference with matching data and compatible profile unavailable. | Requires a calibrated target, reliable profiling and a repeatable configuration. | Defer color-accuracy and calibration decisions. |

### Exposure bracketing check

Phase 4.3 inspected the existing native `brother4` backend on the
Brother MFC-9142CDN. It selected FlatBed and checked each mode's SANE
descriptors after the driver accepted the mode.

| Mode | Brightness | Contrast |
| --- | --- | --- |
| Black & White | Active and writable | Inactive |
| Gray[Error Diffusion] | Active and writable | Active and writable |
| True Gray | Active and writable | Active and writable |
| 24bit Color[Fast] | Inactive | Inactive |

No mode exposed a separate exposure, integration time, gain, gamma
or bit-depth control. The grayscale brightness and contrast controls
provide no evidence of an independently adjustable sensor exposure. The
prior tests found 8-bit RGB output and unknown processing inside the
scanner or backend. They measured small changes between repeat scans and
modest noise reduction with averaging, along with a registration offset.
That is evidence about noise and alignment. The amount of additional
tonal information obtainable by changing exposure remains unmeasured.
One small step on each of the five writable brightness or contrast controls
was accepted and read back. Each original tonal value was also read back
after restoring it in the same mode. The test stopped before acquisition.
Read-back confirmed all seven initial readable and writable values after
restoring the original source and mode.
[SANE option capabilities and terminology](https://sane-project.gitlab.io/standard/api.html)

Any later implementation would need stable exposure controls, precise
registration and an exposure-aware merge that preserves sharpness and
avoids automatic contrast, sharpening or creative processing. A 16-bit
per channel output can hold a measured gain in effective tonal precision.
Expanding 8-bit codes to a 16-bit container provides no additional
measurement information. A gain below full 16-bit precision per channel
can still justify the feature. Version 1.0 inclusion is gated on measured
benefit and owner approval. [Roadmap](../ROADMAP.md#later-versions)

### Reproducing the paired measurements

Run `edges.py REFERENCE MOVING --factor 2 --dpi DPI --patch X Y W H`
with `--patch` repeated for each of the regions below. For 1200/2400,
double all four patch values. Run
`fine-gaps.py SCAN600 SCAN1200 SCAN2400` with the original 600-dpi
patches. For the backend comparison, use factor 1 at 300 dpi,
`--origin-offset -28 -25` and the 300-dpi patches. The offset applies to
the moving scan on the comparison grid, before local alignment.

| Region | Registration and detail patches (`X Y W H`) |
| --- | --- |
| Photo at 600 dpi | `150 125 200 192`, `630 280 220 192`, `710 780 216 200`, `155 850 210 220` |
| Insert at 600 dpi | `120 130 220 200`, `630 260 220 220`, `760 730 230 220`, `275 850 220 220` |
| Photo at 300 dpi | `75 63 100 96`, `315 140 110 96`, `355 390 108 100`, `78 425 105 110` |

For `repeat`, use the doubled photo 600-dpi coordinates as the
four detail patches. The smooth 1200-dpi patches were
`2112 1752 96 96`, `432 1932 96 96` and `1812 1812 96 96`.
The fixed-grid averaging edge check used `measure_axis` from
`edges.py` on those four detail patches, with the held-out scan as
reference and the unaligned mean of the three repeats as the moving
data at factor 1, both offsets zero. Tone and geometry parameters apply
to the measured scans. For a new specimen, select regions using its
previews.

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
scanner behavior to the measurements above. The edge and gap probes
were also checked against synthetic transitions and corroborated and
unconfirmed gaps.

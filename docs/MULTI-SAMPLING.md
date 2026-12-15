# Multi-sampling

Phase 5.1 processes three or five independent scans made with identical
settings. The BrotherScan Research results guided the translation search and
the use of repeated exposures at the same settings. The implementation uses
C++20 and the existing Qt Core, capture store and image export code.

## Scanning in the application

Under **Color mode**, set **Scan passes** to 1, 3 or 5 before starting a
scan. Three and five passes require a compatible grayscale or color
flatbed mode. Black-and-white, error diffusion and feeder scans use one
pass. The preview always uses one pass. Saved scan profiles store the
selection, with one pass as the default for older profiles.

Keep the original stationary until capture finishes. The application holds
the accepted scan area for the series, checks the settings after each
pass and compares delivered image metadata. The existing area correction
can require one initial acquisition to establish coverage. Its successful
correction applies to the following passes. The status shows the current
pass, alignment, merging and the number of inputs used. Progress combines
completed passes, available acquisition byte counts and processing progress.
Time estimates use measured acquisition durations and the observed merge rate.

**Cancel** stops the scan or processing in progress. Validated captures
remain available in the private job store until you decide whether to use
a single scan, try merging a usable subset or discard the captures. With
four stored scans, recovery can try the available groups of three until
one satisfies the same registration criteria. If alignment fails, the
dialog offers a single scan. The previous result remains available until
a successful new result is accepted or you choose to use a retained scan.

The result information distinguishes the scanner's sample depth from
the computed 16 bits per channel. PNG, TIFF and lossless PDF preserve the
computed precision by default. PNG and TIFF offer explicit 8-bit output.
JPEG and JPEG-compressed PDF warn about the conversion. GIMP receives a
lossless TIFF. Each completed multi-scan contributes one page to a PDF
document. Dimensions, DPI and applicable ICC profiles stay with the
result.

## Registration and averaging

The input pages must agree on size, depth, color channels, capture geometry
and ICC profile. The caller supplies independent captures and is responsible
for matching scanner settings beyond the page metadata. The processor
accepts grayscale, packed RGB and planar RGB capture pages.

A grid of textured luminance patches supplies integer translation candidates
within ±16 pixels per axis. The search uses normalized cross-correlation and
refines the peaks with bicubic evaluation in steps down to 1/64 pixel.
Ambiguous peaks and patches with insufficient tonal agreement are excluded.
The global translation uses the median of locally consistent matches.
Acceptance requires at least four agreeing patches distributed across both
axes, with limits on the proportion of missing matches and the number of
contradictory matches. A patch agrees when its shift falls within 0.45 pixel
of the strongest consensus. The engine tries another reference when needed
and requires a strict majority of the original set to agree.

The result uses the chosen reference's dimensions, geometry, DPI and ICC
profile. Each registered image is sampled directly from its source with
one separable Lanczos-3 resampling. Integer shifts copy their source
samples. At each output pixel, available measurements are averaged in
Float32 and rounded to unsigned 16-bit samples. With three or more
measurements, the per-channel median and median absolute deviation identify
large deviations. The entire pixel measurement is removed when a majority
of measurements remains. With two measurements, both contribute to the mean.

Only measurements with a complete interpolation footprint contribute near
the borders. The reference supplies every pixel, so the selected raster
retains its full size. The result reports the margins where fewer scans
contribute and the number of rejected pixel measurements. The processor
averages encoded sample values, with no sharpening or detail reconstruction.
The reported registration precision describes the search step size.
Accuracy depends on image structure, noise and the validity of the global
translation model. Uniform, repetitive and locally displaced content can
cause the set or individual scans to be rejected.

The asynchronous API accepts existing `Capture::PageRef` objects and yields
another validated `PageRef`. Source reads use bounded spans and the output
uses tiles and a row band backed by the existing private disk store. The
task exposes progress from 0 to 1000 and a cancellation flag. Failed and
cancelled tasks release intermediate jobs without publishing a result.

## Local acceptance tool

Build the target and use three or five separate non-interlaced grayscale or
RGB PNGs. The optional reference file preserves the decoded single-scan
samples for comparison. The tool reports the participating inputs, shifts and
partial-coverage margins. It requires unused output paths, and Ctrl+C cancels
the current operation. PNG output uses the existing lossless exporter.

```bash
cmake --build build --target nanoscan-multiscan test-multiscan
ctest --test-dir build -R '^multiscan.registration$' --output-on-failure

build/bin/nanoscan-multiscan --reference single.png result.png scan1.png scan2.png scan3.png
```

The focused tests exercise three and five noisy inputs, subpixel shifts,
point defects, a local warp, ambiguous and flat inputs, packed and planar
samples, preserved dimensions, DPI and ICC data, and cancellation during
processing. The existing image-export tests cover the export path.

## Practical verification

The three same-setting research PNGs were 2256 × 2262 RGB8 at 1200 dpi.
The chosen reference had one additional reliable registration at
(+4.422, −3.750) px with 23 of 25 patches in agreement. The other input had
16 agreeing patches of 23 matches on 25 tested patches and was excluded.
The lossless RGB16 result retained both dimensions and the source resolution.
The top six rows and rightmost seven columns use the reference alone.
No ICC profile was present in the research inputs. The synthetic tests
verified profile preservation. A separate Gray16 PNG round trip preserved
all sample values and unequal horizontal and vertical DPI.

The RMS of a 2 × 2 diagonal difference in three smooth 48 × 48 regions
decreased from 0.54–0.62 to 0.36–0.43 in 8-bit-equivalent luminance
units, a median reduction of 32%. Median 10–90% transition widths on two
edges changed from 7.95 to 8.00 px and from 5.75 to 5.83 px. These local
measurements cover the two-input result from this set. A suitable
five-repeat research set was unavailable.

The local tool took 3.27 s including PNG import and both exports, with
16,312 KiB peak resident memory. The three imported rasters and the
16-bit result accounted for 76,546,080 bytes of disk-backed pixel data
during processing. Only the tool and the requested lossless comparison
images are kept for local acceptance.

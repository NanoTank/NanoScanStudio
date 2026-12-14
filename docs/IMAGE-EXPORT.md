# Image export

**Save…** is available for a validated scan result when the capture and export
controls are idle. The dialog remembers the last destination folder, format
and options locally. Its initial defaults are PNG at native depth,
PNG compression 6, TIFF Deflate and JPEG quality 95. The application asks
before replacing an existing file. The result remains visible after saving,
with a saved marker on its tab. It can be saved again. A failed or cancelled
attempt preserves the page and its prior saved state. Cancel stops the
export while the status area shows progress.

| Format | Samples | Compression and resolution |
| --- | --- | --- |
| PNG | Grayscale at 1, 8 or 16 bits and RGB at 8 or 16 bits per channel. One-bit RGB expands losslessly to 0 and 255. | Lossless, levels 0–9. Both axes in pixels per metre, rounded to integers. |
| TIFF | Grayscale and RGB at 1, 8 or 16 bits per channel. | Uncompressed or lossless Deflate. Both axes in DPI. Large outputs use BigTIFF when the raster approaches the classic TIFF limit. |
| JPEG | Grayscale or RGB at 8 bits per channel. | Lossy, quality 1–100, with full chroma sampling for RGB. Both axes in integer DPI. |

Format references are the [PNG specification](https://www.w3.org/TR/png-3/#11pHYs),
[LibTIFF scanline documentation](https://libtiff.gitlab.io/libtiff/functions/TIFFWriteScanline.html),
and [libjpeg API guide](https://github.com/libjpeg-turbo/libjpeg-turbo/blob/2.1.5/libjpeg.txt).

The dialog shows changes in precision and warns about JPEG compression.
Eight-bit output from a 16-bit scan rounds samples to the nearest 8-bit
level. All formats preserve the dimensions. A known resolution is written
when both axes fit the format. The dialog reports when available resolution
values must be omitted. An ICC attachment on the validated page can be
copied byte for byte to any of the three formats or omitted. The current
SANE capture path supplies no profile attachment. A matching RGB or
grayscale scanner input profile of up to 8 MiB can be
[assigned to the result](SCAN-PROFILES.md#scanner-icc-profile).

The reusable `ImageExport::start` API retains the validated page lease and
runs the encoder off the GUI thread. It reads through the existing
positional I/O and native sample decoder. The encoder normalizes grayscale
bit polarity, interleaves color planes and handles padding and byte order.
It reads source pixels in 4096-pixel blocks and keeps one output row
(capped at 16 MiB) plus the codec buffers. TIFF uses approximately 1 MiB
strips, or one row when larger, with bounded strip tables. JPEG has the
encoder's dimension limit of 65,500 pixels per axis. The pipeline applies
no sharpening, color transforms or resampling.

Export encodes to a private temporary file in the destination directory
and syncs the completed file before publishing it. A new name is published
with an atomic no-replace rename. An approved overwrite checks that the
destination still matches the file the dialog inspected and then atomically
renames over it. The check and the overwrite are two filesystem operations.
The target path must be a regular file or a new name. Cancellation is
checked during conversion and up to the final rename. The old file stays
intact on encoder, read and write failures.

## Verification

Run the focused checks from a Release build on a supported local filesystem.

```bash
ctest --test-dir build -R '^gui\.(image-export|main-window)$' --output-on-failure
(cd build/tests/gui && QT_QPA_PLATFORM=offscreen ./test-scanner-window saveScanResult captureAndKeepResult)
```

The lossless cases read back padded grayscale, packed RGB and out-of-order
planar RGB at 1, 8 and 16 bits and compare every sample. The checks also
read back asymmetric DPI and ICC profile bytes, check both TIFF modes and
PNG compression levels, and verify JPEG depth, resolution, quality
tables and decoded samples. The workflow checks include result retention,
progress, cancellation, failure, overwrite confirmation, and English and
German controls.

On the Release build, PNG export with compression level 1 wrote a synthetic
8192 × 4096 packed RGB scan at 16 bits per channel (201,326,592 source bytes)
in about 4.2 s. The file took 201,686,957 bytes. Sampled anonymous resident
memory increased by 528,384 bytes and the longest observed interval of a
5 ms GUI event timer was 11 ms. The installed GUI also started its matching
worker with the virtual SANE backend.

## Personal acceptance in GIMP

Start the local Release install, which includes the matching scanner
worker and desktop icon assets.

```bash
./build-image-export-4.1-acceptance/bin/nanoscanstudio
```

Make a single scan and save it as PNG or TIFF at native depth. Leave the
result visible in NanoScan Studio and manually open the exported file in
GIMP. Compare the same area at 100% in both applications, where one
image pixel is shown at native scale. For a sharpness comparison use
the same display and pay attention to any profile handling in GIMP.
The project owner accepted phase 4.1. PNG, TIFF and JPEG worked in the
personal check. The external comparison found identical RGB sample
values in PNG and TIFF and small deviations in JPEG.

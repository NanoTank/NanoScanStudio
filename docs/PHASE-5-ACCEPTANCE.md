# Phase 5 acceptance

The project owner personally accepted Phase 4, including restoration of a
scanner's default profile at startup. [Phase 4 acceptance](PHASE-4-ACCEPTANCE.md)

## PDF export and document workflow

Standalone results can be saved as one-page PDFs. The optional page list
collects manual scans and supports preview, reordering, 90-degree rotation
and removal. The original raster remains on disk while the document is
open. The GUI checks covered a failed scan and a cancelled scan while
collecting pages, confirmation before discarding unsaved work, retention
after a successful save, and release of temporary files on discard.

qpdf independently checked PDF structure and extracted lossless streams.
The samples matched the synthetic originals across 1-, 8- and 16-bit
sources and grayscale, packed RGB and planar RGB layouts. The checks
compared embedded ICC bytes, per-axis physical size, page order and
rotation matrices. JPEG checks covered compression quality, sample
conversion to 8 bits per channel and retention of an ICC profile. The
dialog discloses JPEG conversion and requests an explicit DPI when a
scanner omits resolution. [PDF export guide](PDF-EXPORT.md)

## Production verification

The full Release CTest suite ran once. Seven of eight targets passed on
the first run. The scanner workflow target reported an unexpected worker
stop during cancellation and a preview selection that did not become
stale within the test deadline. Both cases passed in a targeted rerun.
The PDF document workflow and the PDF metadata checks also passed on the
final build, including a case where the active resolution read back after
scan start differs from the earlier setting. Physical hardware and
Flatpak GIMP opt-in checks were skipped.

The two-page synthetic export read 210,000,000 bytes of RGB16 source
samples and wrote 210,065,337 bytes in 3.19 s. Sampled anonymous resident
memory increased by 204,800 bytes. The longest observed interval of a 5 ms
event timer was 11 ms. Export cancellation, a read failure on a later
page and overwrite protection preserved the destination as expected.

## Selected area correction

The original Brother brscan4 system driver reproduced the rejected scan
in True Gray, Black & White and 24bit Color[Fast]. The test used the
flatbed origin, a 121.01 × 81.99 mm selection, a 1 mm safety margin and a
100 dpi preview. The final scan resolution read back as 300 dpi before
and after acquisition started. Outward rounding on the driver's
coordinate grid produced an accepted area of 122.089 × 82.9924 mm.

| Scan mode | Active format and depth | Row bytes | Total bytes |
| --- | --- | ---: | ---: |
| True Gray | Gray, 8 bit | 1424 | 1,359,920 |
| Black & White | Gray, 1 bit | 178 | 169,990 |
| 24bit Color[Fast] | RGB, 8 bit per channel | 4272 | 4,079,760 |

All three modes estimated 1417 × 955 pixels and delivered a complete
1424 × 955 frame with EOF and no row padding. The aligned width
exceeded the estimate while remaining below the reported physical
width. The coverage check previously rejected that relationship.
At 300 dpi the actual raster also measured only 120.565 × 80.857 mm
at the reported pitch, which was genuinely smaller than the selection.

The application now maps that alignment and attempts one larger
partial-flatbed scan when the measured shortfall can be compensated
within the scanner's limits. The origin and DPI are preserved. The
final coverage check still uses the intersection of the reported area
and the delivered raster. The safety margin is clipped at the top and
left flatbed limits. A shortfall in the remaining margin is reported
separately. A fixture with a persistent height shortfall verified that
the preceding result is retained.

With the same selection, the corrected capture delivered
1440 × 982 pixels, a nominal extent of 121.92 × 83.143 mm. This covers
the entire selection. All three modes were displayed. The physical
1-bit source matched the decoded PNG, TIFF, one-page PDF and first
page of the two-page PDF pixel for pixel. qpdf validated both PDFs.
The coverage numbers use the reported origin and pitch. Absolute
optical coverage requires a measured reference on the platen.

## Repeated scans of the same selection

The scanner session reuses the last successful area correction for
matching settings. Scan preparation still restores the original
settings after capture, and each result must pass the same coverage
and data integrity checks. The retry has its own status text. The
focused GUI fixture verified acquisition counts of 2, 1 and 1 for
three consecutive selections, a three-page PDF and a fresh correction
after a mode change. A persistent shortfall kept the preceding result.

On the Brother with the original system configuration, the same
121.01 × 81.99 mm selection in True Gray at 300 dpi yielded 1440 × 982
pixels on each of three successive scans. The driver issued five
flatbed scan commands including the 100 dpi preview. The retry status
appeared for the first selected scan only, giving acquisition counts
of 2, 1 and 1. qpdf checked the resulting three-page PDF and every
extracted page matched its original scan samples pixel for pixel.

## Release acceptance build

The local Release installation includes the scanner worker, desktop
entry and icons. The project owner accepted the PDF export and
multipage scanning before the repeated-scan correction.

```bash
./build-pdf-export-5-repeat-acceptance/bin/nanoscanstudio
```

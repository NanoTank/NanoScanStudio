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

## Release acceptance build

The local Release installation includes the scanner worker, desktop entry
and icons. The installed GUI started its matching worker using virtual
SANE. Personal acceptance of Phase 5 is pending.

```bash
./build-pdf-export-5-acceptance/bin/nanoscanstudio
```

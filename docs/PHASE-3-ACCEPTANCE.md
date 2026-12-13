# Phase 3 acceptance

The project owner accepted the phase 3.1 image view and confirmed all ten
personal acceptance points for phase 3.2, including the geometry and
option restoration correction. The owner also accepted phase 3.3
functionally, confirming the histogram and scan workflow. The
histogram button was clickable and visually indistinguishable in
the KDE theme used for the acceptance.

## Verification

| Area | Evidence |
| --- | --- |
| 3.1 image views | The owner confirmed wheel zoom to 10,000%, numeric zoom, panning, independent tabs and automatic result display. The slight zoom delay was acceptable. Synthetic tests checked native sample interpretation, HiDPI, cancellation of obsolete tiles and the memory budget. [Image display](IMAGE-VIEW.md) |
| 3.2 preview and physical selection | Virtual tests checked full-bed preview, separate preview and main resolutions, graphical and numeric selection, rulers, margin, quantization, source changes, cancellation, failure and preview retention. The real eSCL workflow previously passed preview, area capture and restoration. [Flatbed preview](SCAN-AREA.md) |
| 3.2 geometry correction | The native Brother driver returned a smaller full preview raster than the accepted options implied. A selected 1200-dpi scan also showed wider active scan lines than its initial estimate. The corrected workflow displayed the 100-dpi preview with rulers, captured the selected area at 1200 dpi, restored the main settings and switched to the result tab. The milestone uses that hardware evidence. [Native driver measurements](SCAN-AREA.md#native-brother-backend-findings) |
| 3.3 image diagnostics | Synthetic references checked every grayscale, packed RGB and planar RGB layout at 1, 8 and 16 bits, including padding, channel order, endian decoding and adjacent native 16-bit levels. GUI checks covered exact clipping percentages, source retention, obsolete work and page cleanup, the visibility preference, channel changes, light and dark palettes, German and English controls, and HiDPI navigation. [Image diagnostics](IMAGE-DIAGNOSTICS.md) |

## Toolbar follow-up

The histogram button now shows a label and the owner's embedded
histogram symbol. The other matching toolbar actions also use the
supplied SVG resources. The targeted checks exercised the button
with an empty icon theme, light and dark palettes, palette changes,
the existing tooltip and the toggle. The updated Release build
includes the correction.

## Resource check

The focused Release test read a synthetic packed RGB scan of
8192 × 4096 pixels at 16 bits per channel, totaling 201,326,592 bytes
(192 MiB). The histogram appeared in about 115 ms during zoom
interaction. The 5 ms GUI timer had a longest observed interval of
13 ms. Sampled anonymous resident memory increased by about 1.1 MiB
from the baseline during the check. That process measurement includes
concurrent tile work and allocator reuse. The analysis bounds are
2 MiB of counters and 192 KiB of read buffers, independently of
the source size.

The test changed pages during another analysis and verified the
latest percentages and release of the obsolete job. The small
reference scans were compared byte for byte before and after the
analysis.

## Full production suite

The full Release CTest suite ran once. Six of seven targets passed
on that run. The main-window layout test counted the new histogram
selector among the scanner settings controls. The targeted rerun
passed after the assertion was scoped to the scanner controls and
the diagnostics selector was checked separately. All seven targets
were verified. Hardware tests use the opt-in cases and the evidence
already recorded for phase 3.2.

```bash
ctest --test-dir build --output-on-failure --parallel 1
```

## Release acceptance build

The install contains the application, the matching scanner worker
and the desktop icon assets. It uses the host Qt and SANE runtime
and local scanner configuration.

```bash
./build-image-view-3.3-acceptance/bin/nanoscanstudio
```

## Open verification

- Measure absolute physical coverage against a suitable, independently
  measured flatbed reference. The current coverage checks use the
  accepted coordinates and reported sample pitch.
- Compare identical scan data in an external application once lossless
  export is available. During personal phase 3.1 review, the photo
  print looked less sharp than the scanned package insert.
- The owner perceived a slightly longer startup in phase 3.2 compared
  with earlier builds and still found it satisfactory. Compare startup
  under controlled conditions in [phase 6](ROADMAP.md#open-acceptance-checks).

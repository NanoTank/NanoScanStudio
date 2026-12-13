# Image display and navigation

Phase 3.1 adds the same image canvas to Scan Preview and Scan Result.
Publishing a validated page fits the image and activates Scan Result.
The metadata below the canvas reports pixel dimensions, sample depth,
grayscale or RGB, bytes and available DPI. Each tab owns its page,
zoom, position and view mode. Failed and cancelled scans preserve
the current result. [Phase 3.2](SCAN-AREA.md) connects the preview canvas
to flatbed capture and adds the millimeter overlay.

## Zoom and pixel geometry

- Roll the wheel over the image to zoom around the pointer. The scroll
  bars and keyboard arrows move the viewport. Drag with the middle
  button to pan. The left button also pans the result view and the
  preview when its pan tool is active. Shift and the wheel scroll
  horizontally.
- **Fit to view** centers the whole scan and uses the ratio between
  horizontal and vertical DPI, when both are available, to preserve
  physical proportions. Zoom and pan retain this pixel aspect ratio
  after leaving the fitted state.
- **Actual pixels** sets 100% in raster coordinates. At that zoom
  every source pixel occupies one physical display pixel, or
  `1 / devicePixelRatio` logical pixels on each axis. The raster
  origin is aligned to the physical pixel grid. In this mode a scan
  with different X and Y DPI shows the native sample grid. **Fit to
  view** restores the physical aspect ratio.
- The editable percentage and zoom buttons use the active view mode.
  At 100% and above, tiles come directly from the source sample grid.

## Source data and resource bounds

The renderer only reads validated `PageRef` data. It addresses each
frame by its offset, stride and channel tag, and skips row padding.
It interprets 1-bit grayscale polarity, packed 1-bit RGB byte
groups, 8-bit samples and 16-bit samples in the recorded byte order.
Separate RGB frames can arrive in any channel order. The tile
converts samples to display RGB after resampling. Display conversion
preserves the original scan bytes and applies no tonal or color
adjustments.
[SANE image data format](https://sane-project.gitlab.io/standard/environment.html#image-data-format)

The canvas requests source-backed tiles of up to 256 × 256 display
samples. Zoomed-out tiles use independent per-axis steps. A source
footprint of up to 32 samples uses the arithmetic mean of the full
cell, including partial cells along the raster edges. Larger footprints
keep bounded sparse sampling, so fine patterns can still alias at
extreme reductions. The tile cache budget and native inspection stay
the same.

The cache keeps a few viewport-sized sets of tiles, with a ceiling of
576 tiles or 144 MiB of raster data per canvas. The hidden tab releases
its tiles and keeps its page and navigation state. The visible tile
plan starts near the center and has the same tile-count ceiling. For
a viewport larger than that ceiling can cover, the central tiles have
priority. The Qt window backing store and the kernel page cache are
separate from the tile budget.

Each canvas has one background tile request at a time and uses a 32 KiB
read buffer. It updates the visible plan after changes and cancels work
that falls outside the current plan. A page change or hide invalidates
work from the previous view. Reads check cancellation between groups.
A pending kernel read can finish before the task releases its page
reference. When the last reference is released, the existing job store
schedules removal of the raw file. The GUI thread handles interaction,
tile scheduling and painting.

## Verification

The focused GUI checks cover padded synthetic pages with all nine depth
and channel-layout combinations, native and low-zoom interpretation,
unchanged raw bytes, pointer anchoring, pan, scrolling, independent
tabs and unequal X and Y DPI. The native pixel check compares adjacent
source samples with adjacent display pixels at 100%, including a run
with 150% Qt scaling. A synthetic source of about 128 MB exercises
responsive zooming, bounded application memory and cancellation of
obsolete render requests. The virtual SANE workflow verifies that a
validated capture opens in the fitted view and is retained after a
failed or cancelled capture.

The installed Release window opened with an empty registry under KDE
Wayland and XWayland. Native desktop checks covered startup, while
image checks used synthetic data and the virtual backend.

```bash
ctest --test-dir build -R '^gui\.' --output-on-failure
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1.5 ./build/tests/gui/test-image-view zoomPanAndViewState nativePixels
```

The project owner accepted the phase 3.1 workflow on the Release
build. Mouse zoom to 10,000%, numeric zoom, panning, switching tabs and
automatic result display worked. The small zoom delay was acceptable.
A photo print looked less sharp than a scanned package insert. A
comparison of the same captured bytes with an external application
remains open until export is available. The renderer applies no
sharpening. Phase 3.3 adds source-based
[image diagnostics](IMAGE-DIAGNOSTICS.md) in Scan Result. The
[phase 3 acceptance report](PHASE-3-ACCEPTANCE.md) includes the
full milestone test suite.

# Flatbed preview and physical scan area

Choose a flatbed source and set **Preview resolution** under
**Settings → Scan preview**.
The initial setting is 100 dpi when supported, otherwise the nearest
available value. Discrete lists expose all positive values. Range
controls use the backend's native precision and quantization. Where
the backend exposes independent axis controls, the preview can use
separate X and Y settings. The application stores these preferences.
An applied scan profile can supply its own preview resolution.

Select **Preview** to acquire the available flatbed surface. The GUI
activates Scan Preview after image validation and the option restoration
attempt. The preview prefers a fast color mode advertised by the
scanner, then an ordinary color mode or the current mode. An incompatible
preview resolution causes a return to the original mode before
acquisition. The scanner supplies the preview's native samples. The
temporary mode and related settings are restored after capture.
Changing the final scan mode keeps the existing preview visible.

- Drag with the left mouse button to draw one rectangle. Drag its
  interior to move it, or use one of the eight handles to resize it.
- Use the middle button, or activate **Pan preview**, to move the view.
  Use the wheel to zoom around the pointer. Arrow keys move the
  selection by 0.1 mm, with Shift by 1 mm. Ctrl and the arrows scroll.
- Edit X, Y, Width and Height in millimeters for numeric placement.
  X and Y use the origin reported by the scanner. Reduce width or
  height first if the current size leaves no room to move an edge.
  Numeric entry also works before the first preview when the scanner
  supplies usable bounds.
- The solid outline is the selection. The dashed outline represents
  the safety margin inside the reachable area. The margin defaults
  to 1 mm on each side. Set it under **Advanced scanner settings →
  Geometry**. The output includes the margin and any outward
  quantization.
- **Scan** uses the main resolution. The result switches tabs after
  validation and confirmation if it replaces an unsaved scan.
  Return to Scan Preview to reuse the existing image and selection.
  **Clear area** uses the main scanner settings for an unrestricted
  scan with respect to the interactive selection.

The millimeter rulers track the image origin, scale and viewport.
They use the validated raster and both reported axis resolutions.
The zoom field displays up to two decimals and the area fields display
two decimals. The underlying coordinates and view state retain their
precision when the controls are refreshed or confirmed without an edit.
The selection itself stays in millimeters as the view changes. Old
previews remain visible as references when the device, source or
physical mapping changes. Their rulers and interactive overlay are
disabled. A stale selection must be cleared or replaced through a new
preview before it can drive another scan.

## Scanner options and coverage

The desired selection, selection expanded by the margin, accepted
device rectangle and delivered raster are kept distinct. Runtime
descriptors identify the four SANE edges. Writable range and word-list
constraints give the addressable surface. Pixel coordinates require
axis-specific DPI and readable geometry. Geometry changes resolve each
option against the latest snapshot. Expanding edges are attempted
before contractions. Rounding follows the outward direction on each
native grid, including a nonzero minimum and the last reachable step.
[SANE well-known options](https://sane-project.gitlab.io/standard/api.html#well-known-options)

The final read-back determines coverage. If a smaller device rectangle
still covers the selection, the status reports any lost margin. If
the selection itself would be clipped, the program tries the declared
full area and asks before scanning it if it covers the selection.
Otherwise the user must adjust or clear the selection. Resolution
changes that would affect a requested capture are reported. The
worker keeps the best-effort raster estimate before start, the final
frame parameters after start, and the dimensions derived from the
validated bytes. It also tries to read the geometry and resolution
during acquisition. The accepted millimeter rectangle and the raster
remain separate in the metadata.
[SANE raster parameters](https://sane-project.gitlab.io/standard/api.html#sane-get-parameters)

A smaller delivered raster can support a **nominal** mapping when
the backend reports the same millimeter coordinates and axis
resolutions before and after start, and the estimates support a
reduction. A wider scan line is supported when the estimate matches
the reported geometry and the started width fits the next small
binary alignment block. Extra columns never count toward coverage
outside the accepted rectangle. The rulers use the accepted near
edges and the delivered pixel count at the reported sample pitch. The interface labels the
physical coverage as approximate. The preview has no physical editors
if these facts do not support a mapping. The scan action then offers
a full flatbed capture with an explicit time and data warning.

A selected final capture checks the intersection of the reported
area and the raster-derived area against the selection and its
margin. A possible loss of the selected area keeps the previous
result. When a mappable flatbed raster falls short and the reported
limits allow a larger partial area, one automatic retry extends the
far edges by the measured loss and one pixel of rounding allowance.
The retry uses the same origin and resolution and must pass the same
coverage check. The safety margin is clipped to the scanner's
coordinate limits. A shortfall in the reachable margin is reported when
publishing the result. Coverage checks assume the reported origin and
DPI and do not measure where the optical scan starts on the platen.

After a successful retry and settings restoration, the connection
remembers the last effective corrected area. A later selection scan
reuses it when the scanner, source, resolution, mode, depth, selection,
safety margin and coordinate settings match. The temporary area goes
through the usual scanner read-back and final raster checks. If it
falls short, the saved correction is discarded. A single retry may
recover the current scan. A future scan can learn a new correction
from the original area, limiting repeated expansion across scans.

The program refreshes options after writes and records which options
were requested and which readable values changed indirectly. It reads
the options after capture and restores affected values using the
fresh descriptors. Source and mode dependencies are handled before
geometry, and expanding edges precede contractions. Fixed-point range
values that fall within half a declared step and resolve to the same
reachable grid point are equivalent. DPI values still require exact
read-back. SANE does not expose a generic getter for the automatic
state behind an option value.
[SANE option read-back](https://sane-project.gitlab.io/standard/api.html#sane-control-option)

Real restoration failures list the affected options or the unavailable
scanner state. The settings panel shows the actual read-back. A
validated preview is published even when restoration fails. A new
preview or reconnection is required for physical area editing after
an unresolved restoration. An acquisition failure preserves the
previous preview and selection.

## Verification

Run the focused GUI targets and the affected capture tests. The
synthetic cases exercise integer and fixed-point geometry, unsorted
word lists, unequal DPI, HiDPI transforms, mouse and numeric edits,
ruler movement, partial cells in reduced tiles and memory bounds.
Virtual SANE checks exercise preview and main DPI, the full area,
option read-back, failure and cancellation, rejected restoration,
changed source, and the larger-area confirmation.

The preview settings checks cover the dialog and its German labels,
legacy profiles, fast color, ordinary color, and a grayscale-only
fallback. They verify the original mode, depth and resolution after
preview and the same preview page and selection after a mode change.
One 100 dpi flatbed preview on the Brother system driver issued one
JPEG scan request, delivered RGB, restored True Gray at 300 dpi and
stayed visible when the final mode changed.

```bash
ctest --test-dir build -R '^(gui\.|scanner\.capture$)' --output-on-failure
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1.5 ./build/tests/gui/test-image-view physicalProjection nativePixels
```

For the opt-in native flatbed test, set `NANOSCAN_PHYSICAL_DEVICE`
privately to a known local native SANE device. The test selects 1200
dpi for the main scan, takes the 100-dpi preview, draws a small
interior selection, scans it and checks the actual DPI and option
read-back.

```bash
QT_QPA_PLATFORM=offscreen NANOSCAN_GUI_PHYSICAL=1 ./build/tests/gui/test-scanner-window physicalPreviewArea
```

### Native Brother backend findings

The [phase 0 descriptor comparison](feasibility/SCANNER-GEOMETRY.md#real-backend-descriptor-comparison)
recorded the native driver's declared maximum of approximately
211.90 × 355.60 mm. At 100 dpi the accepted full request was
211.88 × 355.57 mm. Those options stayed the same during acquisition.

| Request | Estimated before start | Frame after start and delivered |
| --- | ---: | ---: |
| Full at 100 dpi | 825 × 1391 px | 816 × 1145 px |
| Interior at 100 dpi, near (12.30, 18.70) mm | 106 × 101 px | 96 × 101 px |
| Same interior at 1200 dpi | 1281 × 1209 px | 1280 × 1209 px |
| Second interior at 1200 dpi, near (64.49, 73.19) mm | 1280 × 1209 px | 1280 × 1209 px |
| Graphical selection with margin at 1200 dpi | 1380 × 1309 px | 1392 × 1309 px |
| Origin selection with margin at 300 dpi | 1417 × 955 px | 1424 × 955 px |
| Compensated scan of the same selection at 300 dpi | 1437 × 982 px | 1440 × 982 px |

The two reference rectangles spanned about 27.10 × 25.60 mm. The reported
edges stayed fixed across resolution changes at the same position.
The delivered widths in these cases were multiples of 16. The
firmware's alignment rule and physical origin were not verified. The
graphical test showed that line alignment can increase the delivered
width as well as decrease it. The extra pixels in that test were
excluded from the coverage decision. The
full-height discrepancy appears once the backend starts the scan and
is far larger than raster rounding. The delivered full preview's
nominal extent is 207.26 × 290.83 mm at the reported 100 dpi. These
observations support using the delivered raster at the reported pitch
and show why the descriptor maximum cannot establish the optical
flatbed size.

On a fresh native session, the default `br-x` and `br-y` values
read back as approximately 211.9000 and 355.6000 mm. Writing them
returned 211.8806 and 355.5674 mm with the SANE inexact flag. Both
pairs denote the same reachable point on the respective descriptor
grid. The original implementation compared raw fixed-point words
and then rejected the preview. Exact recovery of the original
off-grid defaults was not offered by the backend.

The corrected workflow was verified with the native driver at 100
and 1200 dpi. The project owner confirmed all ten phase 3.2 personal
acceptance points, including the geometry and restoration correction.
Absolute physical coverage still requires independent measurement
with a measured reference. [Phase 3 acceptance](PHASE-3-ACCEPTANCE.md)

The [Release acceptance build](MAIN-WINDOW.md#build-and-run) contains
both the application and scanner worker. The full phase 3 milestone
test suite is recorded in the [phase 3 acceptance report](PHASE-3-ACCEPTANCE.md).

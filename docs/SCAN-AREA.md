# Flatbed preview and physical scan area

Choose a flatbed source and set **Preview resolution** in Scan settings.
The initial setting is 100 dpi when supported, otherwise the nearest
available value. Discrete lists expose all positive values. Range
controls use the backend's native precision and quantization. Where
the backend exposes independent axis controls, the preview can use
separate X and Y settings.

Select **Preview** to acquire the available flatbed surface. The GUI
activates Scan Preview after the capture and option restoration have
been validated. Preview never replaces the scan result. Both captures
use the existing worker, native samples and private job store. Preview
uses normal acquisition mode and applies no automatic tone correction
or sharpening. Manually selected backend image settings still apply.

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
  to 1 mm on each side and can be changed or switched off. The output
  includes the margin and any outward quantization.
- **Scan** uses the main resolution. The result switches tabs after
  validation and confirmation if it replaces an unsaved scan.
  Return to Scan Preview to reuse the existing image and selection.
  **Clear area** uses the main scanner settings for an unrestricted
  scan with respect to the interactive selection.

The millimeter rulers track the image origin, scale and viewport.
They use the validated raster and both reported axis resolutions.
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
validated raster is checked against the read-back and available DPI.
A preview with a questionable mapping is marked and shown without
physical rulers or graphical selection. A selected final capture
requires a usable mapping before replacing the result.

The program holds the previously displayed main settings while an
area capture is running. It refreshes after relevant writes and
before acquisition, then reads the actual options again before
restoring changes. Restoration checks a fresh snapshot and uses
readable values. SANE does not expose a generic getter for the
automatic-selection state behind an option value. A rejected restore
or lost connection is reported and the settings panel uses the
actual snapshot if available. A failed preview, including restoration
failure, keeps the previous preview and selection.

## Verification

Run the focused GUI targets and the affected capture tests. The
synthetic cases exercise integer and fixed-point geometry, unsorted
word lists, unequal DPI, HiDPI transforms, mouse and numeric edits,
ruler movement, partial cells in reduced tiles and memory bounds.
Virtual SANE checks exercise preview and main DPI, the full area,
option read-back, failure and cancellation, rejected restoration,
changed source, and the larger-area confirmation.

```bash
ctest --test-dir build -R '^(gui\.|scanner\.capture$)' --output-on-failure
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1.5 ./build/tests/gui/test-image-view physicalProjection nativePixels
```

For the opt-in physical test, set `NANOSCAN_PHYSICAL_DEVICE` privately
to a known local flatbed identifier and run the test below. It captures
a full preview and a small interior rectangle, and verifies reported
coverage against the delivered raster. A measured target is needed
to verify the physical origin and extent independently of the driver.

```bash
QT_QPA_PLATFORM=offscreen NANOSCAN_GUI_PHYSICAL=1 ./build/tests/gui/test-scanner-window physicalPreviewArea
```

On the available network flatbed, the eSCL path passed the full
preview and interior-area capture, including preview and selection
retention. The alternate driver returned a raster substantially
smaller than the reported area and did not restore all the original
settings. That path surfaced the restoration warning and kept the
previous preview. Absolute physical coverage with a measured target
remains open for personal acceptance.

The [Release acceptance build](MAIN-WINDOW.md#build-and-run) contains
both the application and scanner worker. The full phase 3 milestone
test suite is scheduled after phase 3.3.

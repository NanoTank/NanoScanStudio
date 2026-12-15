# Main window and desktop integration

The `nanoscanstudio` executable opens the Qt Widgets main window first.
The event loop then opens the last selected scanner directly if one is
stored. Scanner management starts discovery on request. With an empty
scanner registry the window stays ready for setup.

The scanner bar limits the selector to 500 logical pixels, with the
connection state immediately beside it. The left pane holds scan
settings and scrolls as available height shrinks. Advanced options
start collapsed and open inside an indented frame. The horizontal
splitter can be dragged or adjusted with the arrow keys while its
handle has focus.

Scan Preview and Scan Result are separate tabs with their own canvases
and left-aligned toolbars. Each view retains its zoom and image position.
The [image view](IMAGE-VIEW.md) fits a new validated scan to the result
tab and supports native pixel inspection and navigation. Scan Preview has
[physical rulers and area editors](SCAN-AREA.md). Preview resolution is
available under **Settings → Scan preview**. The safety margin is
under **Advanced scanner settings → Geometry**. Both views show
capture metadata below the image. Scan Result has a collapsible [diagnostics panel](IMAGE-DIAGNOSTICS.md) and
reserves controls for color, deskew, crop and comparison.

The permanent bar below the divider keeps Preview, Scan and Cancel on
the left and Discard, Open in and Save on the right. A flexible middle area
shows progress and status. On compact windows it moves below both
button groups. The [approved scan workflow](REQUIREMENTS.md#scan-workflow)
and [view and result state](ARCHITECTURE.md#preview-and-result-state)
define which result to keep. Preview is available for a connected
flatbed with known bounds. [Save](IMAGE-EXPORT.md) opens the export options
for the current result. The progress area and Cancel button also serve
the active export. [Open in](EXTERNAL-APPLICATIONS.md) hands the result to
one target application chosen in Settings.

Open **Manage scanners…** to discover devices, add them to the local
registry, select or rename them, remove entries, and retry a connection.
The settings panel shows options from the current SANE session and
refreshes them from device read-back after each change. Advanced
options remain collapsed by default. Standard SANE option identifiers
select localized names. Other options show their backend labels.
On the first connection NanoScan Studio prefers an advertised flatbed
source. It restores the last source accepted after a user selection for
each remembered scanner. If that source is unavailable, it prefers an
advertised flatbed and then a valid backend source. A preview or scan
transaction does not update the preference.
The scan-profile selector and its settings menu record and restore
scanner options, preview resolution, physical selection, margin and
export preferences as a unit. The result toolbar includes optional
scanner ICC assignment. [Scan profiles and color metadata](SCAN-PROFILES.md)
Fixed-point values use up to five decimal places, enough to round-trip
each native SANE word. After a successful scan, the
result tab displays pixel dimensions, sample depth, grayscale or RGB,
byte count and available per-axis resolution. Confirm replacement,
discard or closing when a result remains unsaved.

The application uses the active Qt platform plugin, desktop style, fonts,
themed icons and palette. Layouts use logical pixels. Qt handles display
scaling. The installed desktop entry and application window share the
ID `io.github.nanotank.NanoScanStudio`. The application embeds the
approved icon at its supplied sizes and installs the same sizes in the
`hicolor` theme for desktop launchers and taskbars. Qt's translation system loads
the embedded German catalog for German UI locales and uses the English
source strings otherwise. [Qt desktop entry association](https://doc.qt.io/qt-6/qguiapplication.html#desktopFileName-prop)

Window geometry and the splitter position are saved under
`MainWindow` using `QSettings`. The scanner registry
and selected entry are saved separately under `Scanners`. On Wayland,
window placement remains under compositor control.

The toolbar icons are embedded from the project owner's original
[SVG resources](../assets/icons/toolbar/README.md). The window and
button palettes select the light or dark artwork and refresh it
when the palette changes. Qt SVG renders the artwork directly.
The later AppImage must bundle the linked Qt SVG library.
[Qt SVG renderer](https://doc.qt.io/qt-6/qsvgrenderer.html)

## Build and run

The project uses Qt 6.4 or newer with Widgets, SVG and LinguistTools for the
window and Qt Test for its focused checks. The common project configure
step also needs the SANE development files for the scanner targets.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target nanoscanstudio
./build/bin/nanoscanstudio
```

The acceptance install contains both executables, the desktop entry and
its icons. It uses the host Qt and SANE libraries, platform plugins and
local scanner configuration. The German catalog and window icon are
embedded in the GUI executable.

```bash
cmake --install build --prefix "$PWD/build-preview-settings-acceptance"
./build-preview-settings-acceptance/bin/nanoscanstudio
```

## Verification

Run the layout and scanner integration checks with CTest.

```bash
ctest --test-dir build -R 'gui\.' --output-on-failure
```

The Qt Test target checks the selector width on a wide window, direct
editing of independent zoom values, stable action positions across tab
changes, progress placement on compact windows, keyboard operation,
and window and splitter persistence. The two canvases and the action
layout passed the focused checks, including a 150% scaling run.
Visual inspection used the German window at 1700 × 760 logical pixels
with a light palette and at 620 × 420 at 150% with a dark palette.
The installed desktop entry passed `desktop-file-validate`.

The [phase 2 acceptance report](PHASE-2-ACCEPTANCE.md) records the
accepted design and functional checks. The [phase 3.1 tests](IMAGE-VIEW.md#verification)
cover the image view and navigation.

# Main window and desktop integration

Phase 2.1 introduces the `nanoscanstudio` executable. It opens a
Qt Widgets window directly. The scanner controller and worker are
independent of this executable in this subphase. Device controls and
scan or export actions show their unavailable state. Setup, discovery
and the capture lifecycle enter the interface in phase 2.2.

The scanner bar limits the selector to 500 logical pixels, with the
connection state immediately beside it. The left pane holds scan
settings and scrolls as available height shrinks. Advanced options
start collapsed. The horizontal splitter can be dragged or adjusted
with the arrow keys while its handle has focus.

Scan Preview and Scan Result are separate tabs with their own canvases
and left-aligned toolbars. Each zoom field accepts a percentage and
retains its own value while switching tabs. Applying zoom requires the
image display in phase 3. Scan Preview reserves ruler strips and
controls for panning, selection, geometry, safety margin and preview
resolution. Scan Result reserves controls for diagnostics, color,
deskew, crop and comparison. Both canvases start empty.

The permanent bar below the divider keeps Preview, Scan and Cancel on
the left and Discard and Save on the right. A flexible middle area
shows progress and status. On compact windows it moves below both
button groups. The [approved scan workflow](REQUIREMENTS.md#scan-workflow)
and [view and result state](ARCHITECTURE.md#preview-and-result-state)
define the later behavior. Output options belong to the Save dialog.

The application uses the active Qt platform plugin, desktop style, fonts,
themed icons and palette. Layouts use logical pixels. Qt handles display
scaling. The installed desktop entry and application window share the
ID `io.github.nanotank.NanoScanStudio`. Qt's translation system loads
the embedded German catalog for German UI locales and uses the English
source strings otherwise. [Qt desktop entry association](https://doc.qt.io/qt-6/qguiapplication.html#desktopFileName-prop)

Window geometry, the splitter position and the advanced section state
are saved under `MainWindow` using `QSettings`. On Wayland, window
placement remains under compositor control.

## Build and run

The project uses Qt 6.4 or newer with Widgets and LinguistTools for the
window and Qt Test for its focused checks. The common project configure
step also needs the SANE development files for the scanner targets.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target nanoscanstudio test-main-window
./build/src/gui/nanoscanstudio
```

The phase 2.1 acceptance install uses the host Qt libraries and platform
plugins. Its German catalog is embedded in the binary. The desktop entry
is included for installation into the desktop's application search path.

```bash
cmake --install build --prefix "$PWD/build-gui-2.1-acceptance"
./build-gui-2.1-acceptance/bin/nanoscanstudio
```

## Verification

Run the focused GUI checks with CTest.

```bash
ctest --test-dir build -L gui-2.1 --output-on-failure
```

The Qt Test target checks the selector width on a wide window, direct
editing of independent zoom values, stable action positions across tab
changes, progress placement on compact windows, keyboard operation,
and window and splitter persistence. The two canvases and the action
layout passed the focused checks, including a 150% scaling run.
Visual inspection used the German window at 1700 × 760 logical pixels
with a light palette and at 620 × 420 at 150% with a dark palette.
The installed desktop entry passed `desktop-file-validate`.

The initial phase 2.1 Release build committed its first Wayland buffer
in 147 ms and became viewable through XWayland in 148 ms on KDE Plasma
with Qt 6.10.2. The revised Release build presented a window in a
targeted KDE Wayland check and left the scanner worker stopped. The
project owner accepted the initial window design and will review the
revision from the replacement Release build.

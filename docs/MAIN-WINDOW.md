# Main window and desktop integration

Phase 2.1 introduces the `nanoscanstudio` executable. It opens a
Qt Widgets window directly. The scanner controller and worker are
independent of this executable in this subphase. Device controls and
scan or export actions show their unavailable state. Setup, discovery
and the capture lifecycle enter the interface in phase 2.2.

The scanner bar shows the selected-device state and the places for
scanner management and application settings. The left pane groups
capture and output fields and scrolls as available height shrinks.
Advanced options start collapsed. The horizontal splitter can be
dragged or adjusted with the arrow keys while its handle has focus.
The preview pane provides a canvas, reserved ruler strips and controls
for future preview tools. Its empty state contains no scanner data or
sample image. The bottom bar shows scan actions and idle progress.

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

The Qt Test target checks large and compact layouts, disabled controls
and empty device choices, keyboard operation, window and splitter
persistence, and light and dark palette rendering. Visual inspection
used the German window at 1160 × 760 logical pixels and the compact
760 × 420 window at 150% scaling. The desktop entry passed
`desktop-file-validate`.

On the KDE Plasma desktop with Qt 6.10.2, the installed Release build
committed its first Wayland window buffer in 147 ms. The X11 window
became viewable through XWayland in 148 ms. Neither launch started a
scanner worker. The project owner's visual acceptance remains pending.

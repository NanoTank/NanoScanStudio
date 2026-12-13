# Phase 2 acceptance

The project owner accepted the phase 2.1 window and revised design.
Phase 2.2 connects that window to the scanner engine. The Release
acceptance build remains available for the owner's functional review.

## Verified

| Area | Evidence |
| --- | --- |
| Setup and reconnect | Virtual SANE tests exercised an empty registry, explicit discovery, multiple saved devices, rename and removal, restoration of the selected scanner, and direct connection with discovery disabled by the fixture. A blocked open left the event loop responsive and a retry reopened the device in a replacement worker. |
| Scanner options | Virtual tests checked standard and advanced controls, read-back of accepted values, dependent descriptor reloads, unsupported options, and a constrained array. |
| Capture and result | Virtual scans produced validated metadata and activated Scan Result. Tests checked determinate and indeterminate progress, cancellation, capture failure, retention of the previous result, and confirmation before replacement, discard or closing. Separate preview and result references remain available for phase 3. |
| Language and layout | English and German interface checks passed. The layout target covers compact and wide windows, keyboard operation, theme palettes, window settings, and independent view controls. |
| Startup and icon | A Release build with an empty registry became visible in 162 ms on KDE Wayland and 170 ms under XWayland. No scanner worker started in either first-launch check. The Wayland app ID matched the validated desktop entry. XWayland reported the window icon and the class declared in the desktop entry. All ten approved icon sizes are installed. |
| Physical scanner | A single local flatbed check exercised discovery, connection, capture, metadata validation and discard through the GUI. Temporary changes were limited to scan-session options. |

The full six-target production CTest suite ran once. Five targets
passed on that run. The layout target still looked up the advanced
settings container as a label. After the test was updated to look up
the container widget, the targeted rerun passed. The opt-in physical
check was run separately with the local SANE setup.

## Functional acceptance build

Run the Release acceptance build from the project directory.

```bash
./build-gui-2.2-acceptance/bin/nanoscanstudio
```

The directory includes the scanner worker beside the GUI executable,
the desktop entry and its icon files. It uses the host's Qt and SANE
runtime. A direct launch uses the existing local scanner registry and
SANE configuration. Use **Manage scanners** for first-time setup.

To run the same targeted hardware test from a development build with
a confirmed flatbed and the local SANE configuration, run only the
physical test case.

```bash
NANOSCAN_GUI_PHYSICAL=1 ./build/tests/gui/test-scanner-window physicalScanner
```

## Open checks

- The project owner's functional acceptance and visual confirmation of
  the icon in their desktop launcher remain pending.
- Additional desktop environments, native X11 sessions, other scanner
  backends and physical device loss remain compatibility checks.
- Image display, interactive preview and physical scan-area mapping
  enter phase 3. Saving and export enter phases 4 and 6.
- The [phase 1 hardware and resource follow-ups](PHASE-1-ACCEPTANCE.md#open-verification)
  remain applicable, including the Active Job Store filesystem checks
  planned for phase 9.

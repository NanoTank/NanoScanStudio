# External applications

**Settings → External applications** selects a single target. The list
shows available desktop applications that accept files or support desktop
activation. Choose an executable file manually for an application without a
desktop entry. A desktop entry is the appropriate choice for Flatpaks such
as GIMP. Selecting, changing or removing the target takes effect immediately.

**Open in** sits between **Discard** and **Save…** and shows the target's
icon after its label. The embedded symbol is used when the application
provides no available icon. The disabled button explains when the target or
result is missing or a handoff is already in progress.

The handoff uses the [same export pipeline](IMAGE-EXPORT.md) as Save with
lossless TIFF, native depth and any available DPI and ICC metadata. It
preserves the current result and its saved or unsaved state. The status area
shows export progress. Cancel is available until the application launch
begins. A launch is requested only after the export succeeds.

GIO reads the desktop launch arguments and passes the file through desktop
activation when supported, including to a running instance. An executable
chosen manually receives one local path argument. Flatpak targets get a
transient read grant through the desktop document portal before launch.
Launch needs the normal desktop session and working document portal for
Flatpak targets. With an executable launch, the operating system can
acknowledge process creation before the application has read the TIFF.
[GIO launch API](https://docs.gtk.org/gio/method.AppInfo.launch_uris_async.html)
[Flatpak document export](https://docs.flatpak.org/en/latest/flatpak-command-reference.html#flatpak-document-export)

## Temporary files

Each handoff uses a fresh owner-only subdirectory under NanoScan Studio's
handoff cache and a private TIFF. Cancellation or export failure removes the
staging directory. A finished TIFF remains available after launch, including
when a desktop activation reports an ambiguous failure. A failed manual
program start or failed portal setup removes the TIFF.

On startup the app asynchronously removes recognized handoff directories
that have been unchanged for at least seven days. It only removes its own
regular TIFF and staging files in validated private directories. A directory
with unrelated contents is left alone. There is no cleanup tied to the
lifetime of the launcher process. Use Save for a durable copy.

## Verification

The Release checks covered button order, icons and disabled tooltips, target
selection, changing to a manual executable, removing the target and launcher
failure. An already-running D-Bus fixture opened the TIFF after a delay.
The test compared its native 16-bit samples, dimensions and DPI against the
scan. It checked the result's saved and unsaved states and temporary file
retention. The cleanup check kept fresh files and unknown contents and
removed the expired fixture.

The virtual scanner checks exercised first connection while the backend
defaulted to ADF, independent preferences for two scanners, restart,
missing and rejected sources, and storing the driver's adjusted value.
The preview and Save workflows also passed their targeted checks.

```bash
ctest --test-dir build -R '^gui\.main-window$' --output-on-failure
(cd build/tests/gui && QT_QPA_PLATFORM=offscreen dbus-run-session -- ./test-scanner-window preferredScanSource externalHandoff externalHandoffCleanup previewAndPhysicalArea saveScanResult)
```

Installed Flatpak GIMP 3.2.6 read the TIFF through the real document portal
and reported the expected dimensions and 16-bit precision. The check used
a temporary GIMP profile, a synthetic scan and headless GIMP. The native
SANE capture path supplies no ICC profile. The handoff leaves the shared
TIFF encoder's verified ICC embedding enabled. Phase 4.3 verified the
embedded bytes after [manual scanner ICC assignment](SCAN-PROFILES.md#scanner-icc-profile).

The project owner personally accepted phase 4.2. The [phase 4 report](PHASE-4-ACCEPTANCE.md)
records the milestone checks.

```bash
(cd build/tests/gui && QT_QPA_PLATFORM=offscreen NANOSCAN_TEST_FLATPAK_GIMP=1 ./test-scanner-window flatpakGimpHandoff)
```

## Release acceptance build

The local Release installation includes the matching scanner worker and
desktop icon assets.

```bash
./build-external-app-4.2-acceptance/bin/nanoscanstudio
```

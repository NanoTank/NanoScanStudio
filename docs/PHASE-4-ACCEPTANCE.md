# Phase 4 acceptance

| Phase | Acceptance and verification |
| --- | --- |
| 4.1 Image export | Personally accepted by the project owner. The external comparison found identical PNG and TIFF RGB samples and minor JPEG deviations. [Image export](IMAGE-EXPORT.md#personal-acceptance-in-gimp) |
| 4.2 External application handoff | Personally accepted by the project owner. The checks covered handoff to a running application, Flatpak GIMP and the per-scanner source preference. [External applications](EXTERNAL-APPLICATIONS.md) |
| 4.3 Scan profiles and scanner ICC assignment | Personally accepted by the project owner. The requested follow-up adds one default profile per scanner, automatically applied after the startup connection. [Scan profiles](SCAN-PROFILES.md) |

## Production verification

The full Release CTest suite ran once. All eight targets passed. The run
included protocol, scanner controller, SANE session, capture, main window,
scanner workflow, image view and export checks.

The scanner workflow created, renamed, duplicated, updated and deleted
profiles. It reloaded a saved profile on restart and applied it to a
virtual scanner. A second backend configuration exposed 8-bit depth in
place of 16-bit. The profile reported the difference and applied compatible
settings including main resolution and the physical area. The export
preference check restored TIFF, uncompressed output and the selected folder.
An assigned scanner ICC attachment survived Save and handoff byte for byte.
The handoff fixture used an already-running D-Bus receiver. The native
TIFF samples, dimensions and DPI matched the scan. The suite also checked
PNG and TIFF sample round trips and JPEG output.

A separate run with the desktop document portal verified TIFF handoff to
Flatpak GIMP 3.2.6. Headless GIMP read the synthetic scan at the expected
dimensions and 16-bit precision. The installed Release GUI started its
matching scanner worker using the virtual SANE backend.

The full run's 201,326,592-byte synthetic RGB16 source exported to PNG in
4.2 s. Sampled anonymous resident memory increased by 528,384 bytes.
The longest observed interval of the 5 ms event timer was 11 ms.

The standard-profile follow-up passed targeted checks for changing and
clearing the default, keeping it distinct from manual selection, restoring
settings after a restart, reporting a depth mismatch, and removing
associations when a profile is deleted. Two separate starts of the installed
Release GUI with virtual SANE applied the default and started the matching
scanner worker without capturing a scan. The updated Release build includes
the follow-up.

```bash
dbus-run-session -- ctest --test-dir build --output-on-failure --parallel 1
```

## Multiple-scan feasibility

The native Brother MFC-9142CDN backend reported four modes. It exposed no
separate exposure, integration time, gain or gamma control. The 24-bit RGB
mode had inactive brightness and contrast. Changes to the active controls
in grayscale and black-and-white modes were read back, and the original
values were restored. The check stopped before acquisition. Effective
tonal improvement from exposure bracketing remains unmeasured.
[Mode-by-mode findings and roadmap gate](feasibility/PHOTO-QUALITY.md#exposure-bracketing-check)

## Release acceptance build

The local Release installation includes the scanner worker and icons.
Profile application was validated with virtual scanner configurations.
Manual ICC assignment establishes a matching channel layout but does not
calibrate the physical scanner. ICC transforms and calibration are deferred.

```bash
./build-scan-profiles-4.3-acceptance/bin/nanoscanstudio
```

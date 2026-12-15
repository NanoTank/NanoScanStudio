# NanoScan Studio 1.0.0

[Deutsch](RELEASE-NOTES-1.0.0.de.md)

NanoScan Studio digitizes photos and documents locally on Linux. The first
release includes a full-flatbed preview, millimeter-based scan area selection,
native-depth capture, histograms and clipping indicators. It saves PNG,
TIFF, JPEG and single- or multipage PDF, supports scanner ICC profiles and
saved scan settings, and can send lossless TIFF to an external application.
The interface is available in English and German.

## Download and requirements

`NanoScanStudio-1.0.0-x86_64.AppImage` requires Linux x86_64, glibc 2.39 or
later, and system SANE with a backend for your scanner. Verify the SHA-256
checksum and mark the AppImage executable before starting it.
[AppImage guide](APPIMAGE.md)

The matching project and third-party sources accompany the AppImage as
`NanoScanStudio-1.0.0-source.tar.gz` and
`NanoScanStudio-1.0.0-x86_64-third-party-sources.tar.gz`.
[License notices](../THIRD_PARTY_NOTICES.md)

## Tested environments and limitations

- The release candidate was checked on Ubuntu 26.04 with KDE Plasma under
  Wayland and XWayland. On Ubuntu 24.04, testing covered offscreen startup
  in the build container. Standalone Xorg, other distributions and other
  desktop environments remain untested.
- The window can show the wrong icon under KDE Wayland.
- The project owner has yet to confirm scanner reconnection after forced
  worker termination.
- Absolute optical coverage of the selected scan area has yet to be
  measured independently.
- Optional multi-sampling reduces measured noise. The project owner observed
  no visible quality gain. One scan pass is the default.

[Changelog](../CHANGELOG.md)

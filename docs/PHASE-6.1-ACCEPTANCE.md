# Phase 6.1 AppImage acceptance

Phase 6.1 starts at the merged baseline
`184b75bd185448937e5f18f10b0c98ccf46f19b23659cfbd67791dfd5626648d`.
The [multi-sampling milestone report](PHASE-5-MULTI-SAMPLING-ACCEPTANCE.md)
records the owner's personal acceptance of Phase 5.2, the reported lack
of visible improvement from multi-sampling and the open worker
reconnection check.

## Package checks

The Noble build used the pinned Ubuntu snapshot and Qt 6.4.2.
Two independent build directories produced byte-identical AppImages.
The local acceptance package is 25,467,384 bytes. Its accompanying
SHA-256 file passed verification.

The AppImage mounted and started as a regular user from a different
working directory. On Ubuntu 26.04 under KDE Plasma, the native Wayland
window sent the expected application ID and the XWayland window class
matched the desktop entry. Desktop validation, both toolbar icon
palettes, the packaged German translation and the English interface
were checked. The package also started offscreen in the pinned Ubuntu
24.04 container through extract-and-run. Standalone Xorg, other desktop
environments and other distributions await verification.

The extracted worker completed discovery, option read-back and a
59 × 59 capture through the host's virtual SANE backend. The library
audit found its Qt Core search path inside the bundle and its libsane
on the host. The package contains the Qt SVG libraries and plugins,
two application binaries, the platform plugins, codecs, translation,
icons, desktop entry and licensing inventory. The host dependency
check resolved the libraries for all bundled ELF files.

## Brother LAN and GIMP

The packaged worker discovered and connected to the existing Brother
MFC-9142CDN LAN device. A single flatbed capture in `24bit Color` used a
window of approximately 20 × 20 mm at 300 dpi. The driver produced a
208 × 211 RGB8 raster. The lossless PNG and external-handoff TIFF
contained identical decoded samples and resolution. Flatpak GIMP
3.2.6 opened the TIFF through the desktop document portal. Discovery,
capture, export and handoff completed in 29.64 seconds.

The existing driver INIs remained byte-identical. The driver used the
existing `compression=1` setting and therefore the `C=RLENGTH` request.
Earlier research observed full uncompressed YCbCr 4:4:4 data with this
setting on the device. Direct confirmation of the `C=NONE` configuration
remains open. The [AppImage guide](APPIMAGE.md#system-sane-and-brother-color-mode)
documents the manual INI option.

The project owner later downloaded the Phase 6.1 AppImage built by
GitHub Actions and successfully started it. The
[Phase 6.2 report](PHASE-6.2-ACCEPTANCE.md) records the release preparation
and outstanding checks.

# Phase 6.2 release acceptance

Release 1.0.0 was prepared from `7dcffc5cd16266554cb40d810bc24ae20aa6120a2f5fcd58fd848280dd229014`.
The project owner completed personal functional acceptance and confirmed
that the Phase 6.1 AppImage downloaded from GitHub Actions started
successfully. The [Phase 6.1 report](PHASE-6.1-ACCEPTANCE.md) records the
desktop, packaging and scanner checks. Phase 6.2 reused the existing
hardware and image-quality evidence.

## Verification

- The complete production Release CTest suite passed once on Ubuntu 26.04
  x86_64 in an isolated D-Bus session. All 9 targets passed in 58.05 seconds.
  The run used virtual scanner backends and included the independent qpdf
  checks. The opt-in physical scanner and Flatpak GIMP checks were omitted.
- The Phase 6.1 AppImage checksum and bundled component inventory were
  checked. The package recipe now includes referenced license texts even
  when the Ubuntu notices end their filenames with a period.
- The manual GitHub Actions workflow prepares the AppImage checksum and
  both source archives. The project archive uses the exact build commit.
  The source packaging script was run separately with the Phase 6.1
  inventory. It retrieved all 19 matching Ubuntu source packages from
  the signed snapshot and archived them with four SHA-256-verified
  runtime source archives.

## Known limitations and distribution

- The window may show a wrong icon under KDE Wayland. The project owner
  has yet to confirm reconnection after forced worker termination.
- The absolute optical coverage of the selected scan area has yet to be
  independently measured. Earlier checks used the device coordinates and
  delivered pixel dimensions.
- Multi-sampling reduces measured noise. The project owner observed no
  visible quality gain and one pass remains the default.
- The AppImage needs Linux x86_64, glibc 2.39 or later, and a system SANE
  backend. Phase 6.1 covered Ubuntu 26.04 with KDE Plasma on Wayland and
  XWayland and offscreen startup in the Ubuntu 24.04 build container.
  Standalone Xorg, other desktops and other distributions were untested.

The final `NanoScanStudio-1.0.0-x86_64.AppImage` and its accompanying files
await the manual GitHub Actions run on the merged commit. The AppImage
guide lists the files to publish together and the required source access.
[AppImage distribution](APPIMAGE.md#manual-github-actions-build)

[English release notes](RELEASE-NOTES-1.0.0.md) ·
[Deutsche Versionshinweise](RELEASE-NOTES-1.0.0.de.md)

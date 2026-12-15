# Changelog

## 1.0.0

- Established the NanoScan Studio project in phase 0.1, with bilingual
  project overviews, product requirements, a feasibility roadmap, and
  development and testing guidelines.
- Set the project license to `GPL-3.0-or-later` and documented the handling
  of third-party components and project branding.
- Completed phase 0 feasibility and accepted direct libsane, an asynchronous
  scanner worker, bounded control messages and private job storage. Recorded
  the photo-quality findings, open checks and scanner-engine subphases.
- Added the headless scanner controller, worker executable and bounded
  version 1 control protocol with targeted CTest coverage in phase 1.1.
- Added worker-owned SANE device sessions, dynamic option snapshots and
  validated option changes with read-back in phase 1.2.
- Added bounded native-depth capture, private disk-backed job files, and
  asynchronous page validation in phase 1.3.
- Added asynchronous scan cancellation, timeout escalation, and direct
  reconnection to known devices in phase 1.4.
- Added the native Qt Widgets main window with a resizable preview layout,
  desktop integration, English and German interface text, and saved
  window settings in phase 2.1.
- Revised the phase 2.1 layout after visual review with separate preview
  and result tabs, independent zoom fields, and a permanent action bar.
- Connected the main window to the scanner controller in phase 2.2
  for scanner management, dynamic hardware options, scan progress and
  cancellation, and validated result retention and discard.
- Added the approved application icon to the window and desktop integration.
- Added fitted and native-pixel scan display, independent zoom and pan,
  and asynchronous bounded rendering in phase 3.1.
- Full-flatbed preview with independent resolution, millimeter rulers,
  a single editable physical scan area and a configurable safety margin
  in phase 3.2.
- Verification and restoration of temporary scanner settings, with
  outward geometry rounding and bounded area averaging for reduced views.
- Corrected native flatbed preview geometry and option restoration when
  the delivered raster is smaller than the reported area. The native
  Brother path was checked with a 100-dpi preview and a 1200-dpi area scan.
- Added a collapsible histogram and clipping panel in Scan Result.
  Background analysis counts native grayscale and RGB samples, with
  full 16-bit precision when available.
- Added asynchronous PNG, TIFF and JPEG export with a bilingual Save
  dialog, configurable compression and depth, DPI and ICC preservation,
  overwrite confirmation and a saved state in the result view.
- Added lossless TIFF handoff to a configured desktop application or
  executable, including Flatpak file sharing and delayed cleanup.
- Prefer the flatbed on first connection and restore each scanner's
  last driver-confirmed source selected by the user.
- Added local scan profiles for scanner, preview, scan area and export
  settings, with a warning when the connected scanner cannot match them.
- Added assignment and removal of an RGB or grayscale scanner ICC profile
  on the result. PNG, TIFF, JPEG and external TIFF handoff can carry it.
- Added one optional default scan profile per scanner, applied after the
  scanner connects at application startup.
- Added single-page and multipage PDF export with lossless compression,
  optional JPEG, physical page sizes and per-page ICC profiles.
- Added an on-demand PDF page list with thumbnails, manual scan
  collection, reordering, orthogonal rotation and removal.
- Recovered selected flatbed scans lost to a measurable raster shortfall
  by retrying once with a larger area and checking the delivered coverage.
- Reuse a verified flatbed area correction for repeated scans with matching
  settings in the same scanner connection.
- Move preview resolution to application settings and the safety margin to
  advanced geometry. Prefer a native fast color mode for previews and restore
  the scanner's final capture settings afterward.
- Added same-setting multi-sampling with subpixel registration, local
  consistency checks and disk-backed 16-bit averaging.
- Added one, three and five scan passes to flatbed scan settings and
  profiles, with automatic sequencing, cancellable processing and recovery
  from retained captures. Multi-scan results use the regular image and PDF
  export paths and lossless TIFF handoff.
- Added a reproducible Linux x86_64 AppImage with Qt SVG, the scanner
  worker, system SANE integration and a consistent desktop icon ID.
- Prepared the final AppImage, SHA-256 checksum and matching project and
  third-party source archives for distribution.

[Release notes](docs/RELEASE-NOTES-1.0.0.md) ·
[Versionshinweise](docs/RELEASE-NOTES-1.0.0.de.md)

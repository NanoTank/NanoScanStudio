# NanoScan Studio

[Deutsch](README.de.md)

NanoScan Studio is an independent open-source scanner project for Linux. It
aims to make precise photo digitization and everyday document scanning fast,
reliable, and easy to use. The planned workflow is to open the application,
preview the original, select the scan area, scan, optionally deskew, and save.

**Status** — The scanner engine provides direct SANE sessions, dynamic
options, validated native-depth capture into private job files,
cancellation and controlled reconnection. The
[Qt Widgets main window](docs/MAIN-WINDOW.md) manages remembered scanners
and their available options. The [result view](docs/IMAGE-VIEW.md) shows
validated scans with zoom, pan and capture metadata. Phase 3.2 adds
[full-flatbed preview and physical scan-area selection](docs/SCAN-AREA.md),
with separate preview DPI, millimeter rulers, numerical entry and a
configurable safety margin. The result view also offers
[source-based histograms and clipping indicators](docs/IMAGE-DIAGNOSTICS.md).
[Image export](docs/IMAGE-EXPORT.md) adds background saving to PNG, TIFF and
JPEG with native sample depth where supported and a warning before conversion.
[Open in](docs/EXTERNAL-APPLICATIONS.md) hands the result to one configured
application, including Flatpak targets. The app remembers the last
user-selected scan source accepted by each scanner.
[Scan profiles](docs/SCAN-PROFILES.md) restore saved scanner and export
settings on request. The result view can attach a matching scanner ICC
profile without changing the samples.
[PDF export](docs/PDF-EXPORT.md) saves a single scan or an ordered set of
pages at the physical size indicated by the scan resolution.
[Multi-sampling](docs/MULTI-SAMPLING.md) automatically acquires three or
five same-setting flatbed scans and aligns and averages them for a 16-bit
result. A local command-line tool also processes existing scans.

## Planned capabilities

- A native Qt 6 Widgets interface for Linux x86_64, with KDE Plasma as the
  preferred desktop and support for Wayland and X11.
- Support for suitable SANE-compatible USB and network scanners. The
  application opens remembered devices directly where the backend permits
  and keeps the interface responsive when a scanner is offline.
- A zoomable preview with millimeter coordinates, precise scan area selection,
  outward rounding, and a configurable safety margin.
- High-resolution capture at the device's available bit depths, optional
  deskewing, and export to PNG, TIFF, JPEG, and single- or multi-page PDF.
- Fully local processing. The current result stays available for inspection
  and repeated saving. Its source data is released when the result is
  discarded, replaced or the application closes. Exported files remain
  where the user saved them.

The scope is scanning and export. Document management, scan history, photo
cataloging, cloud integration, and AI processing are outside the project scope.

A reproducible [AppImage recipe](docs/APPIMAGE.md) packages the GUI and scanner worker for Linux x86_64.

## Project documentation

- [Requirements](docs/REQUIREMENTS.md)
- [Architecture and feasibility work](docs/ARCHITECTURE.md)
- [Roadmap and acceptance criteria](docs/ROADMAP.md)
- [Development workflow](docs/DEVELOPMENT.md) and [testing](docs/TESTING.md)
- [Contributing](CONTRIBUTING.md) and [changelog](CHANGELOG.md)

## License

NanoScan Studio is licensed under `GPL-3.0-or-later`. Commercial use,
modification, and redistribution are permitted under the applicable GPL terms.
See the [license text](LICENSE), [third-party notices](THIRD_PARTY_NOTICES.md),
and [name and logo policy](TRADEMARKS.md).

# NanoScan Studio

[Deutsch](README.de.md)

NanoScan Studio is an independent open-source scanner project for Linux. It
aims to make precise photo digitization and everyday document scanning fast,
reliable, and easy to use. Preview the original, select the scan area, scan,
and save or send the result to an external application.

The scanner engine provides direct SANE sessions, dynamic
options, validated native-depth capture into private job files,
cancellation and controlled reconnection. The
[Qt Widgets main window](docs/MAIN-WINDOW.md) manages remembered scanners
and their available options. The [result view](docs/IMAGE-VIEW.md) shows
validated scans with zoom, pan and capture metadata.
[full-flatbed preview and physical scan-area selection](docs/SCAN-AREA.md),
offer separate preview DPI, millimeter rulers, numerical entry and a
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

## AppImage 1.0.0

`NanoScanStudio-1.0.0-x86_64.AppImage` requires Linux x86_64, glibc 2.39
or later, and system SANE with a backend for your scanner. See the
[AppImage guide](docs/APPIMAGE.md) for setup and the
[release notes](docs/RELEASE-NOTES-1.0.0.md) for tested environments and
known limitations.

The scope is scanning and export. Document management, scan history, photo
cataloging, cloud integration, and AI processing are outside the project scope.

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

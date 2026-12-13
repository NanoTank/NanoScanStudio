# NanoScan Studio – Toolbar icons

Original SVG line icons, 24 × 24 viewBox, stroke width 1.8, rounded ends.
Two palettes: `light/` for light backgrounds and `dark/` for dark backgrounds.
No system theme dependency, external fonts or raster assets.

## Qt integration
Import the assets and `toolbar-icons.qrc` into the project; register the resource with CMake. Use `:/nanoscan/icons/light/scan.svg` or `:/nanoscan/icons/dark/scan.svg` etc. Choose the palette based on actual toolbar/button background lightness, and refresh icons on palette changes. Ensure SVG rendering support is included in the eventual AppImage. Preserve Qt disabled and checked states, accessible labels and tooltips. Use icons directly, not merely as fallbacks. For Open in, use the actual target application's icon when available; `open-external.svg` is the fallback. No need to add deferred functions just because icons exist.

## Mapping
- `preview.svg`: Vorschau
- `scan.svg`: Scannen
- `cancel.svg`: Abbrechen
- `save.svg`: Speichern
- `discard.svg`: Verwerfen
- `zoom-in.svg`: Vergrößern
- `zoom-out.svg`: Verkleinern
- `zoom-fit.svg`: Einpassen
- `zoom-actual.svg`: 100 %
- `histogram.svg`: Histogramm
- `settings.svg`: Einstellungen
- `scanner.svg`: Scanner verwalten
- `crop.svg`: Zuschneiden
- `deskew.svg`: Begradigen
- `color.svg`: Farbmanagement
- `open-external.svg`: Öffnen in
- `pan.svg`: Verschieben
- `clear-area.svg`: Auswahl löschen
- `compare.svg`: Vergleichen

Prepared for inclusion in NanoScan Studio under its GPL-3.0-or-later project license; project owner approval before publication.

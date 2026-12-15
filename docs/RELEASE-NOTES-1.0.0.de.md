# NanoScan Studio 1.0.0

[English](RELEASE-NOTES-1.0.0.md)

NanoScan Studio digitalisiert Fotos und Dokumente lokal unter Linux. Die
erste Version bietet eine Vorschau des gesamten Flachbetts, eine
Scanbereichsauswahl in Millimetern, Erfassung in nativer Farbtiefe, Histogramme und
Clipping-Anzeigen. Sie speichert PNG, TIFF, JPEG und ein- oder mehrseitige
PDFs, unterstützt Scanner-ICC-Profile und speicherbare Scaneinstellungen
und kann verlustfreie TIFF-Dateien an eine externe Anwendung übergeben.
Die Oberfläche ist auf Deutsch und Englisch verfügbar.

## Download und Voraussetzungen

`NanoScanStudio-1.0.0-x86_64.AppImage` benötigt Linux x86_64, glibc ab 2.39
und systemseitiges SANE mit einem Backend für den Scanner. Vor dem Start
die SHA-256-Prüfsumme prüfen und das AppImage ausführbar machen.
[AppImage-Anleitung](APPIMAGE.md)

Die passenden Projekt- und Fremdquellen liegen dem AppImage als
`NanoScanStudio-1.0.0-source.tar.gz` und
`NanoScanStudio-1.0.0-x86_64-third-party-sources.tar.gz` bei.
[Lizenzhinweise](../THIRD_PARTY_NOTICES.md)

## Geprüfte Umgebungen und Einschränkungen

- Der Release-Kandidat wurde unter Ubuntu 26.04 mit KDE Plasma unter Wayland
  und XWayland geprüft. Unter Ubuntu 24.04 wurde der Offscreen-Start im
  Build-Container geprüft. Eigenständiges Xorg, andere Distributionen und
  weitere Desktop-Umgebungen sind ungeprüft.
- Unter KDE Wayland kann das Fenster ein falsches Icon anzeigen.
- Die Wiederverbindung nach erzwungenem Worker-Abbruch ist vom
  Projektinhaber noch nicht abschließend bestätigt.
- Die absolute optische Abdeckung des ausgewählten Scanbereichs wurde
  nicht unabhängig vermessen.
- Optionaler Mehrfachscan reduziert das Rauschen messbar. Der
  Projektinhaber stellte keinen sichtbaren Qualitätsgewinn fest. Ein
  Scandurchgang ist die Voreinstellung.

[Änderungsprotokoll](../CHANGELOG.md)

# NanoScan Studio

[English](README.md)

NanoScan Studio ist ein eigenständiges Open-Source-Scannerprojekt für Linux.
Es soll präzise Fotodigitalisierung und alltägliches Dokumentenscannen
schnell, zuverlässig und komfortabel machen. Erstellen Sie eine Vorschau,
wählen Sie den Scanbereich und scannen Sie. Anschließend können Sie das
Ergebnis speichern oder an eine externe Anwendung übergeben.

Die Scanner-Engine unterstützt direkte SANE-Gerätesitzungen,
dynamische Optionen, validierte Bilderfassung in nativer Farbtiefe mit
privaten Auftragsdateien, Scanabbruch und kontrollierte Wiederverbindung.
Das [Qt-Widgets-Hauptfenster](docs/MAIN-WINDOW.md) verwaltet gespeicherte
Scanner und deren verfügbare Optionen. Die [Ergebnisansicht](docs/IMAGE-VIEW.md)
zeigt validierte Scans mit Zoom, Verschieben und Aufnahmemetadaten.
[Flachbettvorschau und physische Bereichsauswahl](docs/SCAN-AREA.md)
bieten eine separate Vorschauauflösung, Millimeterlineale, numerische
Eingabe und einen konfigurierbaren Sicherheitsrand. Die Ergebnisansicht bietet außerdem
[Histogramme und Clipping-Indikatoren aus den Quelldaten](docs/IMAGE-DIAGNOSTICS.md).
Der [Bildexport](docs/IMAGE-EXPORT.md) speichert PNG, TIFF und JPEG im
Hintergrund, erhält die native Farbtiefe in geeigneten Formaten und zeigt
Konvertierungen vor dem Speichern an.
[Öffnen in](docs/EXTERNAL-APPLICATIONS.md) übergibt das Ergebnis an eine
konfigurierte Anwendung, auch an Flatpaks. NanoScan Studio merkt sich
pro Scanner die zuletzt vom Benutzer gewählte und vom Treiber bestätigte
Scanquelle.
[Scanprofile](docs/SCAN-PROFILES.md) stellen gespeicherte Scanner- und
Exporteinstellungen auf Anfrage wieder her. In der Ergebnisansicht lässt
sich ein passendes Scanner-ICC-Profil zuweisen. Die Bildwerte bleiben dabei
erhalten.
Der [PDF-Export](docs/PDF-EXPORT.md) speichert einen einzelnen Scan oder
eine geordnete Seitenfolge in der aus der Scanauflösung berechneten
physischen Größe.
[Multi-Sampling](docs/MULTI-SAMPLING.md) erfasst automatisch drei oder fünf
gleich eingestellte Flachbettscans, richtet sie aus und mittelt sie zu
einem 16-Bit-Ergebnis. Ein lokales Kommandozeilenwerkzeug verarbeitet auch
vorhandene Scans.

## AppImage 1.0.0

`NanoScanStudio-1.0.0-x86_64.AppImage` benötigt Linux x86_64, glibc ab 2.39
und systemseitiges SANE mit einem Backend für den Scanner. Die
[AppImage-Anleitung](docs/APPIMAGE.md) beschreibt die Einrichtung. Die
[Versionshinweise](docs/RELEASE-NOTES-1.0.0.de.md) nennen geprüfte
Umgebungen und bekannte Einschränkungen.

Der Projektumfang umfasst Scannen und Export. Dokumentenverwaltung,
Scan-Historie, Fotokataloge, Cloud-Anbindung und KI-Verarbeitung sind
ausgeschlossen.

## Projektdokumentation

- [Anforderungen](docs/REQUIREMENTS.md)
- [Architektur und Machbarkeitsprüfung](docs/ARCHITECTURE.md)
- [Roadmap und Abnahmekriterien](docs/ROADMAP.md)
- [Entwicklungsablauf](docs/DEVELOPMENT.md) und [Teststrategie](docs/TESTING.md)
- [Beiträge](CONTRIBUTING.md) und [Änderungsprotokoll](CHANGELOG.md)

## Lizenz

NanoScan Studio steht unter `GPL-3.0-or-later`. Kommerzielle Nutzung,
Weiterentwicklung und Weitergabe sind unter den geltenden GPL-Bedingungen
zulässig. Siehe [Lizenztext](LICENSE), [Hinweise zu Fremdkomponenten](THIRD_PARTY_NOTICES.md)
und [Namens- und Logo-Richtlinie](TRADEMARKS.md).

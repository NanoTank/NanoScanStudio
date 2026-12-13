# NanoScan Studio

[English](README.md)

NanoScan Studio ist ein eigenständiges Open-Source-Scannerprojekt für Linux.
Es soll präzise Fotodigitalisierung und alltägliches Dokumentenscannen
schnell, zuverlässig und komfortabel machen. Im geplanten Ablauf öffnet der
Benutzer das Programm, erstellt eine Vorschau, wählt den Scanbereich, scannt,
begradigt bei Bedarf und speichert das Ergebnis.

**Stand** — Die Scanner-Engine unterstützt direkte SANE-Gerätesitzungen,
dynamische Optionen, validierte Bilderfassung in nativer Farbtiefe mit
privaten Auftragsdateien, Scanabbruch und kontrollierte Wiederverbindung.
Phase 2.1 ergänzt das [Qt-Widgets-Hauptfenster](docs/MAIN-WINDOW.md) mit
getrennten Reitern für Scanvorschau und Scanergebnis und einer dauerhaft
sichtbaren Aktionsleiste. Phase 2.2 verbindet es mit der Scanner-Engine.

## Geplante Funktionen

- Native Qt-6-Widgets-Oberfläche für Linux x86_64. KDE Plasma ist die
  bevorzugte Desktop-Umgebung. Wayland und X11 werden berücksichtigt.
- Unterstützung geeigneter SANE-kompatibler USB- und Netzwerkscanner. Die
  Anwendung soll gespeicherte Geräte direkt öffnen, sofern das Backend dies
  erlaubt, und bei ausgeschaltetem Scanner bedienbar bleiben.
- Zoombare Vorschau mit Millimeterkoordinaten, präziser Bereichsauswahl,
  Rundung nach außen und konfigurierbarem Sicherheitsrand.
- Hochauflösende Scans mit den Farbtiefen des Geräts, optionale Begradigung
  und Ausgabe als PNG, TIFF, JPEG sowie ein- und mehrseitiges PDF.
- Vollständig lokale Verarbeitung. Scandaten bleiben auf den laufenden
  Auftrag beschränkt und werden nach dem Speichern oder Verwerfen
  freigegeben. Exportierte Dateien bleiben am gewählten Speicherort.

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

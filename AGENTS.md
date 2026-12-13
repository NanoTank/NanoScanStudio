# Verbindliche Entwicklungsregeln

Diese Regeln gelten für NanoScan Studio in allen Phasen. Der freigegebene
Projektumfang und die Abnahmekriterien stehen in der [Roadmap](docs/ROADMAP.md).

## Entwicklungsorganisation

- In klar abgegrenzten Phasen und Teilphasen arbeiten. Jede abschließen mit
  Implementierung im vereinbarten Umfang, angemessener Prüfung, Dokumentation,
  Commit, vorgesehenem Push und Bereinigung.
- Den Umfang nur nach Abstimmung erweitern. Künftige Funktionen erst in ihrer
  vorgesehenen Phase implementieren. Funktionierende Komponenten nur bei
  begründetem Bedarf überarbeiten.
- Architekturentscheidungen nachvollziehbar dokumentieren. Technische
  Unsicherheiten und ungeprüfte Annahmen ausdrücklich kennzeichnen.
- Reproduzierbare Builds und sauberen, wartbaren, verständlichen Quellcode
  sicherstellen. Abhängigkeiten auf das erforderliche Minimum beschränken.
- Projektdokumentation in Markdown pflegen. Die englische und die deutsche
  Projektübersicht bei Änderungen ihres gemeinsamen Inhalts synchron halten.

## Datenschutz und Git-Identität

- Die einzige öffentliche Entwickleridentität für NanoTank-Arbeit ist
  `NanoTank <2279938+NanoTank@users.noreply.github.com>`. Ursprüngliche
  Upstream-Autoren, ihre Urheberangaben und technisch notwendige
  GitHub-Dienstidentitäten erhalten.
- Keine Klarnamen, privaten E-Mail-Adressen, Kontaktdaten, Wohnanschriften,
  persönlichen Benutzernamen, Rechnerkennungen, identifizierenden lokalen
  Pfade, Zugangsdaten, privaten Serverinformationen, persönlichen
  Konfigurationen oder privaten Scans offenlegen. Das gilt auch für
  Git-Metadaten und -Nachrichten, Dokumentation, Kommentare, Logs, Tests,
  Medien, Pakete, Artefakte und öffentliche Kommunikation. Befunde ohne
  private Rohwerte dokumentieren.
- Vor jedem Commit und Push `git var GIT_AUTHOR_IDENT` und
  `git var GIT_COMMITTER_IDENT` mit der tatsächlich für die Operation wirksamen
  Konfiguration prüfen. Dazu zählen Umgebungsvariablen, Git-Overrides und die
  Wirkung eines expliziten Autors. Beide Rollen müssen exakt den oben
  angegebenen Namen und die Noreply-Adresse ergeben. Bei fehlender oder
  abweichender Identität abbrechen.
- Vor jedem Push die zu übertragenden Inhalte, Metadaten und Refs auf private
  Angaben prüfen. Historienumschreibungen, Sichtbarkeitsänderungen und
  Löschungen entfernter Daten erfordern ausdrückliche Freigabe.

## Git-Workflow

- Nach jeder abgeschlossenen und angemessen geprüften Phase oder Teilphase
  einen eigenständigen aussagekräftigen Commit erstellen. Den jeweiligen
  Entwicklungsbranch unmittelbar danach auf GitHub pushen. Erfolgreich
  abgeschlossene Arbeitsschritte immer so sichern.
- Die direkte Initialisierung von `main` ist einmalig für Phase 0.1 erlaubt,
  sofern das Remote-Repository vollständig leer ist. Alle folgenden Phasen
  und Teilphasen auf separaten Entwicklungsbranches durchführen.
- Keine automatischen Merges nach `main`, automatischen Releases,
  automatischen Release-Tags oder Force-Pushes. Fremde Branches und
  GitHub-Repository-Einstellungen nur nach ausdrücklicher Freigabe ändern.
- Die vorhandene SSH-Konfiguration und Authentifizierung verwenden.
  SSH-Schlüssel, Host-Key-Prüfungen, Sicherheitseinstellungen und globale
  Git-Konfiguration unverändert lassen.

## Verbindliche Teststrategie und Tokenökonomie

Tests risikobasiert und ressourcenschonend auswählen.

1. Reine Dokumentationsänderungen erfordern keine Softwaretests.
2. Kosmetische Änderungen erfordern höchstens eine angemessene gezielte Prüfung.
3. Kleine funktionale Änderungen erfordern nur unmittelbar relevante Tests.
4. Fehler gezielt reproduzieren und die Korrektur sowie gegebenenfalls betroffene
   Funktionen prüfen.
5. Beim Abschluss einer Teilphase nur die dafür relevanten Prüfungen ausführen.
6. Beim Abschluss einer Hauptphase oder eines ausdrücklich definierten
   Milestones die gesamte vorhandene Testsuite einmal ausführen.
7. Vor einer ausdrücklich freigegebenen Veröffentlichung eine vollständige
   Qualitätsprüfung durchführen.
8. Bereits erfolgreich geprüfte unveränderte Komponenten nur mit
   nachvollziehbarem Grund erneut testen.
9. Einen fehlgeschlagenen Test nach der Korrektur gezielt wiederholen.
10. Umfangreiche Regressionstests außerhalb eines Milestones nur bei konkret
    begründetem Risiko ausführen.
11. Keine redundanten Testimplementierungen für identische Sachverhalte.
12. Keine unnötigen Kombinationen aus Testplattformen, Auflösungen,
    Bildformaten oder Einstellungen.
13. Inkrementell bauen, wenn dies ausreicht.
14. Keine wiederholten AppImage-Builds für geringfügige Änderungen.
15. Vollständige lokale und GitHub-Actions-Testläufe nur bei begründeter
    Notwendigkeit doppelt ausführen.

Schnelle gezielte Prüfungen und umfangreiche Milestone-Tests getrennt
planen. GitHub Actions verhältnismäßig konfigurieren. Umfangreiche Matrizen
und vollständige Qualitätssicherung gezielt auslösen. Erfolge einmal kompakt
zusammenfassen. Vollständige Logs nur bei Fehlern oder begründetem
Analysebedarf auswerten. Bekannte Fehler, erforderliche Prüfungen und
ungeprüfte Ergebnisse wahrheitsgemäß festhalten. Die praktische Umsetzung steht
in [Testing](docs/TESTING.md).

## Verbindliche Speicherplatz- und Bereinigungsstrategie

- Nach jedem abgeschlossenen Entwicklungsschritt und jeder Teilphase
  entbehrliche, reproduzierbare und eindeutig zuordenbare
  Entwicklungsartefakte unmittelbar nach ihrem letzten Bedarf bereinigen,
  unabhängig vom verfügbaren Speicherplatz.
- Dazu zählen temporäre Build-Bäume, Binärdateien, Bibliotheken, alte Pakete
  und AppImages, Testprojekte, Testbilder, generierte Medien und
  Zwischenergebnisse, temporäre Testumgebungen, Diagnose-Builds, Core-Dumps
  abgeschlossener Untersuchungen, überholte Protokolle, Screenshots,
  temporäre Benchmarks sowie eindeutig projektspezifische Caches und
  Container-Artefakte.
- Dauerhaft bleiben Quellcode, Git-Daten, erforderliche Konfiguration,
  Abhängigkeitsdefinitionen, Build-, Installations- und Testskripte,
  Dokumentation, erforderliche unersetzbare Originaldaten und kompakte,
  tatsächlich benötigte, nicht reproduzierbare Testreferenzen.
- Notwendige inkrementelle Build-Artefakte dürfen während einer laufenden
  Teilphase bleiben. Ausdrücklich zur Abnahme oder Auslieferung angeforderte
  Artefakte bis zur Abnahme oder gemäß Nutzeranweisung behalten. Weitere
  Ausnahmen erfordern eine ausdrückliche Nutzeranforderung.
- Generierte Medien möglichst gemeinsam nutzen und deterministisch
  reproduzierbar halten. Kopien vermeiden, Ergebnisse kompakt dokumentieren
  und Git als Rückfalloption nutzen. Keine vollständigen Build-Bäume als
  Snapshots aufbewahren.
- Vor dem Löschen Git-Zugehörigkeit, Arbeitsstand und aktive Nutzung prüfen.
  Keine Originalmedien, persönlichen Daten, ungesicherten Arbeiten, fremden
  Projektdateien oder gemeinsam genutzten Systemressourcen löschen. Laufende
  Anwendungen und aktive Builds unangetastet lassen. Keine pauschale Löschung
  ignorierter oder unversionierter Pfade. Bei unerwarteten Symlinks oder
  unklarer Herkunft nachfragen. Nachweislich entbehrliche Artefakte brauchen
  keine separate Freigabe.
- Beim Abschluss je Projekt belegte Bytes vor und nach der Bereinigung,
  freigegebenen Speicherplatz und größere bewusst erhaltene Artefakte mit
  Grund angeben. Bei mehreren Projekten zusätzlich die Summe berichten.

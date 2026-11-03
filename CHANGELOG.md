# Changelog

*[English version](CHANGELOG.en.md)* · Modul zur [WetterCube Fusion](https://github.com/JPPeterson-lab/WetterCube-Fusion)

## v1.0.1 (2026-12-01)

### Behoben
- **Automatische Suche nach dem Fusion:** Ohne feste Adresse nahm das Next den ersten WetterCube im Heimnetz, auch einen WetterCube Node, und bekam dann keine Daten. Jetzt sucht es nur noch Geräte, die Daten für das Next liefern (Fusion und Apex), ein Fusion hat Vorrang.

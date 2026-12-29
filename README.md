# Black Forest Apps

Programme, die für [Black Forest OS](https://github.com/Tobias271828/black-forest-os)
entwickelt werden, jeweils als Flatpak. Jedes Programm liegt in einem eigenen Ordner
mit eigener Lizenz und eigener Beschreibung.

| Ordner | Programm | Kennung | Lizenz |
|---|---|---|---|
| [`boars-view`](boars-view/) | Boar's View, PDF-Betrachter mit Link-Vorschauen und Formelsuche | `de.tobimath.BoarsView` | AGPL-3.0-or-later |

## Bauen

Jedes Programm hat sein Flatpak-Manifest unter `<Ordner>/flatpak/`. Wie es lokal gebaut
wird, steht in der Beschreibung des Programms. GitHub Actions baut bei jeder Änderung die
Programme, deren Ordner sich geändert hat.

Eine Paketquelle, aus der sich die Programme installieren und aktualisieren lassen, ist in
Arbeit.

## Regeln für neue Programme

- Kennung nach dem Muster `de.tobimath.<Name>`.
- Freie Lizenz (von der OSI anerkannt), als `LICENSE` im Ordner des Programms.
- Fremde Quellen im Manifest nur mit fester Version und Prüfsumme.
- Rechte des Flatpaks so eng wie möglich; jede Freigabe im Manifest begründen.

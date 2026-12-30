# Black Forest Apps

Programme, die für [Black Forest OS](https://github.com/Tobias271828/black-forest-os)
entwickelt werden, jeweils als Flatpak. Jedes Programm liegt in einem eigenen Ordner
mit eigener Lizenz und eigener Beschreibung.

| Ordner | Programm | Kennung | Lizenz |
|---|---|---|---|
| [`boars-view`](boars-view/) | Boar's View, PDF-Betrachter mit Link-Vorschauen und Formelsuche | `de.tobimath.BoarsView` | AGPL-3.0-or-later |

## Installieren

Die Programme kommen aus einer eigenen, signierten Flatpak-Paketquelle:

    flatpak remote-add --if-not-exists black-forest-apps https://tobias271828.github.io/black-forest-apps/black-forest-apps.flatpakrepo
    flatpak install black-forest-apps de.tobimath.BoarsView

Die Laufzeitumgebung kommt von Flathub, das dafür eingerichtet sein muss.

## Bauen und veröffentlichen

Jedes Programm hat sein Flatpak-Manifest unter `<Ordner>/flatpak/`. Wie es lokal gebaut
wird, steht in der Beschreibung des Programms.

GitHub Actions (`.github/workflows/build.yml`) baut bei jeder Änderung die Programme, deren
Ordner sich geändert hat. Auf `main` werden sie danach signiert und über GitHub Pages
veröffentlicht; unveränderte Programme werden aus der schon veröffentlichten Quelle
übernommen. Das Bauen läuft ohne Zugriff auf den Signaturschlüssel; nur die letzte Stufe
bekommt ihn, und sie führt keinen Programmcode aus.

Veröffentlicht wird erst, wenn der öffentliche Schlüssel in `keys/black-forest-apps.gpg`
liegt. Einrichtung: [`docs/paketquelle-einrichten.md`](docs/paketquelle-einrichten.md).

## Regeln für neue Programme

- Kennung nach dem Muster `de.tobimath.<Name>`.
- Freie Lizenz (von der OSI anerkannt), als `LICENSE` im Ordner des Programms.
- Fremde Quellen im Manifest nur mit fester Version und Prüfsumme.
- Rechte des Flatpaks so eng wie möglich; jede Freigabe im Manifest begründen.

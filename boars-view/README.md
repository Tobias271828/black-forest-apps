# Boar's View

Schneller PDF-Betrachter in C++ (GTK 4 / libadwaita, Rendering mit MuPDF).
Gemeinsame Arbeit von Tobias Schnieders und Jonathan Frey.

## Bauen und starten

    sudo dnf install gcc-c++ cmake ninja-build gtk4-devel libadwaita-devel mupdf-devel
    cmake -S . -B build -G Ninja
    ninja -C build
    build/boars-view datei.pdf

Benötigt GTK ≥ 4.14, libadwaita ≥ 1.8 und MuPDF (getestet mit 1.28). Auf Fedora Silverblue/Kinoite
am einfachsten in einer Toolbox bauen und starten. MuPDF steht unter der AGPL.

## Als Flatpak

    flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
    flatpak-builder --user --install --install-deps-from=flathub --force-clean build-flatpak flatpak/de.tobimath.BoarsView.yml
    flatpak run de.tobimath.BoarsView datei.pdf

`flatpak-builder` gibt es als Paket oder als Flatpak (`org.flatpak.Builder`).
`--install-deps-from=flathub` holt die GNOME-Laufzeit (`org.gnome.Platform//51`) und das zum Bauen
nötige `org.gnome.Sdk//51` bei Bedarf von Flathub. Weil mit `--user` gebaut wird, muss Flathub auch als Quelle des Benutzers
eingerichtet sein (erste Zeile); eine nur systemweit eingerichtete Quelle führt zu
„No remote refs found for 'flathub'“.
Das Sdk kann nach dem Bau wieder entfernt werden. MuPDF wird aus den Quellen gebaut und statisch
eingebunden.

Das Paket greift direkt nur auf die Ordner „Dokumente“ und „Downloads“ zu
(`--filesystem=xdg-documents`, `xdg-download`), nicht auf den übrigen persönlichen Ordner. Dateien
von anderswo (z. B. USB-Stick) kommen über das Portal herein, also nur, wenn man sie im
Öffnen-Dialog oder im Dateimanager auswählt; Speichern und das automatische Neuladen bei geänderter
Datei funktionieren auch dort (die Datei wird dafür einmal je Sekunde geprüft). Weitere Ordner
lassen sich ohne Neubau freigeben: `flatpak override --user --filesystem=/pfad de.tobimath.BoarsView`.

Eine einzelne Datei zum Weitergeben:

    flatpak-builder --repo=repo --install-deps-from=flathub --force-clean build-flatpak flatpak/de.tobimath.BoarsView.yml
    flatpak build-bundle --runtime-repo=https://flathub.org/repo/flathub.flatpakrepo repo boars-view.flatpak de.tobimath.BoarsView
    flatpak install boars-view.flatpak

Durch `--runtime-repo` weiß das Bundle, woher die Laufzeit kommt; beim Installieren wird sie dann
bei Bedarf von Flathub geholt.

## Funktionen

- Kachel-Rendering, Öffnen, Neuladen und Speichern in Hintergrund-Threads, die Oberfläche blockiert nie
- Suchindex im Hintergrund; Suche mit Trefferliste (Seitenleiste, F9)
- Eine Suche für alles: Die Eingabe wird als Text gesucht und zugleich als Formel gedeutet –
  LaTeX (`\sum_{i=1}^n`, `\int_0^1`, `\frac{p+1}{2}`, `\mathfrak{p}`) oder Typst (`sum_(i=1)^n`,
  `cal(O)`, `ZZ[i]`, `x in RR`, `a^2+b^2`). Auch einzelne Namen wie `alpha`, `integral`, `in` oder
  `infty` finden neben dem Wort das Formelzeichen. Die gedeutete Formel wird gesetzt angezeigt.
  (Ein kurzer Hinweis dazu steht im Menü unter „Info zu Boar's View“.)
- Die Suche ist bei Schreibweisen großzügig: Der Malpunkt darf `\cdot`, `*`, `\times` oder weggelassen
  sein (`a \cdot b` findet „a·b“, „a∗b“ und „ab“ – und umgekehrt `ab` auch „a·b“); gleich behandelt
  werden ≤/⩽, →/⟶, …/⋯, ε/ϵ, φ/ϕ und Leerzeichen um Rechenzeichen. Akzente (`\hat{f}`, `tilde(g)`,
  `\vec{v}`, `\widetilde{K}`) werden gefunden, egal wie das Satzsystem sie im PDF ablegt – ebenso
  Zeichen, die TeX aus Teilen zusammensetzt (≠, ∉, ↦, ↪) und große Klammern (`\left(`, `\Big\{`).
- Die Suche achtet auf die Lage: `x^2` verlangt ein hochgestelltes Zeichen, `\frac{a}{b}` einen
  Bruchstrich (keine Tabellenlinie), `\sum_{i=1}^n` kleine Grenzen am Summenzeichen, `\sqrt[3]{x}`
  den Wurzelindex. Ein weggelassenes Malzeichen zählt nur zwischen zwei Faktoren und nur in
  Formelschrift (`i*n` findet nicht das Wort „in“, `2*3` nicht „23“). Griechische Buchstaben werden
  nach Groß/Klein unterschieden (Δ ≠ δ); ein Leerzeichen vor oder hinter dem Suchtext verlangt eine
  Wortgrenze.
- Grenzen: Es werden höchstens 200 000 Treffer gesammelt (Anzeige „+“). Bei Dokumenten mit mehr als
  12 Millionen Zeichen endet der Index vorher; die Trefferanzeige sagt dann, bis zu welcher Seite
  gesucht wurde. Seiten bis etwa 11 m Kantenlänge werden durchsucht.
- Verkettete, scrollbare Vorschauen beim Überfahren interner Links; Links sind dezent hervorgehoben
  (abschaltbar im Menü)
- Text markieren und kopieren (Doppelklick: Wort, Dreifachklick: Zeile)
- Anmerkungen: Hervorheben, Unterstreichen, Durchstreichen, Notizen (Rechtsklick); Speichern mit Strg+S.
  Hat ein anderes Programm die Datei inzwischen neu geschrieben (etwa ein LaTeX-Lauf), wird sie nicht
  überschrieben; „Speichern unter …“ sichert dann den geöffneten Stand samt Anmerkungen.
  Jede geschriebene Datei wird vor dem Ersetzen der alten probeweise geöffnet.
- Drucken (Strg+P) über den System-Druckdialog
- Bilder speichern/kopieren (Rechtsklick auf das Bild)
- Darstellung: fortlaufend oder Seite für Seite (`c`), einzelne Seiten oder Doppelseiten (`d`;
  1–2, 3–4 … oder 1, 2–3, 4–5 …)
  Umschalt+N / Umschalt+P versetzen die Doppelseiten um eine Seite (aus 2–3 wird 3–4)
- Präsentation (F5): Folie bildschirmfüllend auf schwarzem Grund. Mit einem zweiten, nicht
  gespiegelten Bildschirm zusätzlich die Referentenansicht mit aktueller und nächster Folie,
  Stoppuhr und Uhrzeit; mit einem Bildschirm oder gespiegelten Bildschirmen nur die Folie.
  Weiter: Leertaste, →, Klick, Mausrad; zurück: ←, Rechtsklick; `b` schwarzer Bildschirm,
  `t`/`r` Stoppuhr anhalten/zurücksetzen, `s` Bildschirme tauschen, Esc beenden
- Seiten bearbeiten (Menü oder F8, beim Start ausgeblendet): blendet eine Werkzeugleiste ein.
  Seiten in der Seitenleiste auswählen (Klick, Strg+Klick, Umschalt+Klick; ohne Auswahl gilt die
  aktuelle Seite), dann drehen, nach vorn/hinten schieben oder an eine andere Stelle ziehen,
  löschen, als eigene PDF-Datei herauslösen oder Seiten aus anderen PDF-Dateien und Bildern
  (PNG, JPEG, GIF, TIFF, BMP) dahinter einfügen. Jede Änderung lässt sich zurücknehmen; in die
  Datei geschrieben wird erst beim Speichern (Strg+S).
- Dunkelmodus (Strg+D), Vollbild (F11), Zoom (Strg+Mausrad, +/−, `w` Seitenbreite, `f` ganze Seite)
- Seiten-Miniaturen und Gliederung in der Seitenleiste (F9), Verlauf (Alt+←/→), automatisches
  Neuladen bei geänderter Datei (von Hand: Strg+R). Der neue Stand wird im Hintergrund gerendert
  und erst dann auf einen Schlag gezeigt – bei `typst watch` oder `latexmk -pvc` flackert nichts
- Alle Tastenkürzel: Strg+?

## Aufbau

    src/pdfdoc.*       MuPDF-Anbindung (Seiten, Links, Anmerkungen, Bilder, Speichern)
    src/textindex.*    Zeichenindex je Seite, Hintergrund-Index, Textauswahl
    src/mathquery.*    LaTeX-/Typst-Parser und Formelsuche
    src/render.*       Kachel-Renderer und Cache
    src/docview.*      Seitenansicht (auch für die Vorschauen)
    src/mathpreview.*  Formelvorschau
    src/window.*       Hauptfenster
    tools/searchtest   Suche auf der Kommandozeile: searchtest datei.pdf '\alpha^2' [latex|typst|text]

Für die Entwicklung: `cmake -DBOARSVIEW_TESTING=ON …` baut Selbsttest-Befehle ein, die über die
Umgebungsvariable `BOARSVIEW_TEST="search=x^2;shot=/tmp/a.png;quit"` abgespielt werden (siehe
`Win::run_test` in `src/window.cc`). Im normalen Bau und im Flatpak sind sie nicht enthalten.

Das Programmsymbol liegt in `data/de.tobimath.BoarsView.svg`.

## Lizenz

© 2026 Tobias Schnieders und Jonathan Frey

Boar's View ist freie Software unter der GNU Affero General Public License, Version 3 oder
(nach Wahl) jeder späteren Version; der Text steht in `LICENSE`. Das Programm bindet MuPDF ein
(© Artifex Software, AGPL-3.0-or-later), außerdem GTK und libadwaita (LGPL).

# Paketquelle einrichten

Einmalige Schritte, damit GitHub Actions die Programme signiert veröffentlichen kann.

## 1. Signaturschlüssel anlegen

Der Schlüssel entsteht in einem eigenen, leeren Schlüsselbund, damit er nicht mit
persönlichen Schlüsseln vermischt wird. Er hat kein Passwort, weil GitHub Actions ihn ohne
Eingabe benutzen muss, und kein Ablaufdatum: Wer die Paketquelle eingerichtet hat, behält
den öffentlichen Schlüssel, und ein abgelaufener würde dort alle Updates anhalten.

    export GNUPGHOME=$(mktemp -d)
    gpg --batch --passphrase '' --quick-generate-key "Black Forest Apps (Flatpak package source)" ed25519 sign never
    gpg --export > keys/black-forest-apps.gpg
    gpg --export-secret-keys --armor > ~/black-forest-apps-private.asc

(Vorher `mkdir -p keys` im Repo; die Befehle im Ordner des Repos ausführen.)

- `keys/black-forest-apps.gpg` ist der öffentliche Schlüssel. Er wird committet.
- `~/black-forest-apps-private.asc` ist der private Schlüssel. Er gehört **nicht** ins Repo.

## 2. Privaten Schlüssel bei GitHub hinterlegen

Im Repo auf GitHub: Settings → Secrets and variables → Actions → New repository secret.

- Name: `FLATPAK_GPG_KEY`
- Secret: der ganze Inhalt von `~/black-forest-apps-private.asc`

## 3. Privaten Schlüssel sichern und vom Rechner entfernen

Die Datei `~/black-forest-apps-private.asc` an denselben sicheren Ort legen wie den
Signaturschlüssel des Images (nicht in eine Cloud, nicht ins Repo). Danach:

    rm ~/black-forest-apps-private.asc
    rm -rf "$GNUPGHOME"; unset GNUPGHOME

Geht der private Schlüssel verloren, lässt sich die Paketquelle nicht mehr aktualisieren;
gerät er in fremde Hände, kann jemand anderes Programme in ihrem Namen signieren. In beiden
Fällen braucht es einen neuen Schlüssel, und jeder Rechner muss die Paketquelle neu
einrichten.

## 4. GitHub Pages einschalten

Im Repo auf GitHub: Settings → Pages → Build and deployment → Source: **GitHub Actions**.

## 5. Öffentlichen Schlüssel committen und pushen

    git add keys/black-forest-apps.gpg
    git commit -m "Public key of the package source"
    git push

Dieser Push baut alle Programme und veröffentlicht die Paketquelle zum ersten Mal.

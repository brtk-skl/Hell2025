#!/bin/bash
# Installiert oder aktualisiert Hell2025 auf einem Mac mit M-Chip:
#   curl -fsSL https://raw.githubusercontent.com/brtk-skl/Hell2025/port/mac/mac/install.sh | bash
# Nochmal starten = nur Geaendertes laden, auch nach einem Abbruch.
set -uo pipefail

BASE="${HELL_DIR:-$HOME/Hell2025}"
RELEASE="${HELL_RELEASE:-https://github.com/brtk-skl/Hell2025/releases/download/mac-test}"
GAME="$BASE/spiel"
TMP="$BASE/.laden"

say()  { printf '\n==> %s\n' "$*"; }
stop() { printf '\nFEHLER: %s\n' "$*"; exit 1; }

if [ -z "${HELL_TEST:-}" ]; then
    [ "$(uname -s)" = Darwin ] || stop "Das hier laeuft nur auf einem Mac."
    [ "$(sysctl -n hw.optional.arm64 2>/dev/null)" = 1 ] || stop "Dein Mac hat keinen M-Chip."
    [ "$(sw_vers -productVersion | cut -d. -f1)" -ge 26 ] || stop "Es braucht macOS 26 oder neuer."
    caffeinate -i -w $$ &
fi
mkdir -p "$GAME" "$TMP" || stop "Kann $BASE nicht anlegen."
free=$(df -Pk "$BASE" | awk 'NR==2 {print int($4/1048576)}')
[ -d "$BASE/Hell2025.app" ] || [ "$free" -ge 9 ] || stop "Es sind nur $free GB frei, gebraucht werden 9 GB."

say "1/3 App laden"
curl -fL --retry 5 --progress-bar -o "$TMP/app.tar.gz" "$RELEASE/Hell2025-mac.tar.gz" || stop "Download der App fehlgeschlagen. Internet pruefen und nochmal starten."
rm -rf "$TMP/neu"; mkdir -p "$TMP/neu"
tar -xzf "$TMP/app.tar.gz" -C "$TMP/neu" || stop "Die App laesst sich nicht entpacken."
read -r commit <"$TMP/neu/commit.txt"

# dateien.txt: Pruefsumme, Groesse, Pfad, Pfad fuer die Adresse (mit Tabs getrennt)
say "2/3 Spieldaten laden (etwa 6 GB beim ersten Mal)"
known="$BASE/.dateien-fertig.txt"
touch "$known"
blobhash() { { printf 'blob %s\0' "$(wc -c <"$1" | tr -d ' ')"; cat "$1"; } | shasum | cut -d' ' -f1; }

# Einmalig: Modelle pruefen, die ein abgebrochener Start beschaedigt haben kann
sources='^res/(models_raw|skinned_models_raw|VAT)/.*\.(fbx|FBX|obj|OBJ)$'
if [ ! -f "$BASE/.modelle-geprueft" ] && [ -s "$known" ]; then
    echo "Vorhandene Modelle pruefen"
    while IFS=$'\t' read -r hash size path url; do
        case "$path" in res/models/*|res/skinned_models/*)
            if [ -f "$GAME/$path" ] && [ "$(blobhash "$GAME/$path")" != "$hash" ]; then rm -f "$GAME/$path"; fi ;;
        esac
    done <"$TMP/neu/dateien.txt"
    cut -f3 "$TMP/neu/dateien.txt" | grep -E "$sources" | while read -r path; do
        if [ -f "$GAME/$path" ]; then touch -t 202001010000 "$GAME/$path"; fi
    done
fi

round=1
while :; do
    # Offen ist alles, was noch nicht mit dieser Pruefsumme geladen wurde oder fehlt
    awk -F'\t' 'NR==FNR {done[$1 "\t" $2]=1; next} !(($1 "\t" $3) in done)' "$known" "$TMP/neu/dateien.txt" >"$TMP/offen.txt"
    while IFS=$'\t' read -r hash size path url; do
        [ -f "$GAME/$path" ] || printf '%s\t%s\t%s\t%s\n' "$hash" "$size" "$path" "$url"
    done <"$TMP/neu/dateien.txt" >>"$TMP/offen.txt"
    sort -u -o "$TMP/offen.txt" "$TMP/offen.txt"
    count=$(wc -l <"$TMP/offen.txt" | tr -d ' ')
    [ "$count" -gt 0 ] || break
    [ "$round" -le 6 ] || stop "$count Dateien liessen sich nicht laden. Bitte spaeter nochmal starten, es geht dort weiter."
    echo "$count Dateien, $(awk -F'\t' '{s+=$2} END {printf "%.1f GB", s/1e9}' "$TMP/offen.txt")"

    rm -rf "$TMP/teile"; mkdir -p "$TMP/teile"
    # In Paketen laden, damit bei einem Abbruch wenig verloren geht
    split -l 60 "$TMP/offen.txt" "$TMP/teile/liste."
    loaded=0
    for list in "$TMP/teile"/liste.*; do
        : >"$TMP/curl.txt"
        while IFS=$'\t' read -r hash size path url; do
            printf 'url = "https://raw.githubusercontent.com/brtk-skl/Hell2025/%s/Hell2025/Hell2025/%s"\noutput = "%s"\n' "$commit" "$url" "$TMP/teile/$hash" >>"$TMP/curl.txt"
        done <"$list"
        curl -fsSL --parallel --parallel-max 8 --retry 5 --retry-delay 3 --connect-timeout 30 --speed-limit 1000 --speed-time 60 --config "$TMP/curl.txt" 2>/dev/null
        while IFS=$'\t' read -r hash size path url; do
            part="$TMP/teile/$hash"
            [ -f "$part" ] && [ "$(blobhash "$part")" = "$hash" ] || continue
            mkdir -p "$GAME/$(dirname "$path")"
            old=$(awk -F'\t' -v p="$path" '$2==p {h=$1} END {print h}' "$known")
            # Selbst geaenderte Maps und Einstellungen aufheben
            case "$path" in res/maps/*|res/houses/*|res/config/*|res/ragdolls/*|res/bone_masks/*)
                if [ -f "$GAME/$path" ] && [ "$(blobhash "$GAME/$path")" != "$old" ]; then
                    mkdir -p "$BASE/sicherung/$(dirname "$path")" && cp "$GAME/$path" "$BASE/sicherung/$path"
                fi ;;
            esac
            # Kopieren, weil zwei Dateien denselben Inhalt haben koennen
            cp "$part" "$GAME/$path" || continue
            # Quelldateien zurueckdatieren, sonst wandelt das Spiel beim Start alle Modelle neu um
            if [[ "$path" =~ $sources ]]; then touch -t 202001010000 "$GAME/$path"; fi
            printf '%s\t%s\n' "$hash" "$path" >>"$known"
        done <"$list"
        cut -f1 "$list" | while read -r hash; do rm -f "$TMP/teile/$hash"; done
        loaded=$((loaded + $(wc -l <"$list")))
        printf '\r  %s / %s Dateien ' "$loaded" "$count"
    done
    echo
    round=$((round + 1))
done

touch "$BASE/.modelle-geprueft"

say "3/3 App einrichten"
memory=8
[ -n "${HELL_TEST:-}" ] || memory=$(( $(sysctl -n hw.memsize) / 1073741824 ))
texture=1024
[ "$memory" -gt 8 ] || texture=512
[ -f "$BASE/texturen.txt" ] || echo "$texture" >"$BASE/texturen.txt"
rm -rf "$BASE/Hell2025.app" && mv "$TMP/neu/Hell2025.app" "$BASE/Hell2025.app" || stop "Die App laesst sich nicht verschieben. Laeuft das Spiel noch?"
rm -rf "$TMP"

say "Fertig!"
echo "Starten:           Doppelklick auf Hell2025 im Ordner $BASE"
echo "Schaerfe:          Zahl in $BASE/texturen.txt (512, 1024 oder 2048)"
echo "Bei Problemen:     $BASE/spiel.log an Claude schicken"
echo "Der erste Start kann ein paar Minuten dauern."
[ -n "${HELL_TEST:-}" ] || open "$BASE"

#!/bin/bash
# Baut Hell2025 auf einem Mac mit M-Chip und macht daraus eine App.
# Nochmal starten = aktualisieren, bzw. an der Stelle weitermachen, an der es abgebrochen ist.
set -uo pipefail

BASE="${HELL_DIR:-$HOME/Hell2025}"
SRC="$BASE/quelle"
WORK="$BASE/bau"
APP="$BASE/Hell2025.app"
LOG="$BASE/bau.log"
REPO=https://github.com/brtk-skl/Hell2025.git
GAME="$SRC/Hell2025/Hell2025"

say()  { printf '\n\033[1m==> %s\033[0m\n' "$*"; }
stop() { printf '\n\033[31m%s\033[0m\n' "$*"; exit 1; }
# run "Name" befehl ... : Ausgabe ins Log, bei Fehlern das Ende zeigen
run() {
    local name=$1; shift
    say "$name  ($(date +%H:%M))"
    printf '\n##### %s\n' "$name" >>"$LOG"
    if ! "$@" >>"$LOG" 2>&1; then
        printf '\n----- Fehler bei: %s -----\n' "$name"
        grep -nE 'error:|Error:|FAILED|fatal:' "$LOG" | tail -15
        echo "-----"; tail -25 "$LOG"
        stop "Bitte alles ab 'Fehler bei' kopieren und Claude schicken. Ganzes Protokoll: $LOG"
    fi
}

[ "$(uname -s)" = Darwin ] || stop "Das hier laeuft nur auf einem Mac."
[ "$(sysctl -n hw.optional.arm64 2>/dev/null)" = 1 ] || stop "Dein Mac hat keinen M-Chip."
[ "$(uname -m)" = arm64 ] || stop "Das Terminal laeuft unter Rosetta. Bitte ein normales Terminal nehmen."
[ "$(sw_vers -productVersion | cut -d. -f1)" -ge 26 ] || stop "Es braucht macOS 26 oder neuer."

mkdir -p "$BASE" "$WORK/bin"
if [ ! -d "$APP" ]; then
    free=$(df -g "$BASE" | awk 'NR==2 {print $4}')
    [ "$free" -ge 25 ] || stop "Es sind nur $free GB frei, gebraucht werden etwa 25 GB."
fi
: >"$LOG"
{ sw_vers; sysctl hw.model hw.memsize; } >>"$LOG" 2>&1

if ! xcode-select -p >/dev/null 2>&1; then
    xcode-select --install
    stop "Es geht ein Fenster von Apple auf. Dort auf Installieren klicken, warten bis es fertig ist, dann den Befehl nochmal starten."
fi

if [ ! -x /opt/homebrew/bin/brew ]; then
    say "Homebrew installieren (fragt nach deinem Mac-Passwort, beim Tippen sieht man nichts)"
    /bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)" || stop "Homebrew liess sich nicht installieren."
fi
eval "$(/opt/homebrew/bin/brew shellenv)"
export HOMEBREW_NO_ENV_HINTS=1 MACOSX_DEPLOYMENT_TARGET=26.0

# Schlafen verhindern, solange das Skript laeuft
caffeinate -i -w $$ &

run "1/7 Werkzeuge installieren" brew install bison cmake llvm meson ninja pkgconf python spirv-llvm-translator spirv-tools vulkan-loader

# Weniger gleichzeitig, wenn der Mac wenig Speicher hat
memory=$(( $(sysctl -n hw.memsize) / 1073741824 ))
jobs=$(sysctl -n hw.logicalcpu)
[ "$memory" -gt 8 ] || jobs=4
printf '#!/bin/bash\nexec /opt/homebrew/bin/ninja -j%s "$@"\n' "$jobs" >"$WORK/bin/ninja"
chmod +x "$WORK/bin/ninja"
export PATH="$WORK/bin:$PATH"

patterns() { # code | alles
    echo '/mac/'
    echo '/Hell2025/Hell2025/*'
    echo '!/Hell2025/Hell2025/res/'
    echo '/Hell2025/Hell2025/res/shaders/'
    [ "$1" != code ] || return 0
    echo '/Hell2025/Hell2025/res/'
    local skip
    for skip in blender photoshop skinned_models_raw/textures 'ragdoll scaled models' textures/unused textures/compress_me \
                textures/compress_me_but_unused textures/compressed_but_unused_currently 'textures/uncompressed/*'; do
        echo "!/Hell2025/Hell2025/res/$skip/"
    done
    [ "$1" != klein ] || echo '!/Hell2025/Hell2025/res/textures/compressed/'
}
fetch_source() {
    if [ ! -d "$SRC/.git" ]; then
        rm -rf "$SRC"
        git clone --depth 1 --filter=blob:none --no-checkout -b port/mac "$REPO" "$SRC" || return 1
        patterns code | git -C "$SRC" sparse-checkout set --no-cone --stdin || return 1
        git -C "$SRC" checkout port/mac || return 1
    else
        # Vom Spiel neu erzeugte Modelle zuruecksetzen, eigene Maps und Code bleiben
        git -C "$SRC" checkout -- Hell2025/Hell2025/res/models Hell2025/Hell2025/res/skinned_models 2>/dev/null
        git -C "$SRC" pull --ff-only --depth 1 2>/dev/null || git -C "$SRC" pull --ff-only || return 1
    fi
    git -C "$SRC" fetch --depth 1 origin port/mesa:refs/remotes/origin/port/mesa port/physx:refs/remotes/origin/port/physx --force || return 1
    local part
    for part in mesa physx; do
        rm -rf "$WORK/$part-skripte"; mkdir -p "$WORK/$part-skripte"
        git -C "$SRC" archive "origin/port/$part" "port/$part" | tar -x -C "$WORK/$part-skripte" || return 1
        git -C "$SRC" rev-parse "origin/port/$part:port/$part" >"$WORK/$part.neu"
    done
}
run "2/7 Quellcode laden" fetch_source

changed() { ! cmp -s "$WORK/$1.neu" "$WORK/$1.fertig"; }
build_mesa() {
    rm -rf "$WORK/mesa"
    bash "$WORK/mesa-skripte/port/mesa/build.sh" "$WORK/mesa" "$WORK/mesa-fertig" && cp "$WORK/mesa.neu" "$WORK/mesa.fertig" && rm -rf "$WORK/mesa"
}
build_physx() {
    rm -rf "$WORK/physx"
    bash "$WORK/physx-skripte/port/physx/build-physx.sh" --work "$WORK/physx" --prefix "$WORK/physx-fertig" --no-test && cp "$WORK/physx.neu" "$WORK/physx.fertig" && rm -rf "$WORK/physx"
}
if changed physx; then run "3/7 Physik bauen" build_physx; else say "3/7 Physik ist aktuell"; fi
if changed mesa; then run "4/7 Grafiktreiber bauen (dauert)" build_mesa; else say "4/7 Grafiktreiber ist aktuell"; fi

build_game() {
    cmake -G Ninja -S "$GAME" -B "$WORK/spiel" -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM="$WORK/bin/ninja" -DPHYSX_ROOT="$WORK/physx-fertig" &&
    "$WORK/bin/ninja" -C "$WORK/spiel" Hell2025
}
run "5/7 Spiel bauen (dauert)" build_game

fetch_assets() {
    local step try
    for step in klein alles; do
        for try in 1 2 3; do
            patterns $step | git -C "$SRC" sparse-checkout set --no-cone --stdin && break
            [ "$try" -lt 3 ] || return 1
            sleep 10
        done
    done
}
run "6/7 Spieldaten laden (etwa 6 GB, dauert)" fetch_assets

make_app() {
    local new="$WORK/Hell2025.app" texture=1024
    [ "$memory" -gt 8 ] || texture=512
    rm -rf "$new" && mkdir -p "$new/Contents/MacOS" &&
    cp -R "$WORK/mesa-fertig/Frameworks" "$WORK/mesa-fertig/Resources" "$new/Contents/" &&
    cp "$WORK/spiel/Hell2025" "$new/Contents/MacOS/Hell2025" || return 1
    cat >"$new/Contents/MacOS/start" <<EOF
#!/bin/bash
cd "$GAME" || exit 1
export HELL_MAX_TEXTURE=\${HELL_MAX_TEXTURE:-$texture}
exec "\$(dirname "\$0")/Hell2025" >"$BASE/spiel.log" 2>&1
EOF
    chmod +x "$new/Contents/MacOS/start"
    cat >"$new/Contents/Info.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>start</string>
<key>CFBundleIdentifier</key><string>local.hell2025.game</string>
<key>CFBundleName</key><string>Hell2025</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>1.0</string>
<key>LSMinimumSystemVersion</key><string>26.0</string>
<key>NSHighResolutionCapable</key><true/>
</dict></plist>
EOF
    codesign --force --sign - "$new/Contents/MacOS/Hell2025" && codesign --force --deep --sign - "$new" || return 1
    rm -rf "$APP" && mv "$new" "$APP"
}
run "7/7 App zusammenbauen" make_app

say "Fertig!"
echo "Spiel:        $APP"
echo "Protokoll:    $BASE/spiel.log  (bei Problemen an Claude schicken)"
echo "Der erste Start dauert ein paar Minuten, weil das Spiel Modelle und Shader vorbereitet."
open "$BASE"

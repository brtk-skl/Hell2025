#!/bin/bash
# Startet das Spiel aus der App heraus. Die Spieldaten liegen neben der App im Ordner "spiel".
here=$(cd "$(dirname "$0")" && pwd)
base=$(cd "$here/../../.." && pwd)
if [ ! -d "$base/spiel/res" ]; then
    osascript -e 'display alert "Hell2025" message "Die Spieldaten fehlen. Die App muss im Ordner Hell2025 liegen bleiben."'
    exit 1
fi
cd "$base/spiel" || exit 1
export HELL_MAX_TEXTURE=${HELL_MAX_TEXTURE:-$(head -1 "$base/texturen.txt" 2>/dev/null)}
memory=$(( $(sysctl -n hw.memsize) / 1073741824 ))
if [ "$memory" -le 8 ]; then
    # Wenig Speicher: nacheinander laden und mit weniger Bildpunkten rechnen
    export HELL_LOW_MEMORY=1 HELL_RENDER_HEIGHT=${HELL_RENDER_HEIGHT:-720}
fi
# Notbremse: das Spiel beendet sich, bevor der Mac haengt
export HELL_MEMORY_LIMIT=${HELL_MEMORY_LIMIT:-$((memory * 1024 * 75 / 100))} HELL_MEMORY_REPORT=1
export MallocLargeCache=0 # freien Speicher gleich an macOS zurueckgeben
{ sw_vers; sysctl -n machdep.cpu.brand_string hw.memsize; } >"$base/spiel.log" 2>&1
nice -n 5 "$here/Hell2025" >>"$base/spiel.log" 2>&1
code=$?
echo "Beendet mit Code $code" >>"$base/spiel.log"
if [ $code -eq 77 ]; then
    osascript -e 'display alert "Hell2025 wurde beendet" message "Der Speicher war fast voll. Bitte andere Programme schliessen und nochmal starten. Passiert es wieder, die Datei spiel.log im Ordner Hell2025 an Claude schicken."'
elif [ $code -ne 0 ]; then
    osascript -e "display alert \"Hell2025 ist abgestuerzt (Code $code)\" message \"Bitte die Datei spiel.log im Ordner Hell2025 an Claude schicken.\""
fi
exit $code

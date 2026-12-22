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
{ sw_vers; sysctl -n machdep.cpu.brand_string hw.memsize; } >"$base/spiel.log" 2>&1
"$here/Hell2025" >>"$base/spiel.log" 2>&1
code=$?
echo "Beendet mit Code $code" >>"$base/spiel.log"
if [ $code -ne 0 ]; then
    osascript -e "display alert \"Hell2025 ist abgestuerzt (Code $code)\" message \"Bitte die Datei spiel.log im Ordner Hell2025 an Claude schicken.\""
fi
exit $code

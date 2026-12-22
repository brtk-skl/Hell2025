#!/bin/bash
# Runs the test programs and keeps their output.
#   port/mesa/test/run_tests.sh <GLPortTest.app> <game folder with src and res> <result folder>
# TEST_NAME names the run. Other variables go to the programs as they are.
set -uo pipefail
# A shader in the cache is not compiled again, which would hide errors of a second run with other settings.
export MESA_SHADER_CACHE_DISABLE=true
app=$1; game=$2; name=${TEST_NAME:-kosmickrisp}
mkdir -p "$3"; results=$(cd "$3" && pwd)
run() { # <seconds> <log name> <command...>
    local seconds=$1 log="$results/$name-$2.txt"; shift 2
    perl -e 'alarm shift; exec @ARGV' "$seconds" "$@" >"$log" 2>&1
    local code=$?
    echo "exit code $code" >>"$log"
    echo "::group::$name $(basename "$log")"; cat "$log"; echo "::endgroup::"
    return $code
}
failed=0
[ "$(uname)" != Darwin ] || ( sleep "${SHOT_AFTER:-25}"; screencapture -x "$results/$name-screen.png" ) &
run 300 features "$app/Contents/MacOS/gl_port_test" --screenshot "$results/$name-window.png" --hold "${HOLD:-30}" || failed=1
# A crash ends only the program that caused it: the next run starts after it.
from=0
for part in 1 2 3 4 5 6 7 8; do
    run 900 "shaders-$part" "$app/Contents/MacOS/game_shader_test" "$game/src/Unloved/Render/API/OpenGL/Create/GL_create_shaders.cpp" "$game/res/shaders/OpenGL" --from "$from"
    code=$?
    [ $code = 0 ] || failed=1
    [ $code -gt 100 ] || break
    from=$(awk '$1 ~ /^[0-9]+$/ && $2 !~ /^programs/ { last = $1 + 1 } END { print last + 0 }' "$results/$name-shaders-$part.txt")
done
wait
exit $failed

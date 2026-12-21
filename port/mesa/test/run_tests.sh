#!/bin/bash
# Runs the test programs and keeps their output.
#   port/mesa/test/run_tests.sh <GLPortTest.app> <game folder with src and res> <result folder>
# TEST_NAME names the run. Other variables go to the programs as they are.
set -uo pipefail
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
( sleep "${SHOT_AFTER:-25}"; screencapture -x "$results/$name-screen.png" ) &
run 300 features "$app/Contents/MacOS/gl_port_test" --screenshot "$results/$name-window.png" --hold 30 || failed=1
run 900 shaders "$app/Contents/MacOS/game_shader_test" "$game/src/Unloved/Render/API/OpenGL/Create/GL_create_shaders.cpp" "$game/res/shaders/OpenGL" || failed=1
wait
exit $failed

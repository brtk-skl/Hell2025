#!/bin/bash
# Builds the same patched Zink for Linux with Mesa's software Vulkan driver and
# runs the test programs on it. This tests Zink and the programs, not KosmicKrisp
# and not the macOS window code.
#   port/mesa/test/linux_test.sh <work folder> <glad folder> <game folder with src and res> <result folder>
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1" "$4"
work=$(cd "$1" && pwd); glad=$(cd "$2" && pwd); game=$(cd "$3" && pwd); results=$(cd "$4" && pwd)

if [ ! -f "$work/install/done" ]; then
    commit=$(sed -n 's/^MESA_COMMIT=\([0-9a-f]*\).*/\1/p' "$here/../build.sh")
    git init -q "$work/mesa"
    git -C "$work/mesa" fetch -q --depth 1 https://gitlab.freedesktop.org/mesa/mesa.git "$commit"
    git -C "$work/mesa" checkout -q FETCH_HEAD
    git -C "$work/mesa" -c user.name=build -c user.email=build@localhost am -q "$here"/../patches/*.patch "$here"/patches/*.patch
    meson setup "$work/build" "$work/mesa" --prefix="$work/install" --libdir=lib --buildtype=release \
        -Dplatforms=x11 -Dvulkan-drivers=swrast -Dgallium-drivers=zink,llvmpipe -Dllvm=enabled \
        -Dopengl=true -Degl=enabled -Dgles1=disabled -Dgles2=disabled -Dglx=disabled -Dgbm=disabled -Dglvnd=disabled \
        -Dspirv-tools=disabled -Dvideo-codecs= -Dvulkan-layers= -Dtools= >"$work/setup.log" || { tail -50 "$work/setup.log"; exit 1; }
    ninja -C "$work/build" install >"$work/build.log" || { grep -A15 FAILED "$work/build.log" | head -100; exit 1; }
    touch "$work/install/done"
fi

bin="$work/app/Contents/MacOS"; mkdir -p "$bin"
gcc -O2 -c "$glad/src/gl.c" -I"$glad/include" -o "$work/gl.o"
for name in gl_port_test game_shader_test; do
    g++ -std=c++20 -O2 -Wall "$here/$name.cpp" "$work/gl.o" -I"$glad/include" -I"$here/../include" -lglfw -o "$bin/$name"
done
export LD_LIBRARY_PATH="$work/install/lib" VK_DRIVER_FILES=$(ls "$work"/install/share/vulkan/icd.d/lvp_icd*.json)
export LIBGL_ALWAYS_SOFTWARE=true MESA_LOADER_DRIVER_OVERRIDE=zink LIBGL_KOPPER_DRI2=1
failed=0
TEST_NAME=linux HOLD=0 xvfb-run -a -s "-screen 0 1280x720x24" "$here/run_tests.sh" "$work/app" "$game" "$results" || failed=1

# Once more without transform feedback, as on KosmicKrisp, with the versions MesaMac.h sets there.
export LVP_HIDE_TRANSFORM_FEEDBACK=true MESA_GL_VERSION_OVERRIDE=4.6 MESA_GLSL_VERSION_OVERRIDE=460
TEST_NAME=linux-no-xfb HOLD=0 xvfb-run -a -s "-screen 0 1280x720x24" "$here/run_tests.sh" "$work/app" "$game" "$results" || failed=1
grep -q '^transform feedback: no$' "$results/linux-no-xfb-shaders-1.txt" || { echo "error: transform feedback was not hidden"; failed=1; }
exit $failed

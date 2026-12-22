#!/bin/bash
# Builds the patched Mesa for an Intel Mac with Mesa's software Vulkan driver and
# runs the test programs on it. This tests the macOS window code in EGL and Zink
# when no arm64 runner is free. KosmicKrisp needs Apple silicon and is not tested.
#   port/mesa/test/intel_test.sh <work folder> <glad folder> <game folder with src and res> <result folder>
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1" "$4"
work=$(cd "$1" && pwd); glad=$(cd "$2" && pwd); game=$(cd "$3" && pwd); results=$(cd "$4" && pwd)
brew=$(brew --prefix)
export MACOSX_DEPLOYMENT_TARGET=26.0
export PATH="$brew/opt/bison/bin:$work/loader/bin:$PATH" PKG_CONFIG_PATH="$brew/opt/llvm@20/lib/pkgconfig"

libs="$work/libs"
if [ ! -f "$libs/done" ]; then
    # Homebrew has no bottles for Intel any more. Loader, headers and compiler from one SDK release.
    for name in Vulkan-Headers Vulkan-Loader glslang; do
        [ -d "$work/$name" ] || git clone -q --depth 1 -b vulkan-sdk-1.4.335.0 "https://github.com/KhronosGroup/$name.git" "$work/$name"
        cmake -S "$work/$name" -B "$work/$name/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$work/loader" -DCMAKE_PREFIX_PATH="$work/loader" -DBUILD_TESTS=OFF -DENABLE_OPT=OFF >"$work/$name.log" || { tail -30 "$work/$name.log"; exit 1; }
        cmake --build "$work/$name/build" -j 4 --target install >>"$work/$name.log" || { tail -30 "$work/$name.log"; exit 1; }
    done

    commit=$(sed -n 's/^MESA_COMMIT=\([0-9a-f]*\).*/\1/p' "$here/../build.sh")
    git init -q "$work/mesa"
    git -C "$work/mesa" fetch -q --depth 1 https://gitlab.freedesktop.org/mesa/mesa.git "$commit"
    git -C "$work/mesa" checkout -q FETCH_HEAD
    git -C "$work/mesa" -c user.name=build -c user.email=build@localhost am -q "$here"/../patches/*.patch "$here"/patches/*.patch
    cat >"$work/native.ini" <<EOF
[binaries]
llvm-config = '$brew/opt/llvm@20/bin/llvm-config'
EOF
    meson setup "$work/build" "$work/mesa" --native-file "$work/native.ini" --prefix="$work/install" --buildtype=release \
        -Dplatforms=macos -Degl-native-platform=surfaceless -Dvulkan-drivers=swrast -Dgallium-drivers=zink,llvmpipe \
        -Dllvm=enabled -Dshared-llvm=enabled -Dopengl=true -Degl=enabled -Dgles1=disabled -Dgles2=disabled -Dglx=disabled \
        -Dglvnd=disabled -Dspirv-tools=disabled -Dzstd=disabled -Dvideo-codecs= -Dvulkan-layers= -Dtools= \
        -Dvulkan-loader-rpath=@loader_path >"$work/setup.log" || { tail -50 "$work/setup.log"; exit 1; }
    ninja -C "$work/build" install >"$work/build.log" || { grep -A15 FAILED "$work/build.log" | head -100; exit 1; }

    mkdir -p "$libs/Frameworks" "$libs/Resources/vulkan/icd.d"
    cp -L "$work/install/lib/libEGL.dylib" "$work"/install/lib/libgallium-*.dylib "$work/install/lib/libvulkan_lvp.dylib" "$work/loader/lib/libvulkan.1.dylib" "$libs/Frameworks/"
    # The name the program looks for.
    echo '{"file_format_version": "1.0.1", "ICD": {"library_path": "../../../Frameworks/libvulkan_lvp.dylib", "api_version": "1.4.335"}}' >"$libs/Resources/vulkan/icd.d/kosmickrisp_icd.json"
    touch "$libs/done"
fi
ls -l "$libs/Frameworks"; otool -L "$libs/Frameworks/libEGL.dylib"

ARCH=x86_64 "$here/build_app.sh" "$libs" "$glad" "$work/test" "$work/app"
# Zink takes a CPU device only with the first one, and with that EGL needs the second one to choose Zink.
export LIBGL_ALWAYS_SOFTWARE=true MESA_LOADER_DRIVER_OVERRIDE=zink
failed=0
TEST_NAME=intel-lavapipe "$here/run_tests.sh" "$work/app/GLPortTest.app" "$game" "$results" || failed=1

# Once more without transform feedback, as on KosmicKrisp.
export LVP_HIDE_TRANSFORM_FEEDBACK=true
TEST_NAME=intel-lavapipe-no-xfb "$here/run_tests.sh" "$work/app/GLPortTest.app" "$game" "$results" || failed=1
grep -q '^transform feedback: no$' "$results/intel-lavapipe-no-xfb-shaders-1.txt" || { echo "error: transform feedback was not hidden"; failed=1; }
exit $failed

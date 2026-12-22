#!/bin/bash
# Builds Mesa (Zink + KosmicKrisp + EGL) for macOS 26 on Apple silicon and
# collects a folder that can be copied into an app bundle.
#
#   port/mesa/build.sh <work folder> <output folder>
#
# Runs on Apple silicon and, as a cross build, on Intel Macs. The result is always arm64.
#
# Needs Homebrew: brew install bison meson ninja pkgconf
# and either the output of shaders.sh in $MESA_SHADERS or, to compile those here:
# brew install llvm spirv-llvm-translator spirv-tools
set -euo pipefail

MESA_COMMIT=e6c6daaa32a3eeb90d2c17e0bf74ec19e53844ad # main, 27.0.0-devel, 2026-12-21
MESA_URL=https://gitlab.freedesktop.org/mesa/mesa.git

here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1" "$2"
work=$(cd "$1" && pwd)
out=$(cd "$2" && pwd)
brew=$(brew --prefix)
export MACOSX_DEPLOYMENT_TARGET=26.0
step() { printf '\n==> %s\n' "$*"; }

step "Source"
if [ ! -d "$work/mesa/.git" ]; then
    git init -q "$work/mesa"
    git -C "$work/mesa" fetch -q --depth 1 "$MESA_URL" "$MESA_COMMIT"
    git -C "$work/mesa" checkout -q FETCH_HEAD
    git -C "$work/mesa" -c user.name=build -c user.email=build@localhost am -q "$here"/patches/*.patch
fi
git -C "$work/mesa" log --oneline -20

step "Python modules for the code generators"
[ -d "$work/venv" ] || python3 -m venv "$work/venv"
"$work/venv/bin/pip" install -q mako packaging pyyaml
export PATH="$work/venv/bin:$brew/opt/bison/bin:$brew/opt/llvm/bin:$PATH"
export PKG_CONFIG_PATH="$brew/opt/llvm/lib/pkgconfig:$brew/lib/pkgconfig"

cross=()
if [ "$(uname -m)" != arm64 ]; then
    cat >"$work/arm64.ini" <<EOF
[binaries]
c = ['/usr/bin/clang', '-arch', 'arm64']
cpp = ['/usr/bin/clang++', '-arch', 'arm64']
objc = ['/usr/bin/clang', '-arch', 'arm64']
objcpp = ['/usr/bin/clang++', '-arch', 'arm64']
ar = '/usr/bin/ar'
strip = '/usr/bin/strip'
pkg-config = '$brew/bin/pkg-config'
[properties]
# Only the libraries of macOS itself, Homebrew's are for Intel here.
pkg_config_libdir = '$(brew --repository)/Library/Homebrew/os/mac/pkgconfig/26'
[host_machine]
system = 'darwin'
subsystem = 'macos'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
EOF
    cross=(--cross-file "$work/arm64.ini")
fi

# KosmicKrisp's internal shaders need Mesa's OpenCL compiler, which links LLVM.
# It is built on its own, so that the libraries for the game do not.
step "Shader compiler for the build"
mkdir -p "$work/tools/bin"
if [ -n "${MESA_SHADERS:-}" ]; then
    # Stand-ins that hand out the finished files.
    shaders=$(cd "$MESA_SHADERS" && pwd)
    cat >"$work/tools/bin/mesa_clc" <<EOF
#!/bin/bash
while [ \$# -gt 0 ]; do
    case "\$1" in
        -o) cp "$shaders/\$(basename "\$2")" "\$2" || exit 1; output=\$2; shift 2 ;;
        --depfile) echo "\$output:" >"\$2"; shift 2 ;;
        --) break ;;
        *) shift ;;
    esac
done
EOF
    cat >"$work/tools/bin/vtn_bindgen2" <<EOF
#!/bin/bash
for output in "\$2" "\$3"; do cp "$shaders/\$(basename "\$output")" "\$output" || exit 1; done
EOF
    cp "$work/tools/bin/vtn_bindgen2" "$work/tools/bin/kk_clc"
    chmod +x "$work"/tools/bin/*
elif [ ! -x "$work/tools/bin/kk_clc" ]; then
    meson setup "$work/build-tools" "$work/mesa" --prefix="$work/tools" --buildtype=release \
        -Dplatforms=macos -Dvulkan-drivers=kosmickrisp -Dgallium-drivers= -Dopengl=false -Dgles1=disabled -Dgles2=disabled \
        -Degl=disabled -Dglx=disabled -Dllvm=enabled -Dshared-llvm=enabled -Dzstd=disabled \
        -Dmesa-clc=enabled -Dprecomp-compiler=enabled -Dvideo-codecs= >"$work/setup-tools.log" || { tail -50 "$work/setup-tools.log"; exit 1; }
    tools=(src/compiler/clc/mesa_clc src/compiler/spirv/vtn_bindgen2 src/kosmickrisp/clc/kk_clc)
    ninja -C "$work/build-tools" "${tools[@]}" >"$work/build-tools.log" || { tail -80 "$work/build-tools.log"; exit 1; }
    for tool in "${tools[@]}"; do cp "$work/build-tools/$tool" "$work/tools/bin/"; done
fi
export PATH="$work/tools/bin:$PATH"

step "Mesa"
meson setup "$work/build" "$work/mesa" ${cross[@]+"${cross[@]}"} --prefix="$work/install" --buildtype=release -Db_ndebug=true \
    -Dplatforms=macos -Degl-native-platform=surfaceless \
    -Dvulkan-drivers=kosmickrisp -Dgallium-drivers=zink \
    -Dopengl=true -Degl=enabled -Dgles1=disabled -Dgles2=disabled -Dglx=disabled -Dglvnd=disabled \
    -Dllvm=disabled -Dmesa-clc=system -Dprecomp-compiler=system -Dspirv-tools=disabled -Dzstd=disabled -Dvideo-codecs= \
    -Dvulkan-loader-rpath=@loader_path >"$work/setup.log" || { tail -50 "$work/setup.log"; exit 1; }
sed -n '/User defined/,$p;/^  EGL/,/^$/p' "$work/setup.log"
ninja -C "$work/build" install >"$work/build.log" || { grep -A15 FAILED "$work/build.log" | head -100; exit 1; }
grep -c 'warning:' "$work/build.log" || true

step "Vulkan loader"
# Homebrew's bottle for macOS 26 on Apple silicon, vulkan-loader 1.4.370.0.
bottle=5aeafe9494d46958e92cadea2e964f6072d484498dcd3631815901985de8847d
if [ ! -d "$work/loader" ]; then
    token=$(curl -sSf "https://ghcr.io/token?scope=repository:homebrew/core/vulkan-loader:pull" | sed 's/.*"token":"\([^"]*\)".*/\1/')
    curl -sSfL --retry 3 -H "Authorization: Bearer $token" "https://ghcr.io/v2/homebrew/core/vulkan-loader/blobs/sha256:$bottle" -o "$work/loader.tar.gz"
    echo "$bottle  $work/loader.tar.gz" | shasum -a 256 -c
    mkdir "$work/loader"
    tar -C "$work/loader" -xf "$work/loader.tar.gz"
fi
loader=$(ls -d "$work"/loader/vulkan-loader/*)
echo "$loader"

step "Collect"
lib="$out/Frameworks"
rm -rf "$out/Frameworks" "$out/Resources"
mkdir -p "$lib" "$out/Resources/vulkan/icd.d" "$out/Resources/licenses/mesa"
gallium=$(basename "$(ls "$work"/install/lib/libgallium-*.dylib)")
cp -L "$work/install/lib/libEGL.dylib" "$lib/libEGL.dylib" # the name stock GLFW opens
cp -L "$work/install/lib/$gallium" "$lib/"
cp -L "$work/install/lib/libvulkan_kosmickrisp.dylib" "$lib/"
cp -L "$loader/lib/libvulkan.1.dylib" "$lib/"
chmod u+w "$lib"/*.dylib
cat >"$out/Resources/vulkan/icd.d/kosmickrisp_icd.json" <<'EOF'
{
    "file_format_version": "1.0.1",
    "ICD": {
        "library_path": "../../../Frameworks/libvulkan_kosmickrisp.dylib",
        "library_arch": "64",
        "api_version": "1.4.335"
    }
}
EOF
cp "$work/mesa/docs/license.rst" "$out/Resources/licenses/mesa/"
cp -R "$work/mesa/licenses" "$out/Resources/licenses/mesa/" 2>/dev/null || true
loader_license=$(ls "$loader"/LICENSE* 2>/dev/null | head -1 || true)
[ -z "$loader_license" ] || cp "$loader_license" "$out/Resources/licenses/vulkan-loader-LICENSE.txt"
cp "$here/LICENSES.md" "$out/Resources/licenses/README.md"

step "Make relocatable"
for file in "$lib"/*.dylib; do
    name=$(basename "$file")
    install_name_tool -id "@rpath/$name" "$file" 2>/dev/null
    otool -l "$file" | awk '/LC_RPATH/ { getline; getline; print $2 }' | sort -u | while read -r rpath; do
        install_name_tool -delete_rpath "$rpath" "$file" 2>/dev/null
    done
    # @loader_path: libgallium opens @rpath/libvulkan.1.dylib from its own folder.
    install_name_tool -add_rpath @loader_path "$file" 2>/dev/null
    otool -L "$file" | awk 'NR > 1 { print $1 }' | while read -r dependency; do
        base=$(basename "$dependency")
        case "$dependency" in
            /usr/lib/*|/System/*|"@loader_path/$base"|"@rpath/$name") ;;
            *)
                [ "$base" != libEGL.1.dylib ] || base=libEGL.dylib
                [ -f "$lib/$base" ] || { echo "error: $name needs $dependency, which is not in the folder"; exit 1; }
                install_name_tool -change "$dependency" "@loader_path/$base" "$file" 2>/dev/null
                ;;
        esac
    done
    strip -x "$file" 2>/dev/null
    codesign --force --sign - --timestamp=none "$file"
done

step "Dependencies"
for file in "$lib"/*.dylib; do [ "$(lipo -archs "$file")" = arm64 ] || { echo "error: $file is not arm64"; exit 1; }; done
"$here/check_libs.sh" "$lib"
du -sh "$out/Frameworks" "$out/Resources"
ls -l "$lib"

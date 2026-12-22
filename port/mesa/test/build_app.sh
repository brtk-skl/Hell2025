#!/bin/bash
# Builds the test programs against stock GLFW 3.4 and packs them with the
# libraries like the game would be packed.
#   port/mesa/test/build_app.sh <build.sh output folder> <glad folder> <work folder> <destination folder>
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
libs=$(cd "$1" && pwd); glad=$(cd "$2" && pwd)
mkdir -p "$3" "$4"
work=$(cd "$3" && pwd); destination=$(cd "$4" && pwd)
export MACOSX_DEPLOYMENT_TARGET=26.0
arch=${ARCH:-arm64}

GLFW_COMMIT=7b6aead9fb88b3623e3b3725ebb42670cbe4c579 # tag 3.4
if [ ! -d "$work/glfw/.git" ]; then
    git init -q "$work/glfw"
    git -C "$work/glfw" fetch -q --depth 1 https://github.com/glfw/glfw.git $GLFW_COMMIT
    git -C "$work/glfw" checkout -q FETCH_HEAD
fi
cmake -S "$work/glfw" -B "$work/glfw-build" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DCMAKE_OSX_ARCHITECTURES="$arch" \
    -DGLFW_BUILD_EXAMPLES=OFF -DGLFW_BUILD_TESTS=OFF -DGLFW_BUILD_DOCS=OFF >/dev/null
cmake --build "$work/glfw-build" -j >/dev/null

app="$destination/GLPortTest.app"
rm -rf "$app"
mkdir -p "$app/Contents/MacOS"
cp -R "$libs/Frameworks" "$libs/Resources" "$app/Contents/"
clang -arch "$arch" -O2 -c "$glad/src/gl.c" -I"$glad/include" -o "$work/gl.o"
for name in gl_port_test game_shader_test; do
    clang++ -arch "$arch" -std=c++20 -O2 -Wall -Wextra "$here/$name.cpp" "$work/gl.o" "$work/glfw-build/src/libglfw3.a" \
        -I"$glad/include" -I"$work/glfw/include" -I"$here/../include" \
        -framework Cocoa -framework IOKit -framework CoreFoundation -framework QuartzCore \
        -Wl,-rpath,@executable_path/../Frameworks -o "$app/Contents/MacOS/$name"
done
cat >"$app/Contents/Info.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>gl_port_test</string>
<key>CFBundleIdentifier</key><string>local.hell2025.glporttest</string>
<key>CFBundleName</key><string>GLPortTest</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>1.0</string>
<key>LSMinimumSystemVersion</key><string>26.0</string>
<key>NSHighResolutionCapable</key><true/>
</dict></plist>
EOF
codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"
[ "$arch" != arm64 ] || "$here/../check_libs.sh" "$app/Contents/MacOS"

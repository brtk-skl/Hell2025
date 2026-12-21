#!/bin/bash
# Compiles the internal shaders of KosmicKrisp on Linux. Mesa's OpenCL compiler
# needs LLVM, which Homebrew no longer has for Intel Macs. The generated C and
# SPIR-V files do not depend on the machine.
#   port/mesa/shaders.sh <work folder> <output folder>
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1" "$2"
work=$(cd "$1" && pwd); out=$(cd "$2" && pwd)
commit=$(sed -n 's/^MESA_COMMIT=\([0-9a-f]*\).*/\1/p' "$here/build.sh")
if [ ! -d "$work/mesa/.git" ]; then
    git init -q "$work/mesa"
    git -C "$work/mesa" fetch -q --depth 1 https://gitlab.freedesktop.org/mesa/mesa.git "$commit"
    git -C "$work/mesa" checkout -q FETCH_HEAD
    git -C "$work/mesa" -c user.name=build -c user.email=build@localhost am -q "$here"/patches/*.patch
fi
meson setup "$work/build" "$work/mesa" --buildtype=release -Db_ndebug=true \
    -Dplatforms= -Dvulkan-drivers=kosmickrisp -Dgallium-drivers= -Dopengl=false -Dgles1=disabled -Dgles2=disabled \
    -Degl=disabled -Dglx=disabled -Dgbm=disabled -Dllvm=enabled -Dshared-llvm=enabled -Dvideo-codecs= \
    -Dmesa-clc=enabled -Dprecomp-compiler=enabled >"$work/setup.log" || { tail -50 "$work/setup.log"; exit 1; }
poly=(src/poly/cl/libpoly.{spv,cpp,h})
kk=(src/kosmickrisp/libkk/{libkk.spv,libkk.cpp,libkk.h,libkk_shaders.h,libkk_shaders.c})
ninja -C "$work/build" "${poly[@]}" "${kk[@]}" >"$work/build.log" || { tail -80 "$work/build.log"; exit 1; }
for file in "${poly[@]}" "${kk[@]}"; do cp "$work/build/$file" "$out/"; done
ls -l "$out"

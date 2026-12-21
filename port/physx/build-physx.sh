#!/usr/bin/env bash
# Builds PhysX 5.3.1 as static, CPU-only release libraries for Linux x86_64 or macOS arm64
# and runs the smoke test against them. macOS arm64 can also be built on an Intel Mac.
#
#   ./build-physx.sh [--prefix DIR] [--work DIR] [--jobs N] [--arch ARCH] [--neon] [--no-test]
#
#   --prefix DIR   where headers and libraries go        (default: <work>/install)
#   --work DIR     source checkout and build files       (default: ./build next to this script)
#   --jobs N       parallel compile jobs                 (default: number of CPUs)
#   --arch ARCH    target: x86_64 on Linux, arm64 on macOS (default: this machine). On an Intel Mac,
#                  "--arch arm64" cross-compiles: the smoke test is built and linked, but not run.
#   --neon         arm64 only: use PhysX's NEON code instead of the scalar code (see CMakeLists.txt)
#   --no-test      do not build and run the smoke test
#
# Needs git, cmake 3.20+ and a C++17 compiler. ninja is used when it is installed.
# On Linux, CC/CXX select the compiler (default: clang if installed, else gcc).
# On macOS, MACOSX_DEPLOYMENT_TARGET sets the deployment target (default: 26.0).
set -euo pipefail

PHYSX_REPO=https://github.com/NVIDIA-Omniverse/PhysX.git
PHYSX_COMMIT=85befb639eb736bc8ec7d4a2e9726ec2ab1d0434   # tag 105.1-physx-5.3.1

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
work=$here/build
prefix=
jobs=
neon=OFF
arch=$(uname -m)
run_test=1
while [ $# -gt 0 ]; do
    case $1 in
        --prefix)  prefix=$2; shift 2 ;;
        --work)    work=$2; shift 2 ;;
        --jobs)    jobs=$2; shift 2 ;;
        --arch)    arch=$2; shift 2 ;;
        --neon)    neon=ON; shift ;;
        --no-test) run_test=0; shift ;;
        -h|--help) sed -n '2,19p' "${BASH_SOURCE[0]}"; exit 0 ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
done
mkdir -p "$work"
work=$(cd "$work" && pwd)
prefix=${prefix:-$work/install}

platform_args=()
extra_definitions=
case "$(uname -s)-$arch" in
    Linux-x86_64)
        [ "$(uname -m)" = x86_64 ] || { echo "Cross-building for Linux is not supported" >&2; exit 2; }
        jobs=${jobs:-$(nproc)}
        if [ -z "${CXX:-}" ] && command -v clang++ >/dev/null; then
            export CC=clang CXX=clang++
        fi
        if [ "$neon" = ON ]; then echo "--neon needs an arm64 machine" >&2; exit 2; fi
        ;;
    Darwin-arm64)
        jobs=${jobs:-$(sysctl -n hw.logicalcpu)}
        export ZERO_AR_DATE=1   # no timestamps in the archives
        platform_args+=(-DCMAKE_OSX_ARCHITECTURES=arm64
                        "-DCMAKE_OSX_DEPLOYMENT_TARGET=${MACOSX_DEPLOYMENT_TARGET:-26.0}")
        ;;
    *) echo "Unsupported target: $(uname -s) $arch" >&2; exit 2 ;;
esac
if command -v ninja >/dev/null; then platform_args+=(-G Ninja); fi
if [ "$neon" = ON ]; then extra_definitions=";PX_USE_NEON_AOS"; fi

echo "==> Source: $PHYSX_COMMIT"
src=$work/PhysX
if [ ! -d "$src/.git" ]; then
    git init -q "$src"
    git -C "$src" remote add origin "$PHYSX_REPO"
fi
git -C "$src" sparse-checkout set physx/include physx/source physx/pvdruntime
if ! git -C "$src" cat-file -e "$PHYSX_COMMIT^{commit}" 2>/dev/null; then
    git -C "$src" fetch -q --depth 1 --filter=blob:none origin "$PHYSX_COMMIT"
fi
git -C "$src" -c advice.detachedHead=false checkout -q --force "$PHYSX_COMMIT"
git -C "$src" clean -fdq
[ "$(git -C "$src" rev-parse HEAD)" = "$PHYSX_COMMIT" ]

for p in "$here"/patches/*.patch; do
    echo "==> Patch: $(basename "$p")"
    git -C "$src" apply --whitespace=nowarn "$p"
done

echo "==> Build"
cmake -S "$here" -B "$work/lib-build" ${platform_args[@]+"${platform_args[@]}"} \
    -DCMAKE_BUILD_TYPE=Release -DPHYSX_ROOT_DIR="$src/physx" -DPHYSX_USE_NEON=$neon
cmake --build "$work/lib-build" --parallel "$jobs"

echo "==> Install to $prefix"
rm -rf "$prefix/include/physx" "$prefix/lib/cmake/PhysX"
mkdir -p "$prefix/include/physx" "$prefix/lib/cmake/PhysX"
cp -R "$src/physx/include/." "$prefix/include/physx/"
cp "$work"/lib-build/lib/libPhysX*.a "$prefix/lib/"
sed "s/@PHYSX_EXTRA_DEFINITIONS@/$extra_definitions/" "$here/cmake/PhysXConfig.cmake" \
    > "$prefix/lib/cmake/PhysX/PhysXConfig.cmake"
git -C "$src" show "$PHYSX_COMMIT:LICENSE.md" > "$prefix/LICENSE-PhysX.md"
ls -l "$prefix/lib"

if [ $run_test = 1 ]; then
    echo "==> Smoke test"
    cmake -S "$here/test" -B "$work/test-build" ${platform_args[@]+"${platform_args[@]}"} \
        -DCMAKE_BUILD_TYPE=Release -DPhysX_DIR="$prefix/lib/cmake/PhysX"
    cmake --build "$work/test-build" --parallel "$jobs"
    if [ "$arch" = "$(uname -m)" ]; then
        "$work/test-build/physx_smoke"
    else
        echo "Not run: built for $arch on $(uname -m). Copy $work/test-build/physx_smoke to such a machine to run it."
    fi
fi

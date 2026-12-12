#!/usr/bin/env bash
# Builds the GUI lane's armv7 desk: vesper's fbdev_desktop, statically
# linked against glibc, cross-compiled with the Arm GNU Toolchain
# (arm-none-linux-gnueabihf). Keep the nested build next to its output.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "${here}/../.." && pwd)"
out="${1:-${repo}/build/armv7-vesper/desk}"
build="${CINUX_ARM_VESPER_BUILD:-$(dirname "$out")/build}"
if [ -n "${CINUX_ARM_TOOLCHAIN:-}" ]; then
    export PATH="${CINUX_ARM_TOOLCHAIN}/bin:$PATH"
fi
if ! command -v arm-none-linux-gnueabihf-g++ >/dev/null 2>&1; then
    echo "[build-armv7-vesper] arm-none-linux-gnueabihf-g++ not in PATH" >&2
    echo "  the desktop sources need GCC 14+ for C++23 <print>; install the" >&2
    echo "  Arm GNU Toolchain or point PATH at its bin directory" >&2
    exit 1
fi
if [ ! -f "${repo}/third_party/vesper/CMakeLists.txt" ]; then
    echo "[build-armv7-vesper] no desktop repo at third_party/vesper" >&2
    exit 1
fi
# The nested generator tracks actual project and submodule inputs, including
# edits that do not change the Git revision.
cmake -S "${repo}/third_party/vesper" -B "${build}" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="${repo}/cmake/toolchains/armv7-linux-gnueabihf.cmake" \
    -DCMAKE_BUILD_TYPE=Release \
    -DVESPER_BACKEND=fbdev \
    -DCMAKE_EXE_LINKER_FLAGS="-static -Wl,-Ttext-segment=0x40010000"
cmake --build "${build}" --target fbdev_desktop --parallel "${CINUX_ROOTFS_JOBS:-4}"

if [ ! -f "$out" ] || [ "${build}/examples/fbdev_desktop" -nt "$out" ]; then
    mkdir -p "$(dirname "$out")"
    arm-none-linux-gnueabihf-strip "${build}/examples/fbdev_desktop" -o "$out"
fi

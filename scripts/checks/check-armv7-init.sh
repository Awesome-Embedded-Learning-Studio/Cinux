#!/usr/bin/env bash
# The full-boot lane: boot the image behind the init dtb, drip one typed
# probe into the console, and judge the init chain's own words. Same
# runner and same literal discipline as the armv7 lane's arm_boot.

set -uo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
build="${CINUX_ARM_BUILD:-$root/build-armv7}"
mkdir -p "${build}" || exit 1
run_seconds="${CINUX_ARM_RUN_SECONDS:-55}"
qemu="${CINUX_ARM_QEMU:-qemu-system-arm}"
# lightroot assembles the card unless a path is given.
rootfs_target="${CINUX_ARM_ROOTFS_TARGET:-lightroot_rootfs}"
rootfs_image="${CINUX_ARM_ROOTFS:-$build/boot/native-build.ext2}"

# Both the configure and the build ride the lock: a configure that
# regenerates build.ninja under a running builder is the same race the
# build lock already guards against.
flock "${build}/build.lock" cmake -S "$root" -B "$build" -DCINUX_ARCHITECTURE=armv7 >/dev/null || exit 1
build_log="${build}/check-armv7-init.build.log"
# Ninja writes its errors to stdout, so a bare >/dev/null hides the one
# line that says why the card could not be baked. Keep the log and show
# its tail when the build fails. The flock serializes this build against
# the desk check's build: parallel ctest runs both scripts on one build
# directory, and two builders would race on build.ninja.
if ! flock "${build}/build.lock" cmake --build "$build" --target arm_image "$rootfs_target" >"${build_log}" 2>&1; then
    echo "[check-armv7-init] build failed, tail of ${build_log}:" >&2
    tail -n 40 "${build_log}" >&2
    exit 1
fi

exec cmake "-DCINUX_PYTHON_EXECUTABLE=${CINUX_PYTHON_EXECUTABLE:-python3}" \
    "-DQEMU_PROGRAM=$qemu" \
    "-DIMAGE_FILE=$build/kernel/arch/armv7/arm.elf" \
    "-DRUN_SECONDS=$run_seconds" \
    "-DDEVICE_FILE=$build/armv7-init.dtb" \
    "-DDEVICE_ADDR=0x81000000" \
    "-DSD_FILE=$rootfs_image" \
    "-DEXPECTED_TAKEOVER=init lane: kernel_init takes over" \
    "-DEXPECTED_IRQS=init lane: irqs on, init thread starts" \
    "-DEXPECTED_PING=kernel_init: ping 10.0.2.2 answered 0 of 4, launching shell" \
    "-DEXPECTED_SYSINIT=Cinux up" \
    "-DEXPECTED_SHELL_ECHO=armv7-shell-alive" \
    "-DEXPECTED_CINUX_IDS=ids:1000:1000:1000:1000" \
    "-DEXPECTED_ADOPTED=file world seated from the card, sh answers through it" \
    "-DSTDIN_FILE=$root/test/arch/armv7/fixtures/init_stdin.txt" \
    "-DSERIAL_LOG=$build/serial-init.log" \
    -P "$root/cmake/qemu/armv7/boot_check.cmake"

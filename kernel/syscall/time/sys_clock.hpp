/**
 * @file    sys_clock.hpp
 * @brief   Declarations of the wall-and-monotonic clock syscall handlers.
 *
 * @author  Charliechen114514
 * @date    2026-10-17
 * @version 0.3.0
 * @since   0.3.0
 * @ingroup kernel_syscall
 * @copyright Copyright (c) 2026
 */

#pragma once

#include "kernel/syscall/syscall.hpp"

namespace cinux::syscall {
/// Classify supported Linux clock IDs; CPU clocks explicitly report ENOTSUP.
constexpr int ClockIdError(unsigned long long id) {
    if (id == 2 || id == 3) {
        return -95;
    }
    return id == 0 || id == 1 || id == 4 || id == 5 || id == 6 || id == 7 ? 0 : -22;
}

/**
 * @brief         time(tloc): seconds since the epoch.
 *
 * @return        The seconds, or a negative errno.
 * @since         0.3.0
 * @ingroup       kernel_syscall
 */
long long HandleTime(const SyscallFrame& frame);

/**
 * @brief         gettimeofday(tv, tz): wall seconds and microseconds.
 *
 * @return        Zero on success, or a negative errno.
 * @since         0.3.0
 * @ingroup       kernel_syscall
 */
long long HandleGettimeofday(const SyscallFrame& frame);

/**
 * @brief         clock_gettime(clk, tp): seconds and nanoseconds.
 *
 * @return        Zero on success, or a negative errno.
 * @since         0.3.0
 * @ingroup       kernel_syscall
 */
long long HandleClockGettime(const SyscallFrame& frame);

/// The time64 door: the same clock laid down as two eight-byte words,
/// which is what EABI's clock_gettime64 asks for on every port.
long long HandleClockGettime64(const SyscallFrame& frame);

}  // namespace cinux::syscall

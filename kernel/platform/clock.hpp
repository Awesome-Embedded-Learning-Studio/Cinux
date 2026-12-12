/**
 * @file    clock.hpp
 * @brief   The machine's clock sources: a fine-grained counter and a tick source.
 *
 *
 * @author  Charliechen114514
 * @date    2026-11-12
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_platform
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace cinux::platform {

/// Is a fine-grained free-running timer available for bounded device waits?
[[nodiscard]] bool HasFineClock();

/// Nanoseconds since boot, or zero when the port has only the coarse tick.
[[nodiscard]] unsigned long long FineClockNanoseconds();

/// Wall seconds at boot, or zero on boards without a real-time clock.
[[nodiscard]] unsigned long long BootWallSeconds();

}  // namespace cinux::platform

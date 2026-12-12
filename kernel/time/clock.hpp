/**
 * @file    clock.hpp
 * @brief   Kernel time sources independent of the calling process and user ABI.
 * @author  Charliechen114514
 * @date    2026-12-12
 * @version 0.1
 * @since   0.3.0
 * @ingroup kernel_time
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace cinux::time {

/** @brief Read elapsed time. @return Nanoseconds since boot, falling back to ticks. */
[[nodiscard]] unsigned long long MonotonicNanoseconds();

/** @brief Read the wall clock. @return Nanoseconds since the Unix epoch. */
[[nodiscard]] unsigned long long RealtimeNanoseconds();

}  // namespace cinux::time

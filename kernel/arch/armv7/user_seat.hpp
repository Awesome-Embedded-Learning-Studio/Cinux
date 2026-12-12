/**
 * @file    user_seat.hpp
 * @brief   ARMv7 user-task return and exit services.
 * @author  Charliechen114514
 * @date    2026-11-13
 * @version 0.2.0
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace cinux::armv7 {

/// Park the user frame and resume the waiting kernel task.
[[noreturn]] void SeatReturnToKernel();

/// True while a scheduled user process owns the current trap.
[[nodiscard]] bool SeatWorldActive();

/// Record the exit status and resume the waiting kernel task.
[[noreturn]] void SeatExit(unsigned long status);

/// Terminate the task after a fault the resolver could not repair.
[[noreturn]] void SeatFaultDeath();

}  // namespace cinux::armv7

/**
 * @file    isr.hpp
 * @brief   Private ARMv7 exception handlers used by the vector dispatcher.
 * @author  Charliechen114514
 * @date    2026-11-12
 * @version 0.2
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace cinux::arch {
struct UserTrap;
}  // namespace cinux::arch

namespace cinux::armv7 {
/// Borrow the active user frame during fork, before returning from the trap.
[[nodiscard]] const arch::UserTrap& CurrentTrap();
}  // namespace cinux::armv7

/** @brief Dispatch a kernel-mode interrupt. */
void HandleIrq();
/** @brief Report a kernel-mode data abort. */
void HandleDataAbort();

extern "C" {
/// Handle a supervisor call and return the frame to resume.
cinux::arch::UserTrap* c_svc_dispatch(cinux::arch::UserTrap* trap);
/// Service an interrupt and return the frame to resume.
cinux::arch::UserTrap* c_irq_trap(cinux::arch::UserTrap* trap);
/// Handle a data abort from the dispatcher or the assembly vector.
cinux::arch::UserTrap* c_abort_trap(cinux::arch::UserTrap* trap);
/// Handle an instruction fetch abort.
cinux::arch::UserTrap* c_prefetch_trap(cinux::arch::UserTrap* trap);
}

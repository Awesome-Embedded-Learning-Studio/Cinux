/**
 * @file    frame_bridge.hpp
 * @brief   The armv7 service-call frame as the neutral syscall frame.
 *
 * The neutral syscall layer speaks one register picture; its names
 * came from the first port, but the seats are plain: the number, the
 * caller's stack, the return address, the flags, and six arguments.
 * This bridge maps the armv7 trap onto those seats and back, so the
 * neutral handlers serve armv7 processes without knowing the port.
 *
 * @author  Charliechen114514
 * @date    2026-11-13
 * @version 0.1.0
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace cinux::syscall {
struct SyscallFrame;
}  // namespace cinux::syscall

namespace cinux::arch {
struct UserTrap;
}  // namespace cinux::arch

namespace cinux::arch::frame {

/**
 * @brief         Loads the neutral frame picture from an armv7 trap.
 * @param[in]     trap   The saved service-call registers.
 * @param[out]    frame  Receives the neutral seating.
 * @note          The callee-saved seats carry the armv7 banked words
 *                so signal delivery and sigreturn preserve every user
 *                register, including the separate user LR bank.
 * @since         0.1.0
 * @ingroup       kernel_arch
 */
void Load(const UserTrap& trap, cinux::syscall::SyscallFrame& frame);

/**
 * @brief         Writes the neutral frame's verdict back into the trap.
 * @param[in]     frame  The neutral seating after the handler ran.
 * @param[out]    trap   The trap the stub will return through.
 * @note          The answer, PC, stack and flags return through the neutral
 *                seats; the packed callee-saved seats restore the full
 *                register image on sigreturn.
 * @since         0.1.0
 * @ingroup       kernel_arch
 */
void Store(const cinux::syscall::SyscallFrame& frame, UserTrap& trap);

}  // namespace cinux::arch::frame

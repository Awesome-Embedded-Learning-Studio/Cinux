/**
 * @file    uaccess.hpp
 * @brief   The one door kernel code crosses to touch user memory.
 *
 * Bounds checks run before the port-specific copy or atomic operation.
 * Pointers are passed as raw syscall words, even on 32-bit targets.
 *
 * @author  Charliechen114514
 * @date    2026-10-23
 * @version 0.3.0
 * @since   0.3.0
 * @ingroup kernel_syscall
 * @copyright Copyright (c) 2026
 */

#pragma once

#include "kernel/syscall/user_range.hpp"

namespace cinux::syscall::uaccess {

/**
 * @brief         Records whether this machine serves SMAP windows.
 *
 * @param[in]     supported   The CPUID answer for SMAP, taken once at
 *                            boot and again in each test world.
 * @note          stac and clac fault with \#UD on a processor whose
 *                CPUID answer lacks SMAP, so the copies reach for the
 *                window only when this bit says the machine has one.
 * @since         0.3.0
 * @ingroup       kernel_syscall
 */
void ArmWindows(bool supported);

/**
 * @brief         Moves bytes from a user address into kernel memory.
 *
 * @param[out]    destination   Kernel destination; caller owns the storage.
 * @param[in]     source        User source address as the syscall carried it.
 * @param[in]     bytes         How many bytes to move; zero succeeds without
 *                              touching anything.
 * @return        True when the range answered and the bytes moved;
 *                              false when the range refused.
 * @note          The copy runs inside the SMAP window when armed. The
 *                              caller must not hold this window across
 *                              anything that can block or schedule — take
 *                              what is needed, give it back, then wait.
 * @since         0.3.0
 * @ingroup       kernel_syscall
 */
[[nodiscard]] bool CopyFromUser(void* destination, Word source, Word bytes);

/**
 * @brief         Moves bytes from kernel memory to a user address.
 *
 * @param[in]     destination   User destination address as the syscall
 *                              carried it.
 * @param[in]     source        Kernel source; caller owns the storage.
 * @param[in]     bytes         How many bytes to move; zero succeeds without
 *                              touching anything.
 * @return        True when the range answered and the bytes moved;
 *                              false when the range refused.
 * @note          Same window discipline as CopyFromUser: the window
 *                              opens for the move and closes before the
 *                              caller proceeds.
 * @since         0.3.0
 * @ingroup       kernel_syscall
 */
[[nodiscard]] bool CopyToUser(Word destination, const void* source, Word bytes);

/// Atomically compare a writable aligned user word, returning false on access failure.
bool CompareExchangeWord(Word address, unsigned& expected, unsigned desired);

}  // namespace cinux::syscall::uaccess

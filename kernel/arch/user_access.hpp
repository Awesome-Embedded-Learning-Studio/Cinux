/**
 * @file    user_access.hpp
 * @brief   User-memory operations used by the syscall layer.
 * @author  Charliechen114514
 * @date    2026-11-12
 * @version 0.2
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace cinux::arch {

/**
 * @brief         Copies bytes between a kernel address and a user address.
 * @param[in]     destination   Address to write.
 * @param[in]     source        Address to read.
 * @param[in]     bytes         Number of bytes to copy.
 * @return        False when the range cannot be used.
 * @since         0.1.0
 * @ingroup       kernel_arch
 */
bool MoveUserBytes(unsigned long long destination, unsigned long long source,
                   unsigned long long bytes);

/**
 * @brief         Accept the common user-window setup request.
 * @param[in]     supported   Enable supervisor access windows when supported.
 * @since         0.1.0
 * @ingroup       kernel_arch
 */
void ArmUserWindows(bool supported);

/**
 * @brief         Attempt an atomic compare-exchange on a user word.
 * @param[in]     address    Address of the word.
 * @param[in,out] expected   Expected value, updated on mismatch.
 * @param[in]     desired    Value to store on a match.
 * @return        True if the access completed, including a comparison mismatch.
 * @since         0.1.0
 * @ingroup       kernel_arch
 */
bool CompareExchangeUserWord(unsigned long long address, unsigned& expected, unsigned desired);

}  // namespace cinux::arch

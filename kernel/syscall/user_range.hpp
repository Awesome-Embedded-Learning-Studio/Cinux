/**
 * @file    user_range.hpp
 * @brief   Bounds checks shared by syscall handlers and user copies.
 * @author  Charliechen114514
 * @date    2026-12-12
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_syscall
 * @copyright Copyright (c) 2026
 */

#pragma once

#include "kernel/arch/space.hpp"

namespace cinux::syscall {

using Word                       = unsigned long long;
constexpr Word kUserAddressLimit = arch::space::kUserTop;

/** @brief Test user address bounds, not mappings. @return True for a non-empty user range. */
[[nodiscard]] bool UserRangeReadable(Word start, Word bytes);

/** @brief Test the write range before copying. @return True for a non-empty user range. */
[[nodiscard]] bool UserRangeWritable(Word start, Word bytes);

}  // namespace cinux::syscall

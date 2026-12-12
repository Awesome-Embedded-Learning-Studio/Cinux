/** @file sys_positioned.hpp
 * @brief Positioned writes and file length changes.
 * @ingroup kernel_syscall
 */
#pragma once
#include "kernel/syscall/syscall.hpp"
namespace cinux::syscall {
/// Write at an explicit offset without advancing the descriptor cursor.
long long HandlePwrite(const SyscallFrame& frame);
/// Write a vector at an explicit offset without advancing the cursor.
long long HandlePwritev(const SyscallFrame& frame);
/// Resize the regular file named by a path.
long long HandleTruncate(const SyscallFrame& frame);
/// Resize the regular file held by a writable descriptor.
long long HandleFtruncate(const SyscallFrame& frame);
}

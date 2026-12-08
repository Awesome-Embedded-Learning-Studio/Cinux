#pragma once
#include "kernel/syscall/syscall.hpp"

namespace cinux::syscall {
/// Linux utimensat, including the NULL-path descriptor form used by futimens.
long long HandleUtimensat(const SyscallFrame& frame);
/// ARM EABI time64 uses two signed 64-bit words per timestamp.
long long HandleUtimensatTime64(const SyscallFrame& frame);
}

/**
 * @file    signal_frame.hpp
 * @brief   x86-64 signal context and Linux ucontext layout.
 * @author  Charliechen114514
 * @date    2026-12-12
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */
#pragma once

#include <cstddef>

#include "kernel/arch/context.hpp"
#include "kernel/syscall/signal.hpp"
#include "kernel/syscall/syscall.hpp"

namespace cinux::arch {

/// Linux x86-64 ucontext prefix and complete libc sigset storage.
struct SignalUserContext {
    unsigned long long flags = 0, link = 0;
    unsigned long long stack_pointer = 0;
    unsigned int       stack_flags = 2, padding = 0;
    unsigned long long stack_size = 0;
    unsigned long long registers[23]{};
    unsigned long long fpstate = 0;
    unsigned long long reserved[8]{};
    unsigned long long mask[16]{};
};
static_assert(offsetof(SignalUserContext, registers) == 40);
static_assert(offsetof(SignalUserContext, mask) == 296);

/// The interrupted registers are the exact same sixteen words as the entry frame.
struct alignas(16) SigReturnContext {
    syscall::SyscallFrame  saved{};
    cinux::syscall::SigSet old_blocked;  ///< The mask before delivery widened it.
    unsigned long long     reserved{};   ///< Delivery flags selecting the public ucontext.
    SignalUserContext      context{};    ///< Handler-visible Linux ucontext.
    unsigned char          info[128]{};  ///< Handler-visible Linux siginfo.
    arch::FpuImage         fpu{};        ///< Interrupted x87, MXCSR and SSE state.
};
static_assert(sizeof(SigReturnContext) % 16 == 0);
static_assert(offsetof(SigReturnContext, old_blocked) == 128);
static_assert(offsetof(SigReturnContext, context) == 144);

}  // namespace cinux::arch

/**
 * @file    signal_delivery.hpp
 * @brief   Port boundary for constructing the user ABI's signal frame.
 * @author  Charliechen114514
 * @date    2026-12-12
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */
#pragma once

#include "kernel/syscall/signal.hpp"

namespace cinux::proc {
struct PendingSignal;
struct Task;
}  // namespace cinux::proc

namespace cinux::syscall {
struct SyscallFrame;
}  // namespace cinux::syscall

namespace cinux::arch {

/// A synchronous request. The process layer has already chosen the stack and mask.
struct SignalDelivery {
    const proc::Task&          task;
    int                        number;
    const syscall::SigAction&  action;
    syscall::SigSet            blocked_before;
    const proc::PendingSignal& details;
    unsigned long long         top;
    bool                       already_alternate;
};

/**
 * @brief Prepare the user stack and register image for handler entry.
 * @param[in,out] frame Interrupted registers, rewritten on success.
 * @param[in] delivery Selected signal, disposition and stack.
 * @return False if the context does not fit or cannot be written.
 */
[[nodiscard]] bool BuildSignalFrame(syscall::SyscallFrame& frame, const SignalDelivery& delivery);

}  // namespace cinux::arch

/**
 * @file    signal_frame.hpp
 * @brief   Linux ARM signal delivery and return frame layout.
 * @author  Charliechen114514
 * @date    2026-12-12
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace cinux::syscall {
struct SyscallFrame;

/// ARM legacy sigreturn: the ucontext starts directly at sp.
long long HandleArmSigreturn(const SyscallFrame& frame);
}  // namespace cinux::syscall

namespace cinux::arch {

// Linux ARM rt_sigframe: siginfo, ucontext (including the reserved
// coprocessor area), and two return instructions. No x86 return slot.
struct ArmSignalFrame {
    unsigned int info[32]{};
    unsigned int flags{}, link{}, stack[3]{};
    unsigned int trap_no{}, error_code{}, oldmask{};
    unsigned int regs[18]{};  // r0-r15, CPSR, fault address
    unsigned int mask[32]{};
    alignas(8) unsigned int regspace[128]{};
    unsigned int retcode[2]{};
};
static_assert(__builtin_offsetof(ArmSignalFrame, regs) == 160);
static_assert(__builtin_offsetof(ArmSignalFrame, mask) == 232);
static_assert(sizeof(ArmSignalFrame) == 880);

/** @brief Save the caller's integer registers for a signal handler. */
void SaveSignalRegisters(const syscall::SyscallFrame& frame, ArmSignalFrame& image);

/** @brief Restore the user registers when a signal handler returns. */
void RestoreSignalRegisters(const ArmSignalFrame& image, syscall::SyscallFrame& frame);

}  // namespace cinux::arch

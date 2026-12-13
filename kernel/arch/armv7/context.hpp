/**
 * @file    context.hpp
 * @brief   The armv7 register image a cooperative switch saves.
 *
 * A switch happens at a function-call boundary, so only the callee-saved
 * registers travel: r4 through r11, the stack pointer, the return
 * address, and SPSR — without SPSR a switch out of a supervisor call
 * would resume in the wrong mode. Hard-float callers can also leave
 * live values in d8-d15 across a yield or a blocking library call.
 *
 * @author  Charliechen114514
 * @date    2026-11-12
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

#include <cstddef>

namespace cinux::arch {

/// Reserved for the separate interrupt-entry FPU gate, not cooperative calls.
struct FpuImage {
    unsigned long long words[64];
};

/// The register image context_switch.S moves with plain offsets.
struct CpuContext {
    unsigned long r4;
    unsigned long r5;
    unsigned long r6;
    unsigned long r7;
    unsigned long r8;
    unsigned long r9;
    unsigned long r10;
    unsigned long r11;
    unsigned long sp;
    unsigned long lr;
    unsigned long spsr;

    /// The user-mode link register, r14_usr. r14 is banked per mode, so
    /// the supervisor's `lr` above never carries the user's; a task that
    /// is switched out inside a service call would otherwise hand the
    /// next world's r14_usr to its caller. The word fills the padding
    /// between spsr and the 64-bit segment bases.
    unsigned long user_lr = 0;

    /// No segment bases exist on this port; the fields keep the shared
    /// switch code compilable and stay zero.
    unsigned long long fs_base = 0;
    unsigned long long gs_base = 0;

    /// The thread pointer: TPIDRURO is one register per CPU, so a
    /// task's libc TLS base rides in its image and is reloaded on the
    /// way back in. Without it one process's set_tls would follow the
    /// CPU into the next process, and an errno write would land in a
    /// stranger's heap.
    unsigned long tpidruro = 0;
    /// The interrupt bits (CPSR I and F) a cooperative switch carries:
    /// x86 rides IF in the saved RFLAGS; this port parks the bits here
    /// so a task switched out with the gate shut reopens its own gate
    /// on resume, and a fresh task starts with the gate open.
    unsigned long irq_bits = 0;
    unsigned long long vfp_preserved[8]{};  ///< AAPCS32 callee-saved d8-d15.
    unsigned long      fpscr = 0;
};

static_assert(offsetof(CpuContext, spsr) == 10 * sizeof(unsigned long),
              "the switch moves eleven words");
static_assert(offsetof(CpuContext, user_lr) == 44,
              "the user link register sits where the switch reads it");
static_assert(offsetof(CpuContext, irq_bits) == 68,
              "the cooperative switch reads the irq bits at 68");
static_assert(offsetof(CpuContext, tpidruro) == 64,
              "the thread pointer sits where the switch reads it");
static_assert(offsetof(CpuContext, vfp_preserved) == 72);
static_assert(offsetof(CpuContext, fpscr) == 136);
static_assert(sizeof(CpuContext) == 144);

/// Saves the running world into `from` and resumes `to` in the same mode.
extern "C" void ContextSwitch(CpuContext* from, const CpuContext* to);

/// Saves `from` and resumes `to` through an exception return: the loaded
/// SPSR picks the mode, so a user task resumes as user.
extern "C" void ContextSwitchIntoUser(CpuContext* from, const CpuContext* to);

/**
 * @brief         Reports whether a user pointer is addressable as one
 *                word on this port.
 * @param[in]     value   The address in question.
 * @return        True whenever the value fits the 32-bit user space —
 *                this port has no non-canonical hole, so the answer is
 *                the same check the caller's limit already made.
 * @since         0.1.0
 * @ingroup kernel_arch
 */
[[nodiscard]] constexpr bool IsCanonicalAddress(unsigned long long value) {
    return (value & 0xFFFFFFFF00000000ULL) == 0ULL;
}

}  // namespace cinux::arch

extern "C" {

/// The first instruction of a freshly built task: r4 holds the body and
/// r5 the exit hook, so a body that returns still lands in the exit path.
void TaskTrampoline();

}  // extern "C"

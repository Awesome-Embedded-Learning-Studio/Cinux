#include <cxxabi.h>

#include <atomic>
#include <bit>

#include "cinux/assert.hpp"
#include "kernel/arch/instructions.hpp"
#include "kernel/arch/irq_guard.hpp"
#include "kernel/arch/per_cpu.hpp"
#include "kernel/arch/per_cpu_config.hpp"

namespace {

// cxxabi.h selects the ABI's guard type through a target-specific internal header.
using Guard = __cxxabiv1::__guard;  // NOLINT(misc-include-cleaner)
static_assert(std::atomic_ref<Guard>::is_always_lock_free);
static_assert(std::atomic_ref<Guard>::required_alignment <= alignof(Guard));
static_assert(std::endian::native == std::endian::little);

// GCC tests byte zero on x86-64 and bit zero on ARM EABI. While constructing,
// leave that whole byte clear. Byte one holds cpu_id + 1 (zero means idle).
constexpr Guard    kReady     = 1;
constexpr unsigned kOwnerUnit = 1U << 8U;
constexpr unsigned kIrqWasOn  = 1U << 16U;
static_assert(cinux::arch::per_cpu::kMaxCpus < kIrqWasOn / kOwnerUnit);

void finish(Guard& storage, Guard next) {
    const std::atomic_ref<Guard> kGuard(storage);
    // Only the owner can change a busy word. Publish the object (or reset
    // after abort) before allowing the local timer to preempt this CPU.
    const auto kPrior = static_cast<unsigned>(kGuard.load(std::memory_order_relaxed));
    kGuard.store(next, std::memory_order_release);
    if ((kPrior & kIrqWasOn) != 0) {
        static_cast<void>(cinux::arch::SaveAndEnableIrq());
    }
}

}  // namespace

// Only kernel code after per-CPU setup uses these hooks. As with a spinlock,
// initializers must be short, non-blocking and must not re-enable interrupts.
// Masking IRQs until release prevents the timer or a same-CPU interrupt from
// preempting the owner and spinning on its unfinished initialization.
int __cxxabiv1::__cxa_guard_acquire(Guard* storage) {
    const std::atomic_ref<Guard> kGuard(*storage);
    for (;;) {
        const auto kFlags = cinux::arch::SaveAndDisableIrq();
        const auto kOwner = (cinux::arch::per_cpu::PerCpu::self().cpu_id + 1U) * kOwnerUnit;
        const auto kBusy  = kOwner | (cinux::arch::IrqWasEnabled(kFlags) ? kIrqWasOn : 0U);
        Guard      state  = 0;
        if (kGuard.compare_exchange_strong(state, static_cast<Guard>(kBusy),
                                           std::memory_order_acquire)) {
            return 1;
        }
        cinux::base::safety::Check((static_cast<unsigned>(state) & ~kIrqWasOn) != kOwner,
                                   "recursive local static initialization");
        cinux::arch::RestoreIrq(kFlags);
        // A contender can service interrupts while waiting. Re-elect an owner
        // after abort, taking a fresh snapshot in case the task migrated.
        while (state != 0) {
            if (state == kReady) {
                return 0;
            }
            cinux::arch::CpuRelax();
            state = kGuard.load(std::memory_order_acquire);
        }
    }
}

void __cxxabiv1::__cxa_guard_release(Guard* storage) noexcept {
    finish(*storage, kReady);
}

void __cxxabiv1::__cxa_guard_abort(Guard* storage) noexcept {
    finish(*storage, 0);
}

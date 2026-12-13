#include <cxxabi.h>

#include <array>
#include <atomic>
#include <memory>

#include "cinux/bit_ops/bitmask.hpp"
#include "cinux/memory.hpp"
#include "cinux/ptr.hpp"
#include "kernel/arch/instructions.hpp"
#include "kernel/arch/irq_guard.hpp"
#include "kernel/arch/per_cpu.hpp"
#include "kernel/arch/x86_64/gdt.hpp"
#include "kernel/arch/x86_64/platform/acpi/acpi.hpp"
#include "kernel/arch/x86_64/platform/acpi/madt.hpp"
#include "kernel/arch/x86_64/smp.hpp"
#include "kernel/boot/print.hpp"
#include "kernel/mm/layout.hpp"
#include "kernel/mm/pmm.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/spinlock.hpp"
#include "kernel/proc/task.hpp"
#include "test/kernel/lib/stdlib_cases.hpp"
#include "test_assert.hpp"
#include "test_case.hpp"

namespace {

std::atomic<unsigned int> g_cpu_mask{0};
std::atomic<unsigned int> g_ipi_stage{0};
// Publish the address of a stable owner, not a mutable shared_ptr. Both workers
// exercise the same control block while their local owners come and go.
using CounterOwner = std::shared_ptr<std::atomic<unsigned>>;
std::atomic<const CounterOwner*> g_counter{nullptr};
unsigned int              g_increments = 0;
cinux::proc::Spinlock     g_contended_lock;

void check_local_interrupt_fpu() {
    const cinux::arch::IrqGuard             kIrq;
    const std::array<unsigned long long, 2> kExpected{0xFEDCBA9876543210ULL, 0x0123456789ABCDEFULL};
    std::array<unsigned long long, 2>       observed{};
    asm volatile("movdqu %1, %%xmm0\n\tint $0xE0\n\tmovdqu %%xmm0, %0"
                 : "=m"(observed)
                 : "m"(kExpected)
                 : "xmm0", "memory");
    ASSERT_TRUE(cinux::base::EqualBytes(kExpected.data(), observed.data(), sizeof(kExpected)));
    asm volatile("movdqu %1, %%xmm0\n\tint $0x30\n\tmovdqu %%xmm0, %0"
                 : "=m"(observed)
                 : "m"(kExpected)
                 : "xmm0", "memory");
    ASSERT_TRUE(cinux::base::EqualBytes(kExpected.data(), observed.data(), sizeof(kExpected)));
}

void check_ipi_idle(unsigned int cpu) {
    const cinux::arch::IrqGuard kIrq;
    if (cpu == 0) {
        while (g_ipi_stage.load(std::memory_order_acquire) != 1) {
            cinux::arch::CpuRelax();
        }
        cinux::arch::smp::NotifyRunnable();
        while (g_ipi_stage.load(std::memory_order_acquire) != 2) {
            cinux::arch::CpuRelax();
        }
        return;
    }
    const auto kTopology =
        cinux::driver::acpi::FindInterruptTopology(cinux::driver::acpi::FindRootPointer());
    auto* const kTimer = cinux::base::PtrAt<volatile unsigned int>(
        cinux::mm::IoremapVirt(kTopology.local_apic_address) + 0x320);
    const auto kPrior   = *kTimer;
    *kTimer             = kPrior | cinux::base::bit::MaskBit<unsigned int>(16).raw;
    const auto& seen    = cinux::arch::per_cpu::PerCpu::self().reschedule_interrupts;
    const auto  kBefore = seen.load(std::memory_order_relaxed);
    g_ipi_stage.store(1, std::memory_order_release);
    while (seen.load(std::memory_order_relaxed) == kBefore) {
        cinux::arch::EnableIrqAndHalt();
        asm volatile("cli" : : : "memory");
    }
    *kTimer = kPrior;
    g_ipi_stage.store(2, std::memory_order_release);
}

bool registered(unsigned long long pid) {
    return cinux::proc::Scheduler::self().with_task(
        pid, []([[maybe_unused]] cinux::proc::Task& task) {});
}

bool irq_enabled() {
    const auto kFlags = cinux::arch::SaveAndDisableIrq();
    cinux::arch::RestoreIrq(kFlags);
    return cinux::arch::IrqWasEnabled(kFlags);
}

void static_guard_retry() {
    ASSERT_TRUE(irq_enabled());
    using Guard = __cxxabiv1::__guard;  // NOLINT(misc-include-cleaner) ABI type from cxxabi.h
    Guard outer{};
    Guard nested{};
    ASSERT_EQ(__cxxabiv1::__cxa_guard_acquire(&outer), 1);
    // Record observations, but do not run the test reporter under an active guard.
    const bool kMasked = !irq_enabled() && (static_cast<unsigned>(outer) & 0xffU) == 0;
    const bool kNested = __cxxabiv1::__cxa_guard_acquire(&nested) == 1;
    if (kNested) {
        __cxxabiv1::__cxa_guard_release(&nested);
    }
    const bool kStillMasked = !irq_enabled();
    __cxxabiv1::__cxa_guard_abort(&outer);
    ASSERT_TRUE(kMasked && kNested && kStillMasked && irq_enabled());
    ASSERT_EQ(__cxxabiv1::__cxa_guard_acquire(&outer), 1);
    __cxxabiv1::__cxa_guard_release(&outer);
    const bool kPublished = outer == 1 && irq_enabled();
    ASSERT_TRUE(kPublished);
    ASSERT_EQ(__cxxabiv1::__cxa_guard_acquire(&outer), 0);
    ASSERT_TRUE(irq_enabled());
}

std::atomic<unsigned> g_static_attempts{0};
std::atomic<unsigned> g_static_calls{0};
std::atomic<unsigned> g_static_readers{0};

// Both CPUs must reach the call before the initializer can publish the object.
// Readers must see its non-atomic payload, including the last field written.
struct Payload {
    unsigned first;
    unsigned last;
};

const Payload& shared_payload() {
    static const Payload kPayload = [] {
        const auto kTicket = g_static_calls.fetch_add(1, std::memory_order_relaxed);
        while (g_static_attempts.load(std::memory_order_acquire) != 2) {
            cinux::arch::CpuRelax();
        }
        return Payload{.first = kTicket, .last = irq_enabled() ? 0U : 0xc1a0U};
    }();
    return kPayload;
}

void check_static_publication() {
    g_static_attempts.fetch_add(1, std::memory_order_release);
    const auto& value = shared_payload();
    if (value.first == 0 && value.last == 0xc1a0U && &shared_payload() == &value &&
        !irq_enabled()) {
        g_static_readers.fetch_add(1, std::memory_order_relaxed);
    }
}

std::atomic<unsigned> g_thread_passes{};

void cross_core_worker() {
    auto& scheduler = cinux::proc::Scheduler::self();
    {
        const cinux::arch::IrqGuard kIrq;
        const unsigned int          kCpu = cinux::arch::per_cpu::PerCpu::self().cpu_id;
        g_cpu_mask.fetch_or(
            cinux::base::bit::MaskBit<unsigned int>(static_cast<unsigned char>(kCpu)).raw,
            std::memory_order_acq_rel);
        while (g_cpu_mask.load(std::memory_order_acquire) != 3) {
            cinux::arch::CpuRelax();
        }
        check_static_publication();
        check_local_interrupt_fpu();
        check_ipi_idle(kCpu);
    }
    const auto* const kOwner = g_counter.load(std::memory_order_acquire);
    for (unsigned int round = 0; round < 256; ++round) {
        const auto kHeld = *kOwner;
        kHeld->fetch_add(1, std::memory_order_relaxed);
        {
            const cinux::arch::IrqGuard kIrq;
            ASSERT_EQ(std::atomic_ref(scheduler.current()->on_cpu).load(std::memory_order_acquire),
                      static_cast<int>(cinux::arch::per_cpu::PerCpu::self().cpu_id));
        }
        {
            const auto kGuard = g_contended_lock.guard();
            ++g_increments;
        }
        scheduler.yield();
    }
    if (cinux::test::stdlib::ThreadCases()) {
        g_thread_passes.fetch_add(1, std::memory_order_release);
    }
}

void check_static_readers() {
    ASSERT_EQ(g_thread_passes.load(std::memory_order_acquire), 2U);
    ASSERT_EQ(g_static_calls.load(std::memory_order_relaxed), 1U);
    ASSERT_EQ(g_static_readers.load(std::memory_order_relaxed), 2U);
}

void check_shared_counter(const CounterOwner& counter) {
    ASSERT_EQ(counter.use_count(), 1L);
    ASSERT_EQ(counter->load(std::memory_order_relaxed), 512U);
}

void cross_core_dispatch() {
    ASSERT_TRUE(cinux::arch::smp::BootSecondaryCpus());
    auto& scheduler = cinux::proc::Scheduler::self();
    auto* first = cinux::proc::TaskBuilder{}.set_entry(cross_core_worker).set_name("smp-a").build();
    auto* second =
        cinux::proc::TaskBuilder{}.set_entry(cross_core_worker).set_name("smp-b").build();
    ASSERT_TRUE(first != nullptr);
    ASSERT_TRUE(second != nullptr);
    const auto kCounter = std::make_shared<std::atomic<unsigned>>(0U);
    g_counter.store(&kCounter, std::memory_order_release);
    scheduler.seat(*first);
    scheduler.seat(*second);
    const auto kFirstPid  = first->pid;
    const auto kSecondPid = second->pid;
    scheduler.set_preemption(true);
    cinux::arch::smp::EnableSecondaryDispatch();
    while (registered(kFirstPid) || registered(kSecondPid)) {
        scheduler.run_until_done();
    }
    g_counter.store(nullptr, std::memory_order_release);
    check_shared_counter(kCounter);
    ASSERT_EQ(g_cpu_mask.load(std::memory_order_acquire), 3U);
    check_static_readers();
    {
        const auto kGuard = g_contended_lock.guard();
        ASSERT_EQ(g_increments, 512U);
    }
    ASSERT_TRUE(!registered(kFirstPid));
    ASSERT_TRUE(!registered(kSecondPid));
}

void compare_identity(const cinux::arch::smp::CpuMechanisms& secondary, unsigned int cpu) {
    const auto& bsp = cinux::arch::smp::Mechanisms(0);
    ASSERT_EQ(secondary.magic, 0xA5C0FFEEU);
    ASSERT_EQ(secondary.cpu_id, cpu);
    ASSERT_TRUE(secondary.apic_id != bsp.apic_id);
    ASSERT_EQ(secondary.cr4, bsp.cr4);
}

void compare_owned_tables(const cinux::arch::smp::CpuMechanisms& secondary) {
    const auto& bsp = cinux::arch::smp::Mechanisms(0);
    ASSERT_TRUE(secondary.gdt_base != bsp.gdt_base);
    ASSERT_TRUE(secondary.tss_base != bsp.tss_base);
    ASSERT_EQ(secondary.tss_base, secondary.owned_tss);
    ASSERT_EQ(secondary.task_register, cinux::arch::gdt::kSelectorTss);
    ASSERT_TRUE(secondary.timer_interrupts > 0);
}

void compare_syscall(const cinux::arch::smp::CpuMechanisms& secondary) {
    const auto& bsp = cinux::arch::smp::Mechanisms(0);
    cinux::print::Println("[smp selfcheck] BSP EFER %llx, AP EFER %llx, CR4 %llx/%llx", bsp.efer,
                          secondary.efer, bsp.cr4, secondary.cr4);
    ASSERT_EQ(secondary.efer, bsp.efer);
    ASSERT_EQ(secondary.lstar, bsp.lstar);
    ASSERT_EQ(secondary.star, bsp.star);
    ASSERT_EQ(secondary.sfmask, bsp.sfmask);
}

void ap_mechanism_readback() {
    using namespace cinux::arch::smp;
    ASSERT_TRUE(BootSecondaryCpus());
    ASSERT_EQ(OnlineCpuCount(), 2U);
    const auto& bsp = Mechanisms(0);
    ASSERT_TRUE(bsp.lstar != 0);
    for (unsigned int cpu = 1; cpu < OnlineCpuCount(); ++cpu) {
        const auto& secondary = Mechanisms(cpu);
        compare_identity(secondary, cpu);
        compare_owned_tables(secondary);
        compare_syscall(secondary);
    }
}

void partial_boot_tables_release() {
    auto&         ledger  = cinux::mm::Pmm::self();
    const auto    kBefore = ledger.free_page_count();
    unsigned long held    = 0;
    for (;;) {
        const auto kPage = ledger.allocate_page();
        if (kPage.raw == 0) {
            break;
        }
        *cinux::base::PtrAt<unsigned long>(cinux::mm::DirectMapVirt(kPage.raw)) = held;
        held                                                                    = kPage.raw;
    }
    std::array<bool, 4>          refused{};
    std::array<unsigned long, 4> remaining{};
    for (unsigned int budget = 0; budget < refused.size(); ++budget) {
        if (budget != 0) {
            if (held == 0) {
                break;
            }
            const auto kPage = held;
            held             = *cinux::base::PtrAt<unsigned long>(cinux::mm::DirectMapVirt(held));
            ledger.free_page(cinux::base::PhysAddr{kPage});
        }
        refused[budget]   = !cinux::arch::smp::BootSecondaryCpus();
        remaining[budget] = ledger.free_page_count();
    }
    while (held != 0) {
        const auto kPage = held;
        held             = *cinux::base::PtrAt<unsigned long>(cinux::mm::DirectMapVirt(held));
        ledger.free_page(cinux::base::PhysAddr{kPage});
    }
    ASSERT_EQ(ledger.free_page_count(), kBefore);
    for (unsigned int budget = 0; budget < refused.size(); ++budget) {
        ASSERT_TRUE(refused[budget]);
        ASSERT_EQ(remaining[budget], static_cast<unsigned long>(budget));
    }
}

[[gnu::used, gnu::section(".test_cases"),
  gnu::aligned(16)]] constinit const cinux::test::TestCase kSmpCases[]{
    {
        .name = "static init: abort permits retry and nested guards preserve IRQ state",
        .body = static_guard_retry,
    },
    {
        .name = "smp: every partial trampoline mapping allocation is returned on failure",
        .body = partial_boot_tables_release,
    },
    {
        .name = "smp: online APs read back CR4 EFER LSTAR STAR SFMASK against the BSP",
        .body = ap_mechanism_readback,
    },
    {
        .name = "smp: two CPUs initialize one static, dispatch tasks and contend on a spinlock",
        .body = cross_core_dispatch,
    },
};
}

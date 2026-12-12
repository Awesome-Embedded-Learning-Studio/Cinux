#include <atomic>

#include "cinux/addr.hpp"
#include "cinux/assert.hpp"
#include "cinux/bit_ops/bitmask.hpp"
#include "cinux/literal_types.hpp"
#include "cinux/own.hpp"
#include "cinux/ptr.hpp"
#include "cinux/shared.hpp"
#include "framework_kernel.hpp"
#include "kernel/arch/instructions.hpp"
#include "kernel/arch/irq_guard.hpp"
#include "kernel/arch/isr.hpp"
#include "kernel/arch/per_cpu.hpp"
#include "kernel/arch/space_control.hpp"
#include "kernel/arch/x86_64/isr.hpp"
#include "kernel/arch/x86_64/smp.hpp"
#include "kernel/boot/print.hpp"
#include "kernel/mm/address_space.hpp"
#include "kernel/mm/cow.hpp"
#include "kernel/mm/layout.hpp"
#include "kernel/mm/pmm.hpp"
#include "kernel/mm/vma.hpp"
#include "kernel/mm/vmm.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/syscall/mm/sys_mprotect.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/syscall_internal.hpp"
#include "test_assert.hpp"
#include "test_case.hpp"  // NOLINT(misc-include-cleaner) consumed by the TEST() macro body

namespace {

using cinux::base::operator""_KiB;

constexpr unsigned long      kPage      = cinux::arch::page::kSize;
constexpr unsigned long long kSeed      = 0x5EED5EED5EED5EEDULL;
constexpr unsigned long long kOverwrite = 0xBAD0BAD0BAD0BAD0ULL;

std::atomic<unsigned int> g_cpu_mask{0};
std::atomic<unsigned int> g_stage{0};

/// The parent address space for the current round, owned by the test body.
cinux::mm::AddressSpace* g_world     = nullptr;
unsigned long            g_unmapped  = 0;
unsigned long            g_forked    = 0;
unsigned long            g_control   = 0;
unsigned long            g_protected = 0;

std::atomic<bool>         g_write_landed{true};
std::atomic<bool>         g_read_landed{true};
std::atomic<bool>         g_control_answered{false};
std::atomic<unsigned int> g_flush_interrupts{0};
std::atomic<bool>         g_protected_write{true};
std::atomic<bool>         g_private_visible{false};
cinux::proc::Task*        g_owner = nullptr;
cinux::mm::AddressSpace*  g_child = nullptr;

bool registered(unsigned long long pid) {
    return cinux::proc::Scheduler::self().with_task(
        pid, []([[maybe_unused]] cinux::proc::Task& task) {});
}

/// TakeRecoveredVector answers this when the armed fault never fired.
constexpr unsigned long long kNoFault    = 256;
/// Both probes below encode as REX.W, opcode, modrm.
constexpr unsigned long long kProbeBytes = 3;

void raw_store(unsigned long spot, unsigned long long value) {
    asm volatile("movq %%rax, (%%rbx)" : : "a"(value), "b"(spot) : "memory");
}

unsigned long long raw_load(unsigned long spot) {
    unsigned long long value = 0;
    asm volatile("movq (%%rbx), %%rax" : "=a"(value) : "b"(spot) : "memory");
    return value;
}

/// Runs one probe at a time with a fault recovery in front of it. An arm
/// that did not fire stays pending and serves the next probe, because a
/// second arm is refused while one is pending. Whatever is still armed
/// when this goes away is withdrawn: a stray arm would swallow the next
/// page fault anywhere in the kernel.
class FaultStepper {
public:
    FaultStepper() = default;
    ~FaultStepper() { static_cast<void>(cinux::arch::isr::DisarmRecoverableFault()); }
    FaultStepper(const FaultStepper&)            = delete;
    FaultStepper& operator=(const FaultStepper&) = delete;

    /// @return True when the store faulted.
    [[nodiscard]] bool store_faults(unsigned long spot, unsigned long long value) {
        return run([&spot, value] { raw_store(spot, value); });
    }

    /// @return True when the load faulted; value is untouched then.
    [[nodiscard]] bool load_faults(unsigned long spot, unsigned long long& value) {
        return run([&spot, &value] { value = raw_load(spot); });
    }

private:
    template <typename Access>
    bool run(Access&& access) {
        if (!armed_) {
            const bool kArmed = cinux::arch::isr::ArmRecoverableFault(
                cinux::arch::isr::kPageFaultVector, kProbeBytes);
            cinux::base::safety::Check(kArmed, "tlb test could not arm a fault recovery");
            armed_ = true;
        }
        access();
        const bool kFired = cinux::arch::isr::TakeRecoveredVector() != kNoFault;
        armed_            = !kFired;
        return kFired;
    }

    bool armed_ = false;
};

/// Runs on the processor that keeps the stale translations. It loads all
/// three while every page is still writable, waits with interrupts let
/// in, and then probes without any switch that could reload its root.
void hold_stale_translations() {
    const cinux::arch::IrqGuard kIrq;
    cinux::arch::space::SwitchRoot(g_world->root());
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    const unsigned long long kLoaded = *cinux::base::PtrAt<unsigned long long>(g_unmapped);
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    *cinux::base::PtrAt<unsigned long long>(g_forked)  = kLoaded;
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    *cinux::base::PtrAt<unsigned long long>(g_control) = kLoaded;
    raw_store(g_protected, kLoaded);
    const unsigned int kBefore =
        cinux::arch::per_cpu::PerCpu::self().tlb_flush_interrupts.load(std::memory_order_relaxed);
    g_stage.store(1, std::memory_order_release);
    while (g_stage.load(std::memory_order_acquire) < 2) {
        cinux::arch::EnableIrqAndHalt();
        asm volatile("cli" : : : "memory");
    }
    // Raw accesses, not copies through the user-access door: the door
    // answers ranges by walking the tables in software first, which says
    // nothing about what this processor still has cached.
    FaultStepper kStepper;
    g_protected_write.store(!kStepper.store_faults(g_protected, kOverwrite),
                            std::memory_order_relaxed);
    g_stage.store(3, std::memory_order_release);
    while (g_stage.load(std::memory_order_acquire) < 4) {
        cinux::arch::EnableIrqAndHalt();
        asm volatile("cli" : : : "memory");
    }
    g_write_landed.store(!kStepper.store_faults(g_forked, kOverwrite), std::memory_order_relaxed);
    unsigned long long kStale = 0;
    g_read_landed.store(!kStepper.load_faults(g_unmapped, kStale), std::memory_order_relaxed);
    unsigned long long kKept = 0;
    g_control_answered.store(!kStepper.load_faults(g_control, kKept) && kKept == kSeed,
                             std::memory_order_relaxed);
    // Cache the old read-only frame, then let the writer resolve COW.
    static_cast<void>(raw_load(g_forked));
    g_stage.store(5, std::memory_order_release);
    while (g_stage.load(std::memory_order_acquire) < 6) {
        cinux::arch::EnableIrqAndHalt();
        asm volatile("cli" : : : "memory");
    }
    g_private_visible.store(raw_load(g_forked) == kOverwrite, std::memory_order_relaxed);
    g_flush_interrupts.store(
        cinux::arch::per_cpu::PerCpu::self().tlb_flush_interrupts.load(std::memory_order_relaxed) -
            kBefore,
        std::memory_order_relaxed);
    cinux::arch::space::SwitchRoot(cinux::mm::KernelPageRoot());
}

/// Runs on the other processor: the reclaim path and the clone path,
/// each of which must make the first processor drop what it cached.
void rewrite_the_table() {
    {
        const cinux::arch::IrqGuard kIrq;
        while (g_stage.load(std::memory_order_acquire) < 1) {
            cinux::arch::CpuRelax();
        }
    }
    cinux::syscall::SyscallFrame protection{};
    protection.rdi        = g_protected;
    // The second page is a hole: Linux changes the mapped prefix and
    // returns ENOMEM. The first page still needs a remote invalidation.
    protection.rsi        = 2 * kPage;
    protection.rdx        = cinux::syscall::kProtRead;
    auto* self            = cinux::proc::Scheduler::self().current();
    self->space           = g_owner->space;
    self->vmas            = g_owner->vmas;
    const auto kProtected = cinux::syscall::HandleMprotect(protection);
    g_stage.store(2, std::memory_order_release);
    while (g_stage.load(std::memory_order_acquire) < 3) {
        cinux::arch::CpuRelax();
    }
    const bool kReclaimed = cinux::syscall::ReclaimUserSpan(*g_owner, g_unmapped, kPage).ok();
    g_child               = cinux::mm::cow::CloneSharedSpace(*g_world, g_owner->vmas.get());
    const bool kCloned    = g_child != nullptr;
    g_stage.store(4, std::memory_order_release);
    while (g_stage.load(std::memory_order_acquire) < 5) {
        cinux::arch::CpuRelax();
    }
    cinux::arch::space::SwitchRoot(g_world->root());
    const bool kRepaired =
        cinux::mm::cow::TryResolvePageFault(g_forked, cinux::arch::isr::kFaultWasWrite);
    if (kRepaired) {
        raw_store(g_forked, kOverwrite);
    }
    cinux::arch::space::SwitchRoot(cinux::mm::KernelPageRoot());
    g_stage.store(6, std::memory_order_release);
    ASSERT_EQ(kProtected, -static_cast<long long>(cinux::syscall::kEnomem));
    ASSERT_TRUE(kRepaired);
    ASSERT_TRUE(kReclaimed);
    ASSERT_TRUE(kCloned);
}

void tlb_worker() {
    unsigned int kCpu = 0;
    {
        const cinux::arch::IrqGuard kIrq;
        kCpu = cinux::arch::per_cpu::PerCpu::self().cpu_id;
        g_cpu_mask.fetch_or(
            cinux::base::bit::MaskBit<unsigned int>(static_cast<unsigned char>(kCpu)).raw,
            std::memory_order_acq_rel);
        while (g_cpu_mask.load(std::memory_order_acquire) != 3) {
            cinux::arch::CpuRelax();
        }
    }
    if (kCpu == 0) {
        rewrite_the_table();
    } else {
        hold_stale_translations();
    }
}

bool map_seed_page(unsigned long spot) {
    const auto kFrame = cinux::mm::Pmm::self().allocate_page();
    if (kFrame == cinux::base::PhysAddr{}) {
        return false;
    }
    if (!g_world->map_user(spot, kFrame.raw, cinux::arch::page::UserLeafTerms(true, false))) {
        cinux::mm::Pmm::self().free_page(kFrame);
        return false;
    }
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    auto* const kWords =
        cinux::base::PtrAt<unsigned long long>(cinux::mm::DirectMapVirt(kFrame.raw));
    for (unsigned long index = 0; index < kPage / sizeof(*kWords); ++index) {
        kWords[index] = kSeed;
    }
    return true;
}

bool seat_the_world() {
    g_unmapped  = cinux::mm::kUserNullTop + 768_KiB;
    g_forked    = cinux::mm::kUserNullTop + 1024_KiB;
    g_control   = cinux::mm::kUserNullTop + 1280_KiB;
    g_protected = g_control + kPage;
    if (!g_world->init()) {
        return false;
    }
    if (!map_seed_page(g_unmapped) || !map_seed_page(g_forked) || !map_seed_page(g_control) ||
        !map_seed_page(g_protected)) {
        return false;
    }
    g_owner->space = cinux::base::AdoptShared(*g_world);
    g_owner->vmas  = cinux::base::MakeShared<cinux::mm::VmaStore>();
    if (!g_owner->vmas.holds()) {
        return false;
    }
    cinux::mm::VmaRegion kRegion{};
    kRegion.start    = g_unmapped;
    kRegion.end      = g_protected + kPage;
    kRegion.readable = true;
    kRegion.writable = true;
    return g_owner->vmas->register_range(kRegion).ok();
}

bool stale_translations_are_gone() {
    return !g_write_landed.load(std::memory_order_relaxed) &&
           !g_read_landed.load(std::memory_order_relaxed) &&
           g_control_answered.load(std::memory_order_relaxed);
}

unsigned long long page_hash(unsigned long long frame) {
    const auto* words = cinux::base::PtrAt<unsigned long long>(cinux::mm::DirectMapVirt(frame));
    unsigned long long hash = 14695981039346656037ULL;
    for (unsigned long index = 0; index < kPage / sizeof(*words); ++index) {
        hash = (hash ^ words[index]) * 1099511628211ULL;
    }
    return hash;
}

unsigned long long expected_hash(bool copied) {
    unsigned long long hash = 14695981039346656037ULL;
    for (unsigned long index = 0; index < kPage / sizeof(kSeed); ++index) {
        hash = (hash ^ (copied && index == 0 ? kOverwrite : kSeed)) * 1099511628211ULL;
    }
    return hash;
}

}  // namespace

TEST("tlb: another processor observes mprotect, munmap, fork and COW repair") {
    ASSERT_TRUE(cinux::arch::smp::BootSecondaryCpus());
    auto&           scheduler = cinux::proc::Scheduler::self();
    cinux::mm::Pmm& ledger    = cinux::mm::Pmm::self();
    for (unsigned int round = 0; round < 32; ++round) {
        const unsigned long kBefore = ledger.free_page_count();
        g_cpu_mask.store(0, std::memory_order_relaxed);
        g_stage.store(0, std::memory_order_relaxed);
        g_write_landed.store(true, std::memory_order_relaxed);
        g_read_landed.store(true, std::memory_order_relaxed);
        g_control_answered.store(false, std::memory_order_relaxed);
        g_flush_interrupts.store(0, std::memory_order_relaxed);
        g_protected_write.store(true, std::memory_order_relaxed);
        g_private_visible.store(false, std::memory_order_relaxed);
        cinux::mm::AddressSpace world;
        auto                    owner = cinux::base::MakeOwn<cinux::proc::Task>();
        ASSERT_TRUE(owner.holds());
        g_world = &world;
        g_owner = owner.get();
        ASSERT_TRUE(seat_the_world());

        // The stale holder must keep its root the whole time, so no tick may
        // switch it out behind the test's back.
        scheduler.set_preemption(false);
        cinux::proc::Task* const kHolder =
            cinux::proc::TaskBuilder{}.set_entry(tlb_worker).set_name("tlb-holder").build();
        cinux::proc::Task* const kWriter =
            cinux::proc::TaskBuilder{}.set_entry(tlb_worker).set_name("tlb-writer").build();
        ASSERT_TRUE(kHolder != nullptr);
        ASSERT_TRUE(kWriter != nullptr);
        ASSERT_TRUE(scheduler.seat(*kHolder));
        ASSERT_TRUE(scheduler.seat(*kWriter));
        // The pid is assigned by the seat, so it is read afterwards.
        const auto kHolderPid = kHolder->pid;
        const auto kWriterPid = kWriter->pid;
        cinux::arch::smp::EnableSecondaryDispatch();
        while (registered(kHolderPid) || registered(kWriterPid)) {
            scheduler.run_until_done();
        }

        cinux::print::Println(
            "[tlb] flush interrupts=%u, write through stale entry=%u, read through stale entry=%u, "
            "control page answered=%u",
            g_flush_interrupts.load(std::memory_order_relaxed),
            static_cast<unsigned>(g_write_landed.load(std::memory_order_relaxed)),
            static_cast<unsigned>(g_read_landed.load(std::memory_order_relaxed)),
            static_cast<unsigned>(g_control_answered.load(std::memory_order_relaxed)));
        ASSERT_EQ(g_cpu_mask.load(std::memory_order_acquire), 3U);
        ASSERT_GE(g_flush_interrupts.load(std::memory_order_relaxed), 4U);
        ASSERT_FALSE(g_protected_write.load(std::memory_order_relaxed));
        ASSERT_TRUE(g_private_visible.load(std::memory_order_relaxed));
        ASSERT_TRUE(stale_translations_are_gone());
        ASSERT_EQ(page_hash(g_child->translate(g_forked)), expected_hash(false));
        ASSERT_EQ(page_hash(world.translate(g_forked)), expected_hash(true));

        g_child->teardown();
        delete g_child;
        g_child = nullptr;
        g_owner = nullptr;
        g_world = nullptr;
        owner.reset();
        world.teardown();
        ASSERT_EQ(ledger.free_page_count(), kBefore);
    }
    cinux::print::Println("[tlb] 32 dual-CPU rounds passed with complete parent/child page hashes");
}

#include <atomic>
#include <string_view>

#include "cinux/bit_ops/bitmask.hpp"
#include "cinux/result.hpp"
#include "cinux/shared.hpp"
#include "framework_kernel.hpp"
#include "kernel/arch/irq_guard.hpp"
#include "kernel/fs/mount_lease.hpp"
#include "kernel/fs/vfs.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/sync.hpp"
#include "kernel/proc/task.hpp"
#include "test_assert.hpp"
#include "test_case.hpp"  // NOLINT(misc-include-cleaner) consumed by the TEST() macro body

namespace {

using cinux::base::KernelError;
using cinux::base::Result;
using cinux::fs::FsDirent;
using cinux::fs::FsNode;
using cinux::fs::FsStat;

constexpr auto kNotSupported  = KernelError::kNotSupported;
constexpr auto kInterruptFlag = cinux::base::bit::MaskBit<unsigned long long>(9);

/// One mount-table backend whose flush counts itself and either answers
/// at once or sleeps on a gate. The sleeping one publishes "entered"
/// first, so a partner task knows the flush is inside the backend.
struct FlushProbe {
    cinux::proc::Semaphore* gate      = nullptr;
    std::atomic<bool>*      entered   = nullptr;
    bool                    answer    = true;
    unsigned long           calls     = 0;
    bool                    destroyed = false;

    void                    retain([[maybe_unused]] FsNode node) {}
    void                    release([[maybe_unused]] FsNode node) {}
    [[nodiscard]] bool      readable([[maybe_unused]] FsNode node) { return true; }
    [[nodiscard]] long long ioctl([[maybe_unused]] FsNode             node,
                                  [[maybe_unused]] unsigned long long word,
                                  [[maybe_unused]] unsigned long long argument) {
        return -25;
    }
    [[nodiscard]] Result<FsNode> adopt_open(FsNode node, [[maybe_unused]] std::string_view name) {
        return node;
    }
    [[nodiscard]] Result<FsNode> lookup([[maybe_unused]] std::string_view path) const {
        return KernelError::kNotFound;
    }
    [[nodiscard]] Result<FsNode> make_file([[maybe_unused]] std::string_view path) {
        return kNotSupported;
    }
    [[nodiscard]] Result<FsNode> make_dir([[maybe_unused]] std::string_view path) {
        return kNotSupported;
    }
    [[nodiscard]] Result<void> unlink([[maybe_unused]] std::string_view path) {
        return kNotSupported;
    }
    [[nodiscard]] Result<unsigned long> read([[maybe_unused]] FsNode        node,
                                             [[maybe_unused]] unsigned long offset,
                                             [[maybe_unused]] void*         sink,
                                             [[maybe_unused]] unsigned long count) const {
        return kNotSupported;
    }
    [[nodiscard]] Result<unsigned long> write([[maybe_unused]] FsNode        node,
                                              [[maybe_unused]] unsigned long offset,
                                              [[maybe_unused]] const void*   source,
                                              [[maybe_unused]] unsigned long count) {
        return kNotSupported;
    }
    [[nodiscard]] Result<bool> read_dir([[maybe_unused]] FsNode        node,
                                        [[maybe_unused]] unsigned long index, FsDirent& entry) {
        entry = FsDirent{};
        return false;
    }
    [[nodiscard]] Result<void> stat([[maybe_unused]] FsNode node, FsStat& probed) const {
        probed = FsStat{};
        return {};
    }

    [[nodiscard]] bool sync() {
        ++calls;
        if (gate != nullptr) {
            if (entered != nullptr) {
                entered->store(true, std::memory_order_release);
            }
            gate->wait();
        }
        return answer;
    }
};

cinux::proc::Semaphore g_gate;
cinux::fs::Vfs         g_table;
FlushProbe             g_first;   ///< Mounted at "/": answers at once.
FlushProbe             g_second;  ///< Mounted at "/slow": sleeps while flushing.
std::atomic<bool>      g_flushing{false};
bool                   g_result                    = true;
bool                   g_partner_irq_on            = false;
bool                   g_table_usable_during_flush = false;
bool                   g_destroyed_when_owner_left = true;
cinux::base::Shared<cinux::fs::MountLease> g_lease;

/// Puts the interrupt flag back when the scope ends, including the early
/// return a failed ASSERT takes.
struct InterruptRestore {
    unsigned long long before;
    ~InterruptRestore() { cinux::arch::RestoreIrq(before); }
};

bool irq_enabled(unsigned long long snapshot) {
    using cinux::base::bit::BitMask;
    return BitMask<unsigned long long>{snapshot}.has(kInterruptFlag);
}

void wait_until_flushing() {
    while (!g_flushing.load(std::memory_order_acquire)) {
        cinux::proc::Scheduler::self().yield();
    }
    const unsigned long long kSnapshot = cinux::arch::SaveAndDisableIrq();
    g_partner_irq_on                   = irq_enabled(kSnapshot);
    cinux::arch::RestoreIrq(kSnapshot);
}

void flushing_task() {
    g_result = g_table.sync_all();
}

/// Another task reaches for the mount table while a backend's flush is
/// asleep inside sync_all.
void resolving_task() {
    wait_until_flushing();
    g_table_usable_during_flush = g_table.resolve("/").ok();
    g_gate.post();
}

/// Another task takes the row away and drops the owner's reference while
/// the flush is still inside the backend the row named.
void unmounting_task() {
    wait_until_flushing();
    static_cast<void>(g_table.unmount("/slow"));
    g_lease.reset();
    g_destroyed_when_owner_left = g_second.destroyed;
    g_gate.post();
}

cinux::proc::Task* build(void (*entry)(), const char* name) {
    return cinux::proc::TaskBuilder{}.set_entry(entry).set_name(name).build();
}

void run_flush(void (*partner)()) {
    auto& scheduler = cinux::proc::Scheduler::self();
    g_flushing.store(false, std::memory_order_relaxed);
    g_result                           = true;
    cinux::proc::Task* const kFlushing = build(flushing_task, "vfs-flush");
    cinux::proc::Task* const kPartner  = build(partner, "vfs-partner");
    ASSERT_TRUE(kFlushing != nullptr);
    ASSERT_TRUE(kPartner != nullptr);
    ASSERT_TRUE(scheduler.seat(*kFlushing));
    ASSERT_TRUE(scheduler.seat(*kPartner));
    scheduler.run_until_done();
    ASSERT_TRUE(scheduler.current() == nullptr);
}

void seat_probes(bool first_answers) {
    g_first          = FlushProbe{};
    g_second         = FlushProbe{};
    g_first.answer   = first_answers;
    g_second.gate    = &g_gate;
    g_second.entered = &g_flushing;
}

bool mount_sleeping_probes(cinux::fs::MountLease* lifetime = nullptr) {
    return g_table.mount("/", g_first, "probe").ok() &&
           g_table.mount("/slow", g_second, "probe", lifetime).ok();
}

/// Opens interrupts for the case and hands back the state to restore.
unsigned long long open_interrupts() {
    const unsigned long long kBefore = cinux::arch::SaveAndDisableIrq();
    cinux::arch::RestoreIrq(kBefore | kInterruptFlag.raw);
    return kBefore;
}

bool sleeping_flush_outcome() {
    return !g_result && g_first.calls == 1 && g_second.calls == 1 &&
           g_flushing.load(std::memory_order_acquire) && g_table_usable_during_flush &&
           g_partner_irq_on;
}

bool seat_leased_sleeping_probes() {
    g_lease = cinux::base::Shared<cinux::fs::MountLease>(new cinux::fs::MountLease{});
    if (!g_lease.holds()) {
        return false;
    }
    g_lease->backend = &g_second;
    g_lease->destroy = [](void* backend) { static_cast<FlushProbe*>(backend)->destroyed = true; };
    return mount_sleeping_probes(g_lease.get());
}

bool backend_outlived_the_racing_unmount() {
    return g_result && g_second.calls == 1 && g_flushing.load(std::memory_order_acquire) &&
           !g_destroyed_when_owner_left && g_second.destroyed && !g_lease.holds();
}

}  // namespace

TEST("vfs: a sleeping backend flush leaves the mount table usable") {
    seat_probes(false);
    const InterruptRestore kInterrupts{.before = open_interrupts()};
    ASSERT_TRUE(mount_sleeping_probes());

    run_flush(resolving_task);

    ASSERT_TRUE(sleeping_flush_outcome());
    ASSERT_TRUE(g_table.unmount("/slow").ok());
    ASSERT_TRUE(g_table.unmount("/").ok());
}

TEST("vfs: an unmount racing a flush cannot destroy the backend mid-flush") {
    seat_probes(true);
    ASSERT_TRUE(seat_leased_sleeping_probes());

    run_flush(unmounting_task);

    ASSERT_TRUE(backend_outlived_the_racing_unmount());
    ASSERT_TRUE(g_table.resolve("/slow/file").ok());
    ASSERT_TRUE(g_table.unmount("/").ok());
}

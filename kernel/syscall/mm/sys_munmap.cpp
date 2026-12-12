#include "kernel/syscall/mm/sys_munmap.hpp"

#include "cinux/math.hpp"
#include "cinux/result.hpp"
#include "kernel/arch/page.hpp"
#include "kernel/arch/page_entry.hpp"
#include "kernel/arch/space_control.hpp"
#include "kernel/mm/address_space.hpp"
#include "kernel/mm/cow.hpp"
#include "kernel/mm/page_walk.hpp"
#include "kernel/mm/vma.hpp"
#include "kernel/mm/vmm.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/syscall_internal.hpp"

namespace cinux::syscall {

namespace {

/// Pages one reclaim batch takes off the table before it flushes.
constexpr unsigned long kBatchPages = 256;

/**
 * @brief         Takes one batch of mappings off the table without freeing anything.
 * @return        How many frames the batch detached, recorded in frames.
 * @note          Pages another thread mapped into since the range was
 *                unregistered are left alone: they are not this call's
 *                to remove. The table gate is held across the walk so a
 *                fault filling a page in the batch cannot slip an entry
 *                in after the unmap read it.
 */
unsigned long detach_batch(const proc::Task& self, mm::KernelTables& tables, unsigned long base,
                           unsigned long pages, bool* foreign, unsigned long long* frames) {
    for (unsigned long index = 0; index < pages; ++index) {
        mm::VmaRegion region{};
        foreign[index] = self.vmas->lookup(base + index * cinux::arch::page::kSize, region);
    }
    unsigned long count        = 0;
    const auto    kTablesGuard = self.space->guard();
    for (unsigned long index = 0; index < pages; ++index) {
        const unsigned long kSpot = base + index * cinux::arch::page::kSize;
        if (foreign[index]) {
            continue;
        }
        const mm::walk::Entry kOld = mm::walk::UnmapPage(tables, self.space->root(), kSpot);
        if (mm::walk::DescriptorPresent(kOld)) {
            frames[count++] = mm::walk::EntryTarget(kOld);
            cinux::arch::space::InvalidatePage(kSpot);
        }
    }
    return count;
}

}  // namespace

base::Result<void> ReclaimUserSpan(const proc::Task& self, unsigned long start,
                                   unsigned long bytes) {
    const base::Result<void> kGone = self.vmas->unregister_range(start, start + bytes);
    if (!kGone.ok()) {
        return kGone;
    }
    if (!self.space.holds()) {
        return {};
    }
    // The stretch goes in batches so a removed frame waits for every
    // other processor to drop its translation before it returns to the
    // allocator: through a stale entry a processor would write into a
    // frame someone else already owns. The flush waits for those
    // processors with interrupts let in, so it runs with the table gate
    // released. A fault on one of them must stay able to take that gate
    // while this processor waits, or neither would ever finish.
    unsigned long long  kFrames[kBatchPages];
    bool                kForeign[kBatchPages];
    mm::KernelTables    tables;
    const unsigned long kEnd = start + bytes;
    for (unsigned long kBase = start; kBase < kEnd;
         kBase += kBatchPages * cinux::arch::page::kSize) {
        const unsigned long kLeft = kEnd - kBase < kBatchPages * cinux::arch::page::kSize
                                        ? kEnd - kBase
                                        : kBatchPages * cinux::arch::page::kSize;
        const unsigned long kCount =
            detach_batch(self, tables, kBase, kLeft / cinux::arch::page::kSize, kForeign, kFrames);
        if (kCount == 0) {
            continue;
        }
        cinux::arch::space::FlushRemote();
        for (unsigned long index = 0; index < kCount; ++index) {
            mm::cow::ReleaseFrame(kFrames[index]);
        }
    }
    return {};
}

long long HandleMunmap(const SyscallFrame& frame) {
    const proc::Task* const kSelf = CurrentTask();
    if (kSelf == nullptr || !kSelf->vmas.holds() || !kSelf->space.holds()) {
        return -kEnomem;
    }
    const unsigned long kStart = cinux::base::math::AlignDown(frame.rdi, cinux::arch::page::kSize);
    const unsigned long kEnd =
        cinux::base::math::AlignUp(frame.rdi + frame.rsi, cinux::arch::page::kSize);
    if (kStart >= kEnd) {
        return -kEinval;
    }
    const base::Result<void> kGone = ReclaimUserSpan(*kSelf, kStart, kEnd - kStart);
    if (!kGone.ok()) {
        return -ErrnoFrom(kGone.error());
    }
    return 0;
}

}  // namespace cinux::syscall

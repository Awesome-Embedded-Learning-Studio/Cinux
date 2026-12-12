/**
 * @file    cow_repair.cpp
 * @brief    The armv7 write-fault repair: private copies for shared pages.
 *
 * One seam for every armv7 world that shares frames: a write fault
 * against a present mapping either leaves a shared frame for a private
 * copy (the ledger drops one owner, the last one frees) or re-arms a
 * read-only private page. Both branches copy the frame and remap the
 * leaf writable; the only difference is whether the old frame still
 * has other owners. The legacy task world and the seated scheduler
 * world both come through here, so the copy logic exists exactly once.
 *
 * @author  Charliechen114514
 * @date    2026-11-13
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#include "kernel/arch/armv7/cow_repair.hpp"

#include "kernel/mm/address_space.hpp"
#include "kernel/mm/cow.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/arch/isr.hpp"
#include "kernel/arch/armv7/space_control.hpp"
#include "kernel/arch/page.hpp"
#include "kernel/arch/space.hpp"
#include "kernel/boot/print.hpp"
#include "kernel/arch/page_walk.hpp"
#include "kernel/mm/page_walk.hpp"
#include "kernel/mm/pmm.hpp"
#include "kernel/mm/vmm.hpp"

namespace cinux::arch::page {

bool LeafIsShareMarked(const Entry& leaf) {
    return cinux::mm::cow::FrameShares(LeafPhysical(leaf)) >= 2;
}

}  // namespace cinux::arch::page

namespace cinux::mm::cow {

/// Repair tracing is the station ladder's probe ear, open from boot
/// so its verdict words print. The init lane closes it at its door: a
/// real boot forks hundreds of repairs and would drown its console.
namespace {
bool g_trace_repairs = true;

bool user_page_is_writable(KernelTables& tables, unsigned long address) {
    const auto kSlot = walk::FindSlot(tables, arch::space::ActiveRoot(), address);
    if (kSlot.entry == nullptr || !arch::page::DescriptorPresent(*kSlot.entry)) {
        return false;
    }
    return arch::page::AccessBits(*kSlot.entry, kSlot.level) == 3U;
}

/**
 * @brief         Repair a write fault against a present mapping.
 *
 * @param[in]     root     Page-table root the fault happened under.
 * @param[in]     address  The byte the write touched; low bits ignored.
 * @return        true when a private writable copy now backs the page
 *                and the instruction may re-run; false when the fault
 *                is nobody's to fix here (absent leaf, or a writable
 *                leaf that still faulted).
 * @note          A shared frame (ledger says two or more owners) leaves
 *                the ledger with one fewer owner; an exclusive
 *                read-only frame is replaced outright. Runs at fault
 *                depth: no sleeping, one frame of allocation.
 * @warning       None
 * @throws        None
 * @since         0.1.0
 * @ingroup       kernel_arch
 */
bool RepairWriteFault(unsigned long root, unsigned long address) {
    const unsigned long  kPage = address & ~(cinux::arch::page::kSize - 1UL);
    if (!cinux::arch::space::IsUserSlot(kPage >> 20U)) {
        return false;  // outside the user window: a protection violation, not a repair
    }
    KernelTables kTables;
    const unsigned long kFrame = walk::TranslatePage(kTables, root, kPage);
    if (kFrame == 0) {
        return false;  // nothing present: the demand pager's business
    }
    const bool kShared = FrameShares(kFrame) >= 2;
    if (!kShared && user_page_is_writable(kTables, kPage)) {
        return false;  // a writable leaf that still write-faults is not ours
    }

    const auto kCopy = Pmm::self().allocate_page();
    if (kCopy.raw == 0) {
        return false;
    }
    const auto* const kSource = reinterpret_cast<const unsigned char*>(kFrame);
    auto* const       kTarget = reinterpret_cast<unsigned char*>(kCopy.raw);
    for (unsigned long index = 0; index < cinux::arch::page::kSize; ++index) {
        kTarget[index] = kSource[index];
    }
    auto* const kTable = walk::EnsureLeafTable(kTables, root, kPage, cinux::arch::page::kUser);
    if (kTable == nullptr) {
        Pmm::self().free_page(kCopy);
        return false;
    }
    kTable[cinux::arch::page::SlotIndex(kPage, cinux::arch::page::kLeafLevel)] =
        cinux::arch::page::MakePageEntry(kCopy.raw,
                                         cinux::arch::page::kUser | cinux::arch::page::kWritable);
    cinux::arch::space::InvalidatePage(kPage);
    ReleaseFrame(kFrame);
    if (g_trace_repairs) {
        if (kShared) {
            cinux::print::Println("[armv7] cow copy at %X", kPage);
        } else {
            cinux::print::Println("[armv7] ro copy at %X", kPage);
        }
    }
    return true;
}

}  // namespace

void SetTraceRepairs(bool on) {
    g_trace_repairs = on;
}

/// The neutral entry, in this port's terms: the write bit is the gate,
/// and the frame's own share count is what tells a shared page from a
/// private one. The leaf never carries an owner bit here, so the walk
/// below asks the allocator instead of reading a marker.
bool TryResolvePageFault(unsigned long long address, unsigned long long error_code) {
    if ((error_code & cinux::arch::isr::kFaultWasWrite) == 0) {
        return false;
    }
    proc::Task* const kTask = proc::Scheduler::self().current();
    if (kTask == nullptr || !kTask->space.holds()) {
        return false;
    }
    return RepairWriteFault(kTask->space->root(), static_cast<unsigned long>(address));
}

}  // namespace cinux::mm::cow

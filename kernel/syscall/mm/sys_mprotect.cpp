#include "kernel/syscall/mm/sys_mprotect.hpp"

#include "cinux/math.hpp"
#include "cinux/result.hpp"
#include "kernel/arch/page.hpp"
#include "kernel/arch/page_entry.hpp"
#include "kernel/arch/space_control.hpp"
#include "kernel/mm/address_space.hpp"
#include "kernel/mm/page_walk.hpp"
#include "kernel/mm/vma.hpp"
#include "kernel/mm/vmm.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/syscall_internal.hpp"

namespace cinux::syscall {

long long HandleMprotect(const SyscallFrame& frame) {
    const proc::Task* const kSelf = CurrentTask();
    if (kSelf == nullptr || !kSelf->vmas.holds() || !kSelf->space.holds()) {
        return -kEnomem;
    }
    if (frame.rdi % cinux::arch::page::kSize != 0 || frame.rdi >= kUserAddressLimit ||
        frame.rsi > kUserAddressLimit - frame.rdi ||
        (frame.rdx & ~(kProtRead | kProtWrite | kProtExec)) != 0) {
        return -kEinval;
    }
    if (frame.rsi == 0) {
        return 0;
    }
    const unsigned long kStart = frame.rdi;
    const unsigned long kEnd =
        cinux::base::math::AlignUp(frame.rdi + frame.rsi, cinux::arch::page::kSize);
    if (kStart >= kEnd) {
        return -kEinval;
    }
    const mm::VmaProtection kTerms{
        .readable   = (frame.rdx & kProtRead) != 0,
        .writable   = (frame.rdx & kProtWrite) != 0,
        .executable = (frame.rdx & kProtExec) != 0,
    };
    unsigned long            protected_end = kStart;
    const base::Result<void> kRewritten =
        kSelf->vmas->protect(kStart, kEnd, kTerms, &protected_end);
    if (!kRewritten.ok() && protected_end == kStart) {
        return -ErrnoFrom(kRewritten.error());
    }
    mm::KernelTables tables;
    bool             kRewrote = false;
    {
        // Same gate the fault path's map_user takes: leaf rewrites here
        // and a concurrent fill must not interleave on one page table.
        // The gate ends before the flush below: that flush waits for the
        // other processors, and a fault on one of them must be able to
        // take this gate while it waits.
        const auto kTablesGuard = kSelf->space->guard();
        for (unsigned long spot = kStart; spot < protected_end; spot += cinux::arch::page::kSize) {
            const mm::walk::SlotAt kSlot = mm::walk::FindSlot(tables, kSelf->space->root(), spot);
            if (kSlot.entry == nullptr || kSlot.level != mm::walk::kLeafLevel) {
                continue;
            }
            const cinux::arch::page::Entry kLeaf = *kSlot.entry;
            if (!cinux::arch::page::IsPresent(kLeaf) || cinux::arch::page::IsLargeLeaf(kLeaf)) {
                continue;
            }
            const bool               kShared = cinux::arch::page::LeafIsShareMarked(kLeaf);
            cinux::arch::page::Entry bits =
                cinux::arch::page::UserLeafTerms(kTerms.writable && !kShared, kTerms.executable);
            if (!kTerms.readable && !kTerms.writable && !kTerms.executable) {
                bits = bits & ~cinux::arch::page::kUser;
            }
            if (kShared) {
                bits = cinux::arch::page::ShareMarked(bits);
            }
            *kSlot.entry =
                cinux::arch::page::MakePageEntry(cinux::arch::page::LeafPhysical(kLeaf), bits);
            cinux::arch::space::InvalidatePage(spot);
            kRewrote = true;
        }
    }
    if (kRewrote) {
        // A thread of this address space on another processor may still
        // hold the old permission; the new one is not in force anywhere
        // until every processor has dropped its stale translations.
        cinux::arch::space::FlushRemote();
    }
    return kRewritten.ok() ? 0 : -ErrnoFrom(kRewritten.error());
}

}  // namespace cinux::syscall

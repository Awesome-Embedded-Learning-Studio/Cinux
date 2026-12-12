/**
 * @file    user_access.cpp
 * @brief   The user copy door, with the demand pager behind it.
 *
 * The page-table walk and address-space switch are private to this port.
 * The copy can fault in a lazy page while the task's own root is active.
 *
 * @author  Charliechen114514
 * @date    2026-11-13
 * @version 0.2
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#include "kernel/arch/user_access.hpp"

#include "kernel/arch/armv7/space_control.hpp"
#include "kernel/arch/isr.hpp"
#include "kernel/arch/page.hpp"
#include "kernel/arch/space.hpp"
#include "kernel/mm/address_space.hpp"
#include "kernel/mm/demand.hpp"
#include "kernel/mm/page_walk.hpp"
#include "kernel/mm/vma.hpp"
#include "kernel/mm/vmm.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/task.hpp"

namespace cinux::arch {

namespace {

bool user_page_is_mapped(unsigned long address) {
    mm::KernelTables tables;
    const auto kSlot = mm::walk::FindSlot(tables, space::ActiveRoot(), address);
    if (kSlot.entry == nullptr || !page::DescriptorPresent(*kSlot.entry)) {
        return false;
    }
    return page::AccessBits(*kSlot.entry, kSlot.level) >= 2U;
}

// Lazy pages may be absent until the copy faults them in.
bool within_user_range(unsigned long address, unsigned long length) {
    const unsigned long kEnd = address + length;
    return length == 0 || (kEnd >= address && kEnd <= space::kUserTop);
}

/// Asks the neutral pager for every page the walk found missing. A
/// task without a register of promises keeps the old refusal: the
/// legacy lane maps everything it hands out up front.
bool ensure_paged(unsigned long address, unsigned long bytes, bool write) {
    proc::Task* const kSelf = proc::Scheduler::self().current();
    if (kSelf == nullptr || !kSelf->vmas.holds() || !kSelf->space.holds()) {
        return false;
    }
    const unsigned long long kCode = write ? isr::kFaultWasWrite : 0ULL;
    const unsigned long     kFirst = address & ~(page::kSize - 1UL);
    const unsigned long     kLast  = (address + bytes - 1UL) & ~(page::kSize - 1UL);
    for (unsigned long spot = kFirst; spot <= kLast; spot += page::kSize) {
        if (user_page_is_mapped(spot)) {
            continue;
        }
        if (mm::demand::FillPage(*kSelf->space, *kSelf->vmas, spot, kCode) ==
            mm::demand::FillOutcome::kUnhandled) {
            return false;
        }
    }
    return true;
}

/// Runs the copy with the task's own tables live. The exit paths park
/// on the kernel root before a task's last word is written back, and a
/// user address has no meaning under those tables; the door therefore
/// lends the CPU the world the address belongs to and hands it back.
class SpaceLender {
public:
    explicit SpaceLender(proc::Task* task) : previous_(space::ActiveRoot()) {
        if (task != nullptr && task->space.holds() &&
            task->space->root() != previous_) {
            space::SwitchRoot(task->space->root());
            lent_ = true;
        }
    }
    ~SpaceLender() {
        if (lent_) {
            space::SwitchRoot(previous_);
        }
    }
    SpaceLender(const SpaceLender&)            = delete;
    SpaceLender& operator=(const SpaceLender&) = delete;

private:
    unsigned long previous_ = 0;
    bool          lent_     = false;
};

}  // namespace

void ArmUserWindows(bool /*supported*/) {}

bool MoveUserBytes(unsigned long long destination, unsigned long long source,
                   unsigned long long bytes) {
    if (bytes == 0) {
        return true;
    }
    const SpaceLender kLender(proc::Scheduler::self().current());
    const unsigned long long kUserTop = space::kUserTop;
    const bool kDestUser   = destination <= kUserTop;
    const bool kSourceUser = source <= kUserTop;
    if (kDestUser == kSourceUser) {
        return false;  // kernel-to-kernel or user-to-user is not this door
    }
    const unsigned long user_address = static_cast<unsigned long>(kDestUser ? destination : source);
    if (!within_user_range(user_address, static_cast<unsigned long>(bytes))) {
        // The pager may still hold a promise for the missing pages.
        if (!ensure_paged(user_address, static_cast<unsigned long>(bytes), kDestUser)) {
            return false;
        }
    }
    auto*       out = reinterpret_cast<unsigned char*>(destination);
    const auto* in  = reinterpret_cast<const unsigned char*>(source);
    for (unsigned long long index = 0; index < bytes; ++index) {
        out[index] = in[index];
    }
    return true;
}

bool CompareExchangeUserWord(unsigned long long address, unsigned& expected, unsigned desired) {
    const SpaceLender lender(proc::Scheduler::self().current());
    if (!ensure_paged(static_cast<unsigned long>(address), sizeof(unsigned), true)) {
        return false;
    }
    auto* word = reinterpret_cast<unsigned*>(static_cast<unsigned long>(address));
    static_cast<void>(__atomic_compare_exchange_n(word, &expected, desired, false, __ATOMIC_SEQ_CST,
                                                  __ATOMIC_SEQ_CST));
    return true;
}

}  // namespace cinux::arch

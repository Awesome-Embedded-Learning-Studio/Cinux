#include "kernel/mm/cow.hpp"

#include "cinux/addr.hpp"
#include "cinux/assert.hpp"
#include "cinux/ptr.hpp"
#include "kernel/arch/page.hpp"
#include "kernel/arch/page_entry.hpp"
#include "kernel/arch/space_control.hpp"
#include "kernel/mm/address_space.hpp"
#include "kernel/mm/layout.hpp"
#include "kernel/mm/page_walk.hpp"
#include "kernel/mm/pmm.hpp"
#include "kernel/mm/vma.hpp"
#include "kernel/mm/vmm.hpp"

namespace cinux::mm::cow {

namespace {

using cinux::arch::page::Entry;
using walk::EntriesAt;

struct CloneWalk {
    AddressSpace*   child;
    unsigned long   parent_root;
    const VmaStore* ranges;
};

[[nodiscard]] bool share_leaf(Entry& slot, unsigned long spot, const CloneWalk& context) {
    const auto kTarget = walk::EntryTarget(slot);
    VmaRegion  region{};
    if (context.ranges != nullptr && context.ranges->lookup(spot, region) &&
        (region.kind == VmaKind::kDevice || region.shared.holds())) {
        // The copied VMA owns the backing. The child acquires a mapping
        // reference only when its first access actually maps the frame.
        return true;
    }
    if (!MarkPageShared(context.parent_root, spot) ||
        !context.child->map_user(spot, kTarget, cinux::arch::page::LeafTermsOf(slot))) {
        return false;
    }
    if (!MarkChildShared(context.child->root(), spot)) {
        // No reference was acquired. Remove the unpublished PTE before
        // teardown can mistake it for a mapping that owns the frame.
        KernelTables tables;
        static_cast<void>(walk::UnmapPage(tables, context.child->root(), spot));
        return false;
    }
    return true;
}

[[nodiscard]] walk::WalkLevel level_below(walk::WalkLevel level) {
    return static_cast<walk::WalkLevel>(static_cast<unsigned char>(level) + 1);
}

[[nodiscard]] bool descend(Entry* table, walk::WalkLevel level, unsigned long base,
                           const CloneWalk& context);

[[nodiscard]] bool share_entry(Entry& slot, walk::WalkLevel level, unsigned long spot,
                               const CloneWalk& context) {
    if (walk::IsLeafLevel(level)) {
        return share_leaf(slot, spot, context);
    }
    cinux::base::safety::Check(cinux::arch::page::IsTableEntry(slot, level),
                               "user half holds a large page");
    return descend(cinux::base::PtrAt<Entry>(cinux::mm::DirectMapVirt(walk::TableTarget(slot))),
                   level_below(level), spot, context);
}

[[nodiscard]] bool descend(Entry* table, walk::WalkLevel level, unsigned long base,
                           const CloneWalk& context) {
    const unsigned char kShift = walk::IndexRange(level).low;
    for (unsigned long index = 0; index < EntriesAt(level); ++index) {
        Entry& slot = table[index];
        if (cinux::arch::page::IsPresent(slot) &&
            !share_entry(slot, level, base | (index << kShift), context)) {
            return false;
        }
    }
    return true;
}

}  // namespace

bool CloneInto(const AddressSpace& parent, AddressSpace& child, const VmaStore* ranges) {
    const unsigned long kParentRoot = parent.root();
    if (kParentRoot == 0) {
        return false;
    }
    // NOLINTNEXTLINE(misc-const-correctness) the walk rewrites leaf entries
    auto* const     kRoot = cinux::base::PtrAt<Entry>(cinux::mm::DirectMapVirt(kParentRoot));
    const CloneWalk kContext{.child = &child, .parent_root = kParentRoot, .ranges = ranges};
    const walk::WalkLevel kRootLevel = walk::kUpperLevels[0];
    for (unsigned long slot = 0; slot < EntriesAt(kRootLevel); ++slot) {
        if (!cinux::arch::space::IsUserSlot(slot)) {
            continue;
        }
        Entry& leaf = kRoot[slot];
        if (!cinux::arch::page::IsPresent(leaf)) {
            continue;
        }
        if (!descend(cinux::base::PtrAt<Entry>(cinux::mm::DirectMapVirt(walk::TableTarget(leaf))),
                     level_below(kRootLevel), slot << walk::IndexRange(kRootLevel).low, kContext)) {
            return false;
        }
    }
    return true;
}

AddressSpace* CloneSharedSpace(const AddressSpace& parent, const VmaStore* ranges) {
    auto* const kChild = new AddressSpace{};
    if (kChild == nullptr || !kChild->init()) {
        delete kChild;
        return nullptr;
    }
    const bool kCloned = CloneInto(parent, *kChild, ranges);
    // Every leaf the walk marked lost its write permission on the calling
    // processor only. The parent's other threads may hold the writable
    // translation elsewhere, and through it they would write straight
    // into the frame the child now shares. A partial walk is flushed too:
    // the leaves it did mark are already read-only in the table.
    arch::space::FlushRemote();
    if (!kCloned) {
        kChild->teardown();
        delete kChild;
        return nullptr;
    }
    if (arch::space::ActiveRoot() == parent.root()) {
        arch::space::SwitchRoot(parent.root());
    }
    return kChild;
}


/// One frame, one more walker.
///
/// The count lives in the allocator beside the frame's own bitmap bit,
/// so a process with a thousand shared pages is no different from one
/// with two; an arch-local table would only be a second place to forget
/// a share. A frame that was private until now enters the count as the
/// owner it already had, then the new mapping joins it: two walkers,
/// not one. Without the owner's own share the first teardown would free
/// a frame the other world still walks.
bool RetainFrame(unsigned long long frame) {
    auto& allocator = Pmm::self();
    const base::PhysAddr kPhysical{static_cast<unsigned long>(frame)};
    if (allocator.frame_shares(kPhysical) == 0 && !allocator.retain_frame(kPhysical)) {
        return false;
    }
    return allocator.retain_frame(kPhysical);
}

/// How many spaces still translate this frame.
unsigned long FrameShares(unsigned long long frame) {
    return Pmm::self().frame_shares(base::PhysAddr{static_cast<unsigned long>(frame)});
}

}  // namespace cinux::mm::cow

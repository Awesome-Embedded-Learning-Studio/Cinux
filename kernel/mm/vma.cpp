#include "kernel/mm/vma.hpp"

#include <algorithm>
#include <memory>
#include <new>
#include <utility>

#include "cinux/container/self_list.hpp"
#include "cinux/math.hpp"
#include "cinux/result.hpp"
#include "cinux/shared.hpp"
#include "kernel/arch/page.hpp"
#include "kernel/mm/shared_pages.hpp"

namespace cinux::mm {

namespace {

using arch::page::kSize;

bool overlaps(const VmaRegion& existing, const VmaRegion& spec) {
    return existing.start < spec.end && spec.start < existing.end;
}

bool overlaps_span(const VmaRegion& existing, unsigned long start, unsigned long end) {
    return existing.start < end && start < existing.end;
}

bool covers(const VmaRegion& region, unsigned long address) {
    return region.start <= address && address < region.end;
}

class RegionBatch {
public:
    ~RegionBatch() {
        while (const VmaRegion* region = regions.pop_head()) {
            delete region;
        }
    }

    base::container::SelfList<VmaRegion> regions;
};

bool stage_protection(RegionBatch& batch, const VmaRegion& source, const VmaRegion& cut,
                      VmaProtection terms) {
    const unsigned long kCutStart = std::max(cut.start, source.start);
    const unsigned long kCutEnd   = std::min(cut.end, source.end);
    const unsigned long kCuts[]   = {source.start, kCutStart, kCutEnd, source.end};
    for (unsigned long index = 0; index < 3; ++index) {
        if (kCuts[index] == kCuts[index + 1]) {
            continue;
        }
        auto* const kPart = new (std::nothrow) VmaRegion(source);
        if (kPart == nullptr) {
            return false;
        }
        kPart->start = kCuts[index];
        kPart->end   = kCuts[index + 1];
        kPart->file_offset += kPart->start - source.start;
        if (index == 1) {
            kPart->readable   = terms.readable;
            kPart->writable   = terms.writable;
            kPart->executable = terms.executable;
        }
        batch.regions.push_back(*kPart);
    }
    return true;
}

}  // namespace

VmaStore::Hold::Hold(const VmaStore& store) : store_(store) {
    irq_ = arch::SaveAndDisableIrq();
    store_.gate_.lock();
}

VmaStore::Hold::~Hold() {
    store_.gate_.unlock();
    arch::RestoreIrq(irq_);
}

base::Result<void> VmaStore::register_range(const VmaRegion& spec) {
    const arch::IrqGuard kIrq;
    const auto           kGate = gate_.guard();
    return register_range_locked(spec);
}

base::Result<void> VmaStore::register_range_locked(const VmaRegion& spec) {
    if (spec.start >= spec.end) {
        return base::KernelError::kInvalidArgument;
    }
    if (!heap_recorded_ && heap_.start < heap_.end && overlaps(heap_, spec)) {
        return base::KernelError::kAlreadyExists;
    }
    for (const VmaRegion* scan = regions_.head(); scan != nullptr; scan = regions_.after(*scan)) {
        if (overlaps(*scan, spec)) {
            return base::KernelError::kAlreadyExists;
        }
    }
    auto* const kBorn = new (std::nothrow) VmaRegion{spec};
    if (kBorn == nullptr) {
        return base::KernelError::kOutOfMemory;
    }
    if (kBorn->kind == VmaKind::kStack && kBorn->stack_floor == 0) {
        kBorn->stack_floor = kBorn->start + kSize;
    }
    regions_.push_back(*kBorn);
    return base::Result<void>{};
}

const VmaRegion* VmaStore::find(unsigned long address) const {
    const arch::IrqGuard kIrq;
    const auto           kGate = gate_.guard();
    return find_locked(address);
}

const VmaRegion* VmaStore::find_locked(unsigned long address) const {
    if (!heap_recorded_ && covers(heap_, address)) {
        return &heap_;
    }
    for (const VmaRegion* scan = regions_.head(); scan != nullptr; scan = regions_.after(*scan)) {
        if (covers(*scan, address)) {
            return scan;
        }
    }
    return nullptr;
}

bool VmaStore::lookup(unsigned long address, VmaRegion& out) const {
    const arch::IrqGuard   kIrq;
    const auto             kGate = gate_.guard();
    const VmaRegion* const kHit  = find_locked(address);
    if (kHit == nullptr) {
        return false;
    }
    out = *kHit;
    return true;
}

bool VmaStore::stack_contains(unsigned long start, unsigned long bytes) const {
    const arch::IrqGuard kIrq;
    const auto           kGate = gate_.guard();
    return stack_contains_locked(start, bytes);
}

bool VmaStore::stack_contains_locked(unsigned long start, unsigned long bytes) const {
    if (bytes == 0 || bytes > ~0UL - start) {
        return false;
    }
    const auto kEnd = start + bytes;
    for (unsigned long cursor = start; cursor < kEnd;) {
        const VmaRegion* const kRegion = find_locked(cursor);
        if (kRegion == nullptr || kRegion->kind != VmaKind::kStack || !kRegion->readable ||
            !kRegion->writable || cursor < kRegion->stack_floor) {
            return false;
        }
        cursor = std::min(kRegion->end, kEnd);
    }
    return true;
}

VmaStore* VmaStore::clone() const {
    const Hold          kHold(*this);
    std::unique_ptr<VmaStore> copy(new (std::nothrow) VmaStore{});
    if (!copy) {
        return nullptr;
    }
    copy->heap_          = heap_;
    copy->heap_max_      = heap_max_;
    copy->heap_break_    = heap_break_;
    copy->heap_recorded_ = heap_recorded_;
    copy->mmap_ceiling_  = mmap_ceiling_;
    for (const VmaRegion* scan = regions_.head(); scan != nullptr; scan = regions_.after(*scan)) {
        VmaRegion region = *scan;
        if (scan->shared.holds()) {
            base::Shared<SharedAttachment> attachment;
            for (const VmaRegion* born = copy->regions_.head(); born != nullptr;
                 born                  = copy->regions_.after(*born)) {
                if (born->shared.holds() && born->shared->start == scan->shared->start) {
                    attachment = born->shared;
                    break;
                }
            }
            if (!attachment.holds()) {
                attachment = base::Shared<SharedAttachment>(new (std::nothrow) SharedAttachment(
                    scan->shared->pages, scan->shared->start, scan->shared->end));
                if (!attachment.holds()) {
                    return nullptr;
                }
            }
            region.shared = std::move(attachment);
        }
        const base::Result<void> kFiled = copy->register_range(region);
        if (!kFiled.ok()) {
            return nullptr;
        }
    }
    return copy.release();
}

void VmaStore::teardown() {
    const arch::IrqGuard kIrq;
    const auto           kGate = gate_.guard();
    while (const VmaRegion* const kRegion = regions_.pop_head()) {
        delete kRegion;
    }
}

void VmaStore::seed_heap(unsigned long base, unsigned long max) {
    const arch::IrqGuard kIrq;
    const auto           kGate = gate_.guard();
    heap_.start                = base;
    heap_.end                  = base;
    heap_.kind                 = VmaKind::kAnonymous;
    heap_.readable             = true;
    heap_.writable             = true;
    heap_.executable           = false;
    heap_.backing              = {};
    heap_.file_offset          = 0;
    heap_break_                = base;
    heap_max_                  = max;
    heap_recorded_             = false;
}

base::Result<unsigned long> VmaStore::move_heap_end(unsigned long target) {
    const arch::IrqGuard kIrq;
    const auto           kGate = gate_.guard();
    if (heap_.start == 0 && heap_.end == 0) {
        return base::KernelError::kNotFound;
    }
    if (target == 0) {
        return heap_break_;
    }
    if (target < heap_.start || target > heap_max_) {
        return base::KernelError::kInvalidArgument;
    }
    const unsigned long kWanted = cinux::base::math::AlignUp(target, kSize);
    if (kWanted > heap_.end) {
        for (const VmaRegion* scan = regions_.head(); scan != nullptr;
             scan                  = regions_.after(*scan)) {
            if (overlaps_span(*scan, heap_.end, kWanted)) {
                return base::KernelError::kAlreadyExists;
            }
        }
    }
    if (heap_recorded_ && kWanted > heap_.end) {
        VmaRegion extension{};
        extension.start    = heap_.end;
        extension.end      = kWanted;
        extension.kind     = VmaKind::kAnonymous;
        extension.readable = true;
        extension.writable = true;
        const auto kAdded  = register_range_locked(extension);
        if (!kAdded.ok()) {
            return kAdded.error();
        }
    } else if (heap_recorded_ && kWanted < heap_.end) {
        const auto kRemoved = unregister_range_locked(kWanted, heap_.end);
        if (!kRemoved.ok()) {
            return kRemoved.error();
        }
    }
    heap_.end   = kWanted;
    heap_break_ = target;
    return target;
}

base::Result<unsigned long> VmaStore::find_free_spot(unsigned long ceiling,
                                                     unsigned long bytes) const {
    const arch::IrqGuard kIrq;
    const auto           kGate = gate_.guard();
    return find_free_spot_locked(ceiling, bytes);
}

base::Result<unsigned long> VmaStore::find_free_spot_locked(unsigned long ceiling,
                                                            unsigned long bytes) const {
    if (bytes == 0 || ceiling < bytes) {
        return base::KernelError::kOutOfMemory;
    }
    unsigned long spot_end = ceiling;
    for (bool moved = true; moved;) {
        moved = false;
        if (!heap_recorded_ && heap_.start < spot_end && heap_.end > spot_end - bytes) {
            spot_end = heap_.start;
            moved    = true;
        }
        for (const VmaRegion* scan = regions_.head(); scan != nullptr;
             scan                  = regions_.after(*scan)) {
            if (scan->start < spot_end && scan->end > spot_end - bytes) {
                spot_end = scan->start;
                moved    = true;
            }
        }
    }
    if (spot_end < bytes) {
        return base::KernelError::kOutOfMemory;
    }
    return spot_end - bytes;
}

base::Result<unsigned long> VmaStore::reserve(unsigned long ceiling, unsigned long bytes,
                                              VmaRegion spec) {
    const arch::IrqGuard kIrq;
    const auto           kGate = gate_.guard();
    const auto           kSpot = find_free_spot_locked(ceiling, bytes);
    if (!kSpot.ok()) {
        return kSpot.error();
    }
    spec.start        = kSpot.value();
    spec.end          = spec.start + bytes;
    const auto kFiled = register_range_locked(spec);
    if (!kFiled.ok()) {
        return kFiled.error();
    }
    return kSpot.value();
}

base::Result<void> VmaStore::unregister_range(unsigned long start, unsigned long end) {
    const arch::IrqGuard kIrq;
    const auto           kGate = gate_.guard();
    return unregister_range_locked(start, end);
}

base::Result<void> VmaStore::unregister_range_locked(unsigned long start, unsigned long end) {
    if (start >= end) {
        return base::KernelError::kInvalidArgument;
    }
    if (!heap_recorded_ && heap_.start < heap_.end && overlaps_span(heap_, start, end)) {
        auto* const kExisting = new (std::nothrow) VmaRegion(heap_);
        if (kExisting == nullptr) {
            return base::KernelError::kOutOfMemory;
        }
        regions_.push_back(*kExisting);
        heap_recorded_ = true;
    }
    for (VmaRegion* scan = regions_.head(); scan != nullptr;) {
        VmaRegion* const kNext = regions_.after(*scan);
        if (overlaps_span(*scan, start, end)) {
            const bool kKeepsHead = scan->start < start;
            const bool kKeepsTail = scan->end > end;
            if (kKeepsHead && kKeepsTail) {
                auto* const kTail = new (std::nothrow) VmaRegion(*scan);
                if (kTail == nullptr) {
                    return base::KernelError::kOutOfMemory;
                }
                kTail->start       = end;
                kTail->file_offset = scan->file_offset + (end - scan->start);
                scan->end          = start;
                regions_.push_back(*kTail);
            } else if (kKeepsHead) {
                scan->end = start;
            } else if (kKeepsTail) {
                const unsigned long kOldStart = scan->start;
                scan->start                   = end;
                scan->file_offset += end - kOldStart;
            } else {
                regions_.remove(*scan);
                delete scan;
            }
        }
        scan = kNext;
    }
    return base::Result<void>{};
}

base::Result<void> VmaStore::protect(unsigned long start, unsigned long end, VmaProtection terms,
                                     unsigned long* protected_end) {
    const arch::IrqGuard kIrq;
    const auto           kGate = gate_.guard();
    return protect_locked(start, end, terms, protected_end);
}

base::Result<void> VmaStore::protect_locked(unsigned long start, unsigned long end,
                                            VmaProtection terms, unsigned long* protected_end) {
    if (protected_end != nullptr) {
        *protected_end = start;
    }
    if (start >= end) {
        return base::KernelError::kInvalidArgument;
    }
    const unsigned long kRequestedEnd = end;
    end                               = covered_end_locked(start, end);
    if (end == start) {
        return base::KernelError::kOutOfMemory;
    }
    RegionBatch batch;
    VmaRegion   cut{};
    cut.start = start;
    cut.end   = end;
    for (const VmaRegion* scan = regions_.head(); scan != nullptr; scan = regions_.after(*scan)) {
        if (overlaps_span(*scan, start, end) && !stage_protection(batch, *scan, cut, terms)) {
            return base::KernelError::kOutOfMemory;
        }
    }
    const bool kHeapCovered =
        !heap_recorded_ && heap_.start < heap_.end && overlaps_span(heap_, start, end);
    const bool kWholeHeap = kHeapCovered && start <= heap_.start && heap_.end <= end;
    if (kHeapCovered && !kWholeHeap && !stage_protection(batch, heap_, cut, terms)) {
        return base::KernelError::kOutOfMemory;
    }
    for (VmaRegion* scan = regions_.head(); scan != nullptr;) {
        VmaRegion* const kNext = regions_.after(*scan);
        if (overlaps_span(*scan, start, end)) {
            regions_.remove(*scan);
            delete scan;
        }
        scan = kNext;
    }
    if (kWholeHeap) {
        heap_.readable   = terms.readable;
        heap_.writable   = terms.writable;
        heap_.executable = terms.executable;
    } else if (kHeapCovered) {
        heap_recorded_ = true;
    }
    while (VmaRegion* region = batch.regions.pop_head()) {
        regions_.push_back(*region);
    }
    if (protected_end != nullptr) {
        *protected_end = end;
    }
    return end == kRequestedEnd ? base::Result<void>{} : base::KernelError::kOutOfMemory;
}

unsigned long VmaStore::covered_end_locked(unsigned long start, unsigned long end) const {
    unsigned long spot = start;
    while (spot < end) {
        unsigned long reach = spot;
        if (!heap_recorded_ && heap_.start <= spot && spot < heap_.end) {
            reach = heap_.end;
        }
        for (const VmaRegion* scan = regions_.head(); scan != nullptr;
             scan                  = regions_.after(*scan)) {
            if (scan->start <= spot && spot < scan->end) {
                reach = std::max(reach, scan->end);
            }
        }
        if (reach <= spot) {
            return spot;
        }
        spot = reach;
    }
    return end;
}

unsigned long VmaStore::max_end() const {
    const arch::IrqGuard kIrq;
    const auto           kGate   = gate_.guard();
    unsigned long        highest = heap_.end;
    for (const VmaRegion* scan = regions_.head(); scan != nullptr; scan = regions_.after(*scan)) {
        highest = std::max(highest, scan->end);
    }
    return highest;
}

bool VmaStore::empty() const {
    const arch::IrqGuard kIrq;
    const auto           kGate = gate_.guard();
    return regions_.empty();
}

unsigned long long VmaStore::region_count() const {
    const arch::IrqGuard kIrq;
    const auto           kGate = gate_.guard();
    return regions_.size();
}

unsigned long VmaStore::heap_end() const {
    const arch::IrqGuard kIrq;
    const auto           kGate = gate_.guard();
    return heap_break_;
}

unsigned long VmaStore::mmap_ceiling() const {
    const arch::IrqGuard kIrq;
    const auto           kGate = gate_.guard();
    return mmap_ceiling_;
}

}  // namespace cinux::mm

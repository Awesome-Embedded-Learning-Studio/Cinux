/**
 * @file    block_cache.cpp
 * @brief   Roster, fill, and patch: the cache's moving parts.
 *
 * @author  Charliechen114514
 * @date    2026-10-10
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_driver
 * @copyright Copyright (c) 2026
 */

#include "kernel/drivers/block/block_cache.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <utility>

#include "cinux/memory.hpp"
#include "kernel/drivers/block/block_config.hpp"
#include "kernel/drivers/block/block_device_concept.hpp"
#include "kernel/drivers/block/block_queue.hpp"
#include "kernel/proc/sync.hpp"

namespace cinux::driver {

namespace {

/// The page a sector ask lands in, and where inside that page it sits.
unsigned long page_of(Lba sector) {
    return sector.value / kCachePageSectors;
}

unsigned long offset_of(Lba sector) {
    return (sector.value % kCachePageSectors) * kSectorBytes;
}

}  // namespace

BlockCache::BlockCache(BlockQueue& queue, unsigned long slot_count)
    : queue_(queue),
      slots_(std::min(slot_count, kBlockCacheMaxBytes / kSlotBytes)),
      buckets_(slots_.empty() ? 0 : (slots_.size() * 2) + 1, ~0UL) {}

BlockCache::~BlockCache() {
    gate_.retire();
}

bool BlockCache::view(Lba first, const uint8_t** view_out) {
    const proc::MutexGuard kGate(gate_);
    const Slot* const      kSlot = claim_slot(page_of(first));
    if (kSlot == nullptr) {
        return false;
    }
    *view_out = kSlot->bytes.get() + offset_of(first);
    return true;
}

bool BlockCache::read(Lba first, void* sink, unsigned long bytes) {
    const unsigned long kOffset = offset_of(first);
    if (bytes > kSlotBytes - kOffset) {
        return false;
    }
    const proc::MutexGuard kGate(gate_);
    const Slot* const      kSlot = claim_slot(page_of(first));
    if (kSlot == nullptr) {
        return false;
    }
    base::CopyBytes(sink, kSlot->bytes.get() + kOffset, bytes);
    return true;
}

bool BlockCache::patch(Lba first, unsigned long offset, unsigned long bytes, const void* source) {
    const unsigned long kInPage = offset_of(first);
    if (offset > kSlotBytes - kInPage || bytes > kSlotBytes - kInPage - offset) {
        return false;
    }
    const proc::MutexGuard kGate(gate_);
    Slot* const            kSlot = claim_slot(page_of(first));
    if (kSlot == nullptr) {
        return false;
    }
    base::CopyBytes(kSlot->bytes.get() + kInPage + offset, source, bytes);
    kSlot->dirty = true;
    return true;
}

bool BlockCache::flush() {
    const proc::MutexGuard kGate(gate_);
    bool                   all = true;
    for (auto& slot : slots_) {
        if (slot.live && slot.dirty && !spill(slot)) {
            all = false;
        }
    }
    return all && queue_.flush();
}

unsigned long BlockCache::slot_count() const {
    return slots_.size();
}

unsigned long BlockCache::slot_sectors() const {
    return kCachePageSectors;
}

unsigned long BlockCache::find_slot(unsigned long page) const {
    for (unsigned long index = buckets_[page % buckets_.size()]; index != ~0UL;
         index               = slots_[index].next_hash) {
        if (slots_[index].page == page) {
            return index;
        }
    }
    return ~0UL;
}

unsigned long BlockCache::choose_victim() {
    for (unsigned long checked = 0; checked < slots_.size() * 2; ++checked) {
        const unsigned long kIndex = next_;
        next_                      = (next_ + 1) % slots_.size();
        Slot& candidate            = slots_[kIndex];
        if (candidate.pinned) {
            continue;
        }
        if (!candidate.live || !candidate.referenced) {
            return kIndex;
        }
        candidate.referenced = false;
    }
    return ~0UL;
}

void BlockCache::remove_index(unsigned long index) {
    unsigned long* link = &buckets_[slots_[index].page % buckets_.size()];
    while (*link != index) {
        link = &slots_[*link].next_hash;
    }
    *link                   = slots_[index].next_hash;
    slots_[index].next_hash = ~0UL;
}

BlockCache::Slot* BlockCache::claim_slot(unsigned long page) {
    if (slots_.empty()) {
        return nullptr;
    }
    const unsigned long kHit = find_slot(page);
    if (kHit != ~0UL) {
        slots_[kHit].referenced = true;
        return &slots_[kHit];
    }
    const unsigned long kIndex = choose_victim();
    if (kIndex == ~0UL) {
        return nullptr;
    }
    Slot& victim = slots_[kIndex];
    if (victim.live && victim.dirty && !spill(victim)) {
        return nullptr;
    }
    if (victim.live) {
        remove_index(kIndex);
    }
    victim.live  = false;
    victim.dirty = false;
    if (victim.bytes == nullptr) {
        victim.bytes = std::make_unique<uint8_t[]>(kSlotBytes);
    }
    const Lba       kPageStart{.value = page * kCachePageSectors};
    const BlockSpan kWhole{.value = kCachePageSectors};
    if (!queue_.read(kPageStart, kWhole, victim.bytes.get())) {
        return nullptr;
    }
    victim.page        = page;
    victim.live        = true;
    victim.referenced  = true;
    const auto kBucket = page % buckets_.size();
    victim.next_hash   = buckets_[kBucket];
    buckets_[kBucket]  = kIndex;
    return &victim;
}

bool BlockCache::spill(Slot& slot) {
    const Lba       kPageStart{.value = slot.page * kCachePageSectors};
    const BlockSpan kWhole{.value = kCachePageSectors};
    if (!queue_.write(kPageStart, kWhole, slot.bytes.get())) {
        return false;
    }
    slot.dirty = false;
    return true;
}

BlockCache::Batch::Page* BlockCache::Batch::find(unsigned long number) {
    const auto kFound = std::ranges::find(pages_, number, &Page::number);
    return kFound == pages_.end() ? nullptr : &*kFound;
}

bool BlockCache::Batch::read(Lba first, void* sink, unsigned long bytes) {
    if (failed_ || bytes > kSlotBytes - offset_of(first)) {
        failed_ = true;
        return false;
    }
    const auto* page = find(page_of(first));
    if (page != nullptr) {
        base::CopyBytes(sink, page->bytes.get() + offset_of(first), bytes);
        return true;
    }
    if (!cache_.read(first, sink, bytes)) {
        failed_ = true;
        return false;
    }
    return true;
}
bool BlockCache::Batch::patch(Lba first, unsigned long offset, unsigned long bytes,
                              const void* source) {
    const auto kStart = offset_of(first);
    if (failed_ || offset > kSlotBytes - kStart || bytes > kSlotBytes - kStart - offset) {
        failed_ = true;
        return false;
    }
    auto* page = find(page_of(first));
    if (page == nullptr) {
        const auto kNumber = page_of(first);
        auto       buffer  = std::make_unique_for_overwrite<uint8_t[]>(kSlotBytes);
        if (!cache_.read(Lba{.value = kNumber * kCachePageSectors}, buffer.get(), kSlotBytes)) {
            failed_ = true;
            return false;
        }
        pages_.push_back({.number = kNumber, .bytes = std::move(buffer)});
        page = &pages_.back();
    }
    base::CopyBytes(page->bytes.get() + kStart + offset, source, bytes);
    return true;
}

void BlockCache::Batch::unpin() {
    for (auto& page : pages_) {
        if (page.slot != nullptr) {
            page.slot->pinned = false;
            page.slot         = nullptr;
        }
    }
}

bool BlockCache::Batch::commit() {
    if (failed_) {
        return false;
    }
    const proc::MutexGuard kGate(cache_.gate_);
    for (auto& page : pages_) {
        page.slot = cache_.claim_slot(page.number);
        if (page.slot == nullptr) {
            unpin();
            failed_ = true;
            return false;
        }
        page.slot->pinned = true;
    }
    for (const auto& page : pages_) {
        base::CopyBytes(page.slot->bytes.get(), page.bytes.get(), kSlotBytes);
        page.slot->dirty = true;
    }
    unpin();
    return true;
}

}  // namespace cinux::driver

#include "kernel/mm/heap_runtime.hpp"

#include <cstddef>
#include <limits>
#include <memory>
#include <new>
#include <utility>

#include "cinux/addr.hpp"
#include "cinux/assert.hpp"
#include "cinux/math.hpp"
#include "cinux/memory.hpp"
#include "cinux/ptr.hpp"
#include "cinux/spin_mutex.hpp"
#include "kernel/arch/irq_guard.hpp"
#include "kernel/arch/page.hpp"
#include "kernel/arch/space.hpp"
#include "kernel/arch/space_control.hpp"
#include "kernel/mm/heap.hpp"
#include "kernel/mm/heap_config.hpp"
#include "kernel/mm/page_walk.hpp"
#include "kernel/mm/pmm.hpp"
#include "kernel/mm/vmm.hpp"

namespace cinux::mm {

namespace {

using arch::page::kSize;
constexpr unsigned long kHeapStart = arch::space::kHeapBase + kHeapLowerGuardBytes;
base::SpinMutex         g_heap_gate;

// Reserve both data and page-table frames before publishing any mapping.
// The frames themselves store the links. No heap allocation or remote TLB
// flush (which can wait on another CPU) is needed under the heap lock.
class HeapPages {
public:
    HeapPages()                            = default;
    HeapPages(const HeapPages&)            = delete;
    HeapPages& operator=(const HeapPages&) = delete;

    ~HeapPages() {
        while (head_ != 0) {
            Pmm::self().free_page(base::PhysAddr{take_frame()});
        }
    }

    bool reserve(unsigned long count) {
        for (unsigned long page = 0; page < count; ++page) {
            const auto kFrame = Pmm::self().allocate_page();
            if (kFrame == base::PhysAddr{}) {
                return false;
            }
            *base::PtrAt<unsigned long>(arch::space::DirectMapVirt(kFrame.raw)) = head_;
            head_                                                               = kFrame.raw;
        }
        return true;
    }

    unsigned long take_frame() {
        base::safety::Check(head_ != 0, "heap page reservation undercount");
        const auto kFrame = head_;
        head_ = std::exchange(*base::PtrAt<unsigned long>(arch::space::DirectMapVirt(kFrame)), 0UL);
        return kFrame;
    }

    // The shared walk uses its usual direct map, but it must only draw
    // tables from the reservation once any mappings have been installed.
    walk::Entry* table(unsigned long physical) { return tables_.table(physical); }

    unsigned long take_page() {
        const auto kFrame = take_frame();
        base::SetBytes(table(kFrame), 0, kSize);
        return kFrame;
    }

private:
    KernelTables  tables_;
    unsigned long head_ = 0;
};

bool map_heap_pages(unsigned long begin, unsigned long end) {
    unsigned long frames = (end - begin) / kSize;
    if (frames > Pmm::self().free_page_count()) {
        return false;
    }
    HeapPages  pages;
    const auto kRoot = arch::space::ActiveRoot();
    for (auto spot = begin; spot < end; spot += kSize) {
        const auto kSlot = walk::FindSlot(pages, kRoot, spot);
        if (kSlot.entry != nullptr) {
            if (walk::DescriptorPresent(*kSlot.entry)) {
                return false;
            }
            continue;
        }
        // After bring-up, only existing root entries are shared by all
        // spaces. In particular this stops at the ARM heap reservation.
        if (kSlot.level == walk::kUpperLevels[0] && begin != kHeapStart) {
            return false;
        }
        // Count each missing subtree once, on its first covered page.
        for (const auto kLevel : walk::kUpperLevels) {
            const auto kShift = walk::IndexRange(kLevel).low;
            if (kShift <= walk::IndexRange(kSlot.level).low &&
                (spot == begin || walk::LowBits(spot, kShift) == 0)) {
                ++frames;
            }
        }
    }
    if (!pages.reserve(frames)) {
        return false;
    }
    // Only the heap gate's owner writes this range. All slots are empty
    // and all frames are in hand, so no fallible work remains.
    for (auto spot = begin; spot < end; spot += kSize) {
        base::safety::Check(walk::MapPage(pages, kRoot, spot, pages.take_frame()),
                            "heap mapping changed during growth");
    }
    return true;
}

// Grow by whole pages plus one spare for block headers.
void* heap_allocate(unsigned long bytes) {
    const cinux::arch::IrqGuard kGuard;
    const auto                  kLock = g_heap_gate.guard();
    if (void* const kBlock = Heap::self().allocate(bytes)) {
        return kBlock;
    }
    const auto kOldTop = Heap::self().top();
    const auto kRoom   = (~0UL - kOldTop) / kSize;
    if (kOldTop == 0 || kRoom == 0 || bytes > (kRoom - 1) * kSize) {
        return nullptr;
    }
    const auto kNewTop = kOldTop + base::math::AlignUp(bytes, kSize) + kSize;
    if (!map_heap_pages(kOldTop, kNewTop)) {
        return nullptr;
    }
    base::safety::Check(Heap::self().grow(kNewTop), "invalid kernel heap growth");
    return Heap::self().allocate(bytes);
}

bool heap_free(void* block) {
    const cinux::arch::IrqGuard kGuard;
    const auto                  kLock = g_heap_gate.guard();
    return Heap::self().free(block);
}

}  // namespace

bool BringUpHeap() {
    if (!map_heap_pages(kHeapStart, kHeapStart + kHeapInitialBytes)) {
        return false;
    }
    return Heap::self().init(kHeapStart, kHeapInitialBytes);
}

}  // namespace cinux::mm

// Both freestanding libstdc++ headers declare this tag extern. The kernel
// does not link libsupc++, so it supplies the one object used by callers.
// NOLINTNEXTLINE(bugprone-std-namespace-modification) definition of the freestanding ABI tag
constinit const std::nothrow_t std::nothrow{};

void* operator new(std::size_t bytes, const std::nothrow_t& /*tag*/) noexcept {
    return cinux::mm::heap_allocate(static_cast<unsigned long>(bytes));
}

void* operator new[](std::size_t bytes, const std::nothrow_t& tag) noexcept {
    return ::operator new(bytes, tag);
}

void* operator new(std::size_t bytes) {
    void* const kBlock = ::operator new(bytes, std::nothrow);
    cinux::base::safety::Check(kBlock != nullptr, "kernel heap exhausted");
    return kBlock;
}

void* operator new[](std::size_t bytes) {
    return ::operator new(bytes);
}

void operator delete(void* block) noexcept {
    if (block == nullptr) {
        return;
    }
    cinux::base::safety::Check(cinux::mm::heap_free(block), "invalid heap free");
}

void operator delete(void* block, std::size_t) noexcept {
    ::operator delete(block);
}

void operator delete[](void* block) noexcept {
    ::operator delete(block);
}

void operator delete[](void* block, std::size_t) noexcept {
    ::operator delete(block);
}

void operator delete(void* block, const std::nothrow_t& /*tag*/) noexcept {
    ::operator delete(block);
}

void operator delete[](void* block, const std::nothrow_t& /*tag*/) noexcept {
    ::operator delete[](block);
}

namespace {

// Heap::allocate guarantees 16-byte alignment even on ARM, where default new requires 8.
constexpr std::size_t kHeapAlignment = 16;
static_assert(__STDCPP_DEFAULT_NEW_ALIGNMENT__ <= kHeapAlignment);

void** backing_block_slot(const void* aligned) {
    return cinux::base::PtrAt<void*>(reinterpret_cast<unsigned long>(aligned) - sizeof(void*));
}

}  // namespace

void* operator new(std::size_t bytes, std::align_val_t alignment,
                   const std::nothrow_t& tag) noexcept {
    const auto kAlign = static_cast<std::size_t>(alignment);
    if (kAlign == 0 || (kAlign & (kAlign - 1)) != 0) {
        return nullptr;
    }
    if (kAlign <= kHeapAlignment) {
        return ::operator new(bytes, tag);
    }

    // The next strictly higher boundary is at most kAlign bytes away and
    // leaves at least one heap-aligned word for the original pointer. Keep
    // even a zero-size result inside the block when its base is aligned.
    const auto kPayload = bytes == 0 ? 1 : bytes;
    if (kPayload > std::numeric_limits<std::size_t>::max() - kAlign) {
        return nullptr;
    }
    void* const kBlock = ::operator new(kPayload + kAlign, tag);
    if (kBlock == nullptr) {
        return nullptr;
    }
    const auto  kAddress = (reinterpret_cast<unsigned long>(kBlock) + kAlign) & ~(kAlign - 1);
    void* const kAligned = cinux::base::PtrAt<void>(kAddress);
    std::construct_at(backing_block_slot(kAligned), kBlock);
    return kAligned;
}

void* operator new[](std::size_t bytes, std::align_val_t alignment,
                     const std::nothrow_t& tag) noexcept {
    return ::operator new(bytes, alignment, tag);
}

void* operator new(std::size_t bytes, std::align_val_t alignment) {
    void* const kBlock = ::operator new(bytes, alignment, std::nothrow);
    cinux::base::safety::Check(kBlock != nullptr, "kernel heap exhausted");
    return kBlock;
}

void* operator new[](std::size_t bytes, std::align_val_t alignment) {
    return ::operator new(bytes, alignment);
}

void operator delete(void* block, std::align_val_t alignment) noexcept {
    if (block != nullptr && static_cast<std::size_t>(alignment) > kHeapAlignment) {
        block = *backing_block_slot(block);
    }
    ::operator delete(block);
}

void operator delete[](void* block, std::align_val_t alignment) noexcept {
    ::operator delete(block, alignment);
}

void operator delete(void* block, std::size_t /*bytes*/, std::align_val_t alignment) noexcept {
    ::operator delete(block, alignment);
}

void operator delete[](void* block, std::size_t /*bytes*/, std::align_val_t alignment) noexcept {
    ::operator delete[](block, alignment);
}

void operator delete(void* block, std::align_val_t alignment,
                     const std::nothrow_t& /*tag*/) noexcept {
    ::operator delete(block, alignment);
}

void operator delete[](void* block, std::align_val_t alignment,
                       const std::nothrow_t& /*tag*/) noexcept {
    ::operator delete[](block, alignment);
}

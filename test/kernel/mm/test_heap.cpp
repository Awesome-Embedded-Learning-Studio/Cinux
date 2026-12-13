#include <cstddef>
#include <new>

#include "cinux/addr.hpp"
#include "cinux/literal_types.hpp"
#include "cinux/ptr.hpp"
#include "framework_kernel.hpp"
#include "kernel/arch/page.hpp"
#include "kernel/arch/space.hpp"
#include "kernel/boot/print.hpp"
#include "kernel/mm/heap.hpp"
#include "kernel/mm/page_walk.hpp"
#include "kernel/mm/pmm.hpp"
#include "kernel/mm/pmm_config.hpp"
#include "kernel/mm/vmm.hpp"
#include "test_assert.hpp"
#include "test_case.hpp"  // NOLINT(misc-include-cleaner) consumed by the TEST() macro body

namespace {

using cinux::base::operator""_MiB;

TEST("heap: nothrow rejects impossible requests without consuming heap or frames") {
    const auto&                heap   = cinux::mm::Heap::self();
    const auto                 kTop   = heap.top();
    const auto                 kFree  = heap.free_bytes();
    const auto                 kPages = cinux::mm::Pmm::self().free_page_count();
    // Explicit allocation calls cannot be elided like a new-expression.
    const volatile std::size_t kBytes = ~std::size_t{0};
    void* const                kOne   = ::operator new(kBytes, std::nothrow);
    void* const                kArray = ::operator new[](kBytes, std::nothrow);
    // Growth needs one extra page for block metadata.
    void* const kBlock   = ::operator new[](kPages * cinux::arch::page::kSize, std::nothrow);
    const bool  kRefused = kOne == nullptr && kArray == nullptr && kBlock == nullptr;
    ::operator delete(kOne, std::nothrow);
    ::operator delete[](kArray, std::nothrow);
    ::operator delete[](kBlock, std::nothrow);
    ASSERT_TRUE(kRefused);
    ASSERT_EQ(heap.top(), kTop);
    ASSERT_EQ(heap.free_bytes(), kFree);
    ASSERT_EQ(cinux::mm::Pmm::self().free_page_count(), kPages);
}

struct Run {
    Run*                  next;
    cinux::base::PhysAddr physical;
    int                   order;
};

// Leave exactly budget pages available without using the heap under test.
Run* hold_surplus(cinux::mm::Pmm& pmm, unsigned long budget) {
    Run* held = nullptr;
    for (int order = cinux::mm::kMaxOrder; order >= 0; --order) {
        while (pmm.free_page_count() >= budget + (1UL << static_cast<unsigned>(order))) {
            const auto kRun = pmm.allocate_pages(order);
            if (kRun.raw == 0) {
                break;
            }
            auto* const kNode =
                cinux::base::PtrAt<Run>(cinux::arch::space::DirectMapVirt(kRun.raw));
            *kNode = {.next = held, .physical = kRun, .order = order};
            held   = kNode;
        }
    }
    return held;
}

TEST("heap: a missing table frame returns the entire pending expansion") {
    using cinux::arch::page::kSize;
    const auto& heap          = cinux::mm::Heap::self();
    auto&       pmm           = cinux::mm::Pmm::self();
    const auto  kBefore       = pmm.free_page_count();
    const auto  kTop          = heap.top();
    const auto  kFree         = heap.free_bytes();
    // Span at least one new leaf table, allowing just enough frames for
    // the data and the heap's spare page, but not for that table.
    const auto  kPayloadPages = (kFree / kSize) + cinux::mm::walk::kEntriesPerTable;
    const auto  kBudget       = kPayloadPages + 1;
    ASSERT_GT(kBefore, kBudget);
    const Run*  held       = hold_surplus(pmm, kBudget);
    const auto  kAvailable = pmm.free_page_count();
    void* const kBlock     = ::operator new[](kPayloadPages * kSize, std::nothrow);
    const bool  kRefused   = kBlock == nullptr;
    ::operator delete[](kBlock, std::nothrow);
    while (held != nullptr) {
        const Run kRun = *held;
        held           = kRun.next;
        pmm.free_pages(kRun.physical, kRun.order);
    }
    ASSERT_EQ(kAvailable, kBudget);
    ASSERT_TRUE(kRefused);
    ASSERT_EQ(pmm.free_page_count(), kBefore);
    ASSERT_EQ(heap.top(), kTop);
    ASSERT_EQ(heap.free_bytes(), kFree);
    cinux::mm::KernelTables tables;
    ASSERT_EQ(cinux::mm::walk::TranslatePage(tables, cinux::mm::KernelPageRoot(), kTop), 0UL);
}

TEST("heap: ordinary delete and delete[] destroy nothrow allocations") {
    struct Item {
        unsigned* destroyed;
        ~Item() { ++*destroyed; }
    };
    const auto kFree         = cinux::mm::Heap::self().free_bytes();
    unsigned   destroyed     = 0;
    // Keep the returned address observable even under allocation elision.
    const Item* volatile one = new (std::nothrow) Item{&destroyed};
    ASSERT_NOT_NULL(one);
    delete one;
    ASSERT_EQ(destroyed, 1U);
    const auto* const kArray = new (std::nothrow) Item[3]{{&destroyed}, {&destroyed}, {&destroyed}};
    ASSERT_NOT_NULL(kArray);
    delete[] kArray;
    ASSERT_EQ(destroyed, 4U);
    ASSERT_EQ(cinux::mm::Heap::self().free_bytes(), kFree);
}

TEST("heap: matching nothrow deallocation functions return raw storage") {
    const auto& heap      = cinux::mm::Heap::self();
    const auto  kFree     = heap.free_bytes();
    void* const kOne      = ::operator new(0, std::nothrow);
    const auto  kAfterOne = heap.free_bytes();
    ::operator delete(kOne, std::nothrow);
    ASSERT_LT(kAfterOne, kFree);
    ASSERT_EQ(heap.free_bytes(), kFree);
    void* const kArray      = ::operator new[](128, std::nothrow);
    const auto  kAfterArray = heap.free_bytes();
    ::operator delete[](kArray, std::nothrow);
    ASSERT_LT(kAfterArray, kFree);
    ASSERT_EQ(heap.free_bytes(), kFree);
}

bool is_aligned(const void* block, std::size_t alignment) {
    // Observe the actual address, not the alloc_align promise in <new>.
    const volatile auto kAddress = reinterpret_cast<unsigned long>(block);
    return kAddress != 0 && kAddress % alignment == 0;
}

TEST("heap: explicit native alignment costs no more than ordinary new") {
    const auto& heap       = cinux::mm::Heap::self();
    const auto  kFree      = heap.free_bytes();
    void* const kPlain     = ::operator new(16);
    const auto  kRemaining = heap.free_bytes();
    ::operator delete(kPlain);
    constexpr std::align_val_t kAlignments[] = {
        std::align_val_t{1},
        std::align_val_t{__STDCPP_DEFAULT_NEW_ALIGNMENT__},
        std::align_val_t{16},
    };
    for (const auto kAlignment : kAlignments) {
        void* const kBlock   = ::operator new(16, kAlignment);
        const auto  kAfter   = heap.free_bytes();
        const bool  kAligned = is_aligned(kBlock, 16);
        ::operator delete(kBlock, kAlignment);
        ASSERT_TRUE(kAligned);
        ASSERT_EQ(kAfter, kRemaining);
        ASSERT_EQ(heap.free_bytes(), kFree);
    }
}

TEST("heap: zero-size aligned allocations are distinct and accept matching nothrow delete") {
    constexpr std::align_val_t kAlign{32};
    const auto                 kFree  = cinux::mm::Heap::self().free_bytes();
    void* const                kOne   = ::operator new(0, kAlign, std::nothrow);
    void* const                kArray = ::operator new[](0, kAlign, std::nothrow);
    const bool kValid = kOne != kArray && is_aligned(kOne, 32) && is_aligned(kArray, 32);
    ::operator delete(kOne, kAlign, std::nothrow);
    ::operator delete[](kArray, kAlign, std::nothrow);
    ASSERT_TRUE(kValid);
    ASSERT_EQ(cinux::mm::Heap::self().free_bytes(), kFree);
}

TEST("heap: page-aligned storage remains writable across a page boundary") {
    constexpr auto             kPage = cinux::arch::page::kSize;
    constexpr std::align_val_t kAlign{kPage};
    const auto                 kFree  = cinux::mm::Heap::self().free_bytes();
    void* const                kBlock = ::operator new[](kPage + 1, kAlign);
    auto* const                kBytes = static_cast<volatile unsigned char*>(kBlock);
    kBytes[0]                         = 1;
    kBytes[kPage]                     = 2;
    const bool kValid = is_aligned(kBlock, kPage) && kBytes[0] == 1 && kBytes[kPage] == 2;
    ::operator delete[](kBlock, kAlign);
    ASSERT_TRUE(kValid);
    ASSERT_EQ(cinux::mm::Heap::self().free_bytes(), kFree);
}

TEST("heap: aligned nothrow rejects invalid alignment and padding overflow without growth") {
    const auto& heap      = cinux::mm::Heap::self();
    const auto  kTop      = heap.top();
    const auto  kFree     = heap.free_bytes();
    const auto  kPages    = cinux::mm::Pmm::self().free_page_count();
    const auto  kRejected = [](std::size_t bytes, std::align_val_t alignment) {
        void* const kOne     = ::operator new(bytes, alignment, std::nothrow);
        void* const kArray   = ::operator new[](bytes, alignment, std::nothrow);
        const bool  kRefused = kOne == nullptr && kArray == nullptr;
        ::operator delete(kOne, alignment, std::nothrow);
        ::operator delete[](kArray, alignment, std::nothrow);
        return kRefused;
    };
    const volatile std::align_val_t kZero{0};
    const volatile std::align_val_t kOdd{3};
    ASSERT_TRUE(kRejected(1, kZero));
    ASSERT_TRUE(kRejected(1, kOdd));
    // Adding the padding reaches SIZE_MAX in one case and wraps in the other.
    constexpr std::align_val_t kAlign{64};
    const volatile std::size_t kLimit = ~std::size_t{0} - 64;
    ASSERT_TRUE(kRejected(kLimit, kAlign));
    ASSERT_TRUE(kRejected(kLimit + 1, kAlign));
    ASSERT_EQ(heap.top(), kTop);
    ASSERT_EQ(heap.free_bytes(), kFree);
    ASSERT_EQ(cinux::mm::Pmm::self().free_page_count(), kPages);
}

TEST("heap: over-aligned delete and delete[] run destructors and recover the backing blocks") {
    struct alignas(64) Item {
        unsigned* destroyed;
        ~Item() { ++*destroyed; }
    };
    const auto kFree         = cinux::mm::Heap::self().free_bytes();
    unsigned   destroyed     = 0;
    const Item* volatile one = new Item{&destroyed};
    const bool kAligned      = is_aligned(one, alignof(Item));
    delete one;
    ASSERT_TRUE(kAligned);
    ASSERT_EQ(destroyed, 1U);
    const Item* volatile array =
        new (std::nothrow) Item[3]{{&destroyed}, {&destroyed}, {&destroyed}};
    const bool kArrayAligned = is_aligned(array, alignof(Item));
    delete[] array;
    ASSERT_TRUE(kArrayAligned);
    ASSERT_EQ(destroyed, 4U);
    ASSERT_EQ(cinux::mm::Heap::self().free_bytes(), kFree);
}

TEST("heap: new and delete round trip through operator new") {
    auto* const kBlock = new unsigned long[64];
    kBlock[0]          = 0x114514UL;
    kBlock[63]         = 0x200330UL;
    auto const kHead   = kBlock[0];
    auto const kTail   = kBlock[63];
    delete[] kBlock;
    ASSERT_TRUE(kHead == 0x114514UL);
    ASSERT_TRUE(kTail == 0x200330UL);
}

TEST("heap: a large allocation grows the span and stays writable") {
    unsigned long const kTopBefore = cinux::mm::Heap::self().top();
    auto* const         kBig       = new unsigned char[2_MiB];
    unsigned long const kTopAfter  = cinux::mm::Heap::self().top();
    kBig[0]                        = 1;
    kBig[2_MiB - 1]                = 2;
    int const  kHead               = kBig[0];
    int const  kTail               = kBig[2_MiB - 1];
    auto const kSpot               = reinterpret_cast<unsigned long>(kBig);
    cinux::print::Println("[ktest] heap grew: top %X -> %X, block %X", kTopBefore, kTopAfter,
                          kSpot);
    delete[] kBig;
    ASSERT_TRUE(kTopAfter > kTopBefore);
    ASSERT_EQ(kHead, 1);
    ASSERT_EQ(kTail, 2);
}

TEST("heap: freed blocks are reused before the span grows again") {
    auto* const         kFirst     = new unsigned long(1);
    auto* const         kSecond    = new unsigned long(2);
    unsigned long const kTop       = cinux::mm::Heap::self().top();
    auto const          kFirstSpot = reinterpret_cast<unsigned long>(kFirst);
    delete kFirst;
    auto* const kThird     = new unsigned long(3);
    auto const  kThirdSpot = reinterpret_cast<unsigned long>(kThird);
    cinux::print::Println("[ktest] heap reuse: first %X third %X", kFirstSpot, kThirdSpot);
    delete kSecond;
    delete kThird;
    ASSERT_TRUE(kThirdSpot == kFirstSpot);
    ASSERT_TRUE(cinux::mm::Heap::self().top() == kTop);
}

}  // namespace

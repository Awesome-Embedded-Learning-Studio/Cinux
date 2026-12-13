#include "framework.hpp"
#include "cinux/literal_types.hpp"
#include "kernel/mm/heap.hpp"
#include "test_assert.hpp"

namespace {

using cinux::base::operator""_GiB;
using cinux::base::operator""_KiB;

alignas(16) unsigned char g_pool[64 * 1024];

unsigned long pool_base() {
    return reinterpret_cast<unsigned long>(g_pool);
}

}  // namespace

TEST("heap: init claims the span as one free block") {
    cinux::mm::Heap heap;
    ASSERT_TRUE(heap.init(pool_base(), 16_KiB));
    ASSERT_TRUE(heap.free_bytes() == 16_KiB - 32 - 16);
    ASSERT_TRUE(heap.top() == pool_base() + 16_KiB);
    ASSERT_TRUE(!heap.init(pool_base() + 8, 16_KiB));
}

TEST("heap: invalid spans leave the heap unchanged") {
    cinux::mm::Heap heap;
    ASSERT_FALSE(heap.grow(pool_base() + 16_KiB));
    ASSERT_TRUE(heap.init(pool_base(), 16_KiB));
    const auto kTop  = heap.top();
    const auto kFree = heap.free_bytes();
    ASSERT_FALSE(heap.init(0, 16_KiB));
    ASSERT_FALSE(heap.init(pool_base(), 16_KiB - 1));
    ASSERT_FALSE(heap.init(pool_base(), ~0UL - pool_base() + 1));
    ASSERT_EQ(heap.top(), kTop);
    ASSERT_EQ(heap.free_bytes(), kFree);
}

TEST("heap: alignment overflow cannot turn a huge request into a small block") {
    cinux::mm::Heap heap;
    ASSERT_TRUE(heap.init(pool_base(), 16_KiB));
    const auto kFree = heap.free_bytes();
    ASSERT_NULL(heap.allocate(~0UL));
    ASSERT_NULL(heap.allocate(~0UL - 7));
    ASSERT_EQ(heap.free_bytes(), kFree);
    void* const kBlock = heap.allocate(kFree);
    ASSERT_NOT_NULL(kBlock);
    ASSERT_NULL(heap.allocate(0));
    ASSERT_TRUE(heap.free(kBlock));
    ASSERT_EQ(heap.free_bytes(), kFree);
}

TEST("heap: allocate returns aligned payloads and spends free bytes") {
    cinux::mm::Heap heap;
    ASSERT_TRUE(heap.init(pool_base(), 16_KiB));
    unsigned long const kBefore = heap.free_bytes();
    // NOLINTNEXTLINE(misc-const-correctness)
    void* const         kBlock  = heap.allocate(64);
    ASSERT_TRUE(kBlock != nullptr);
    ASSERT_TRUE(reinterpret_cast<unsigned long>(kBlock) % 16 == 0);
    ASSERT_TRUE(heap.free_bytes() == kBefore - 64 - 32 - 16);
    ASSERT_TRUE(heap.allocate(1) != nullptr);
}

TEST("heap: free restores the span through coalescing") {
    cinux::mm::Heap heap;
    ASSERT_TRUE(heap.init(pool_base(), 16_KiB));
    unsigned long const kBefore = heap.free_bytes();
    void* const         kFirst  = heap.allocate(64);
    void* const         kSecond = heap.allocate(64);
    void* const         kThird  = heap.allocate(64);
    ASSERT_TRUE(heap.free(kSecond));
    ASSERT_TRUE(heap.free(kFirst));
    ASSERT_TRUE(heap.free(kThird));
    ASSERT_TRUE(heap.free_bytes() == kBefore);
    ASSERT_TRUE(heap.free(kThird) == false);
}

TEST("heap: first fit reuses the lowest fitting hole") {
    cinux::mm::Heap heap;
    ASSERT_TRUE(heap.init(pool_base(), 16_KiB));
    void* const kFirst  = heap.allocate(64);
    // NOLINTNEXTLINE(misc-const-correctness)
    void* const kSecond = heap.allocate(64);
    ASSERT_TRUE(heap.free(kFirst));
    // NOLINTNEXTLINE(misc-const-correctness)
    void* const kAgain = heap.allocate(32);
    ASSERT_TRUE(kAgain == kFirst);
    ASSERT_TRUE(heap.allocate(16) != nullptr);
    ASSERT_TRUE(kSecond != kFirst);
}

TEST("heap: refused pointers stay refused") {
    cinux::mm::Heap heap;
    ASSERT_TRUE(heap.init(pool_base(), 16_KiB));
    ASSERT_TRUE(!heap.free(nullptr));
    ASSERT_TRUE(!heap.free(g_pool + 7));
    ASSERT_TRUE(!heap.free(g_pool + 32_KiB));
    ASSERT_TRUE(heap.allocate(1_GiB) == nullptr);
}

TEST("heap: grow appends usable space") {
    cinux::mm::Heap heap;
    ASSERT_TRUE(heap.init(pool_base(), 16_KiB));
    // NOLINTNEXTLINE(misc-const-correctness)
    void* const kFiller = heap.allocate(12_KiB);
    ASSERT_TRUE(kFiller != nullptr);
    ASSERT_TRUE(heap.allocate(8_KiB) == nullptr);
    ASSERT_TRUE(heap.grow(pool_base() + 32_KiB));
    // NOLINTNEXTLINE(misc-const-correctness)
    void* const kLate = heap.allocate(8_KiB);
    ASSERT_TRUE(kLate != nullptr);
    ASSERT_TRUE(heap.top() == pool_base() + 32_KiB);
    ASSERT_TRUE(heap.grow(pool_base() + 32_KiB) == false);
}

int main() {
    return cinux::test::RunAll();
}

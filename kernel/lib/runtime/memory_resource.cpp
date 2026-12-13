#include <atomic>
#include <cstddef>
#include <memory_resource>
#include <new>

#include "cinux/assert.hpp"

namespace {

using Resource = std::pmr::memory_resource;

class HeapResource final : public Resource {
    void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        return ::operator new(bytes, std::align_val_t{alignment});
    }

    void do_deallocate(void* block, std::size_t bytes, std::size_t alignment) noexcept override {
        ::operator delete(block, bytes, std::align_val_t{alignment});
    }

    [[nodiscard]] bool do_is_equal(const Resource& other) const noexcept override {
        return this == &other;
    }
};

class NullResource final : public Resource {
    void* do_allocate(std::size_t /*bytes*/, std::size_t /*alignment*/) override {
        cinux::base::safety::AssertionFailed("allocation from null_memory_resource");
    }

    void do_deallocate(void* /*block*/, std::size_t /*bytes*/, std::size_t /*alignment*/) override {
    }

    [[nodiscard]] bool do_is_equal(const Resource& other) const noexcept override {
        return this == &other;
    }
};

static_assert(std::atomic<Resource*>::is_always_lock_free);
constinit std::atomic<Resource*> g_default{nullptr};

Resource* resolve(Resource* resource) noexcept {
    return resource != nullptr ? resource : std::pmr::new_delete_resource();
}

}  // namespace

// These are the out-of-line definitions declared by <memory_resource>.
// NOLINTNEXTLINE(bugprone-std-namespace-modification) libstdc++ resource ABI
namespace std::pmr {

memory_resource::~memory_resource() = default;

memory_resource* new_delete_resource() noexcept {
    static constinit HeapResource resource;
    return &resource;
}

memory_resource* null_memory_resource() noexcept {
    static constinit NullResource resource;
    return &resource;
}

memory_resource* get_default_resource() noexcept {
    return resolve(g_default.load(memory_order_acquire));
}

// NOLINTNEXTLINE(bugprone-reserved-identifier,readability-identifier-naming) libstdc++ ABI
memory_resource* set_default_resource(memory_resource* __r) noexcept {
    return resolve(g_default.exchange(__r, memory_order_acq_rel));
}

}  // namespace std::pmr

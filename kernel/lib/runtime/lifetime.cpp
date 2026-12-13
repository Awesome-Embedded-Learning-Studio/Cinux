#include "kernel/lib/runtime/lifetime.hpp"

#include <cxxabi.h>

// GCC 14 implicitly declares this when it sees the first nontrivial static
// (including the wait pool in <atomic>). Give it the C linkage first.
// GCC uses this symbol's address as the image token.
// NOLINTNEXTLINE(bugprone-reserved-identifier,readability-identifier-naming,misc-static-initialization-cycle)
extern "C" void* __dso_handle;

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>

#include "cinux/assert.hpp"
#include "cinux/spin_mutex.hpp"
#include "kernel/arch/irq_guard.hpp"

namespace {

using Initializer = void (*)();
extern "C" Initializer g_constructors_start[];
extern "C" Initializer g_constructors_end[];

struct Finalizer {
    void (*destroy)(void*);
    void* object;
    void* image;
};

// Registration must work while a static guard holds interrupts off, including
// inside an allocator. Bound the table instead of recursively asking for heap.
constexpr std::size_t                       kExitSlots = 128;
constinit std::array<Finalizer, kExitSlots> g_records{};
constinit std::size_t                       g_count = 0;
constinit cinux::base::SpinMutex            g_gate;

std::optional<Finalizer> take_last(const void* image) {
    const cinux::arch::IrqGuard kIrq;
    const auto                  kLock = g_gate.guard();
    const auto                  kLive = std::span{g_records}.first(g_count);
    const auto kMatch = std::ranges::find_last_if(kLive, [image](const Finalizer& entry) {
        return image == nullptr || entry.image == image;
    });
    if (kMatch.empty()) {
        return std::nullopt;
    }
    const auto kRecord = kMatch.front();
    std::move(kMatch.begin() + 1, kMatch.end(), kMatch.begin());
    --g_count;
    return kRecord;
}

}  // namespace

void cinux::runtime::RunConstructors() {
    // Called before any AP or task can run. A repeat is a boot wiring error,
    // not an invitation to reconstruct objects already in use.
    static constinit bool started = false;
    base::safety::Check(!started, "kernel constructors already ran");
    started = true;
    std::for_each(g_constructors_start, g_constructors_end, [](Initializer init) { init(); });
}

// A single image handle, with the identity GCC passes to __cxa_atexit.
extern "C" {
constinit void* __dso_handle = static_cast<void*>(&__dso_handle);
}

namespace __cxxabiv1 {

extern "C" int __cxa_atexit(void (*destroy)(void*), void* object, void* image) noexcept {
    const cinux::arch::IrqGuard kIrq;
    const auto                  kLock = g_gate.guard();
    if (g_count == g_records.size()) {
        return -1;
    }
    g_records[g_count++] = {.destroy = destroy, .object = object, .image = image};
    return 0;
}

// NOLINTNEXTLINE(misc-const-correctness) <cxxabi.h> requires a void* image token
extern "C" void __cxa_finalize(void* image) {
    // Only a quiesced image may be finalized. In particular a reboot request
    // can fail or return, so it must not destroy services still owned by tasks.
    // Remove before invoking: a callback may register or finalize another one.
    while (const auto kRecord = take_last(image)) {
        kRecord->destroy(kRecord->object);
    }
}

}  // namespace __cxxabiv1

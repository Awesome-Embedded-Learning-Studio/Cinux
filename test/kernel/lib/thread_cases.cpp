#include <atomic>
#include <condition_variable>
#include <latch>
#include <memory>
#include <mutex>
#include <semaphore>
#include <shared_mutex>
#include <stop_token>
#include <thread>
#include <utility>

#include "kernel/proc/scheduler.hpp"
#include "test/kernel/lib/stdlib_cases.hpp"

namespace cinux::test::stdlib {
namespace {

bool publication() {
    unsigned        result{};
    std::thread::id observed;
    std::thread     worker(
        [&](std::unique_ptr<unsigned> value) {
            observed = std::this_thread::get_id();
            result   = *value;
        },
        std::make_unique<unsigned>(42));
    const auto kId   = worker.get_id();
    auto       moved = std::move(worker);
    moved.join();
    // The C++ thread move postcondition explicitly makes the source non-joinable.
    // NOLINTNEXTLINE(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
    const bool kEmpty = !worker.joinable();
    return result == 42 && kId != std::this_thread::get_id() && kId == observed && kEmpty &&
           !moved.joinable() && moved.get_id() == std::thread::id{};
}

bool unrelated_wake() {
    // An unrelated scheduler wake is not a completed join. On a single CPU
    // the yield puts the waiting parent back on CPU before the store.
    auto* const       kParent = proc::Scheduler::self().current();
    std::atomic<bool> published{};
    std::thread       worker([&] {
        proc::Scheduler::self().unblock(*kParent);
        std::this_thread::yield();
        published.store(true, std::memory_order_relaxed);
    });
    worker.join();
    return published.load(std::memory_order_relaxed);
}

bool rendezvous() {
    std::once_flag          once;
    std::once_flag          nested;
    std::mutex              gate;
    std::condition_variable changed;
    unsigned                entered  = 0;
    unsigned                first    = 0;
    bool                    released = false;
    unsigned                count    = 0;
    const auto              kRun     = [&] {
        std::call_once(once, [&] {
            ++first;
            std::this_thread::yield();
            std::call_once(nested, [&] { ++first; });
        });
        {
            std::unique_lock lock(gate);
            ++entered;
            changed.notify_all();
            changed.wait(lock, [&] { return released; });
        }
        for (unsigned i = 0; i < 32; ++i) {
            const std::scoped_lock kLock(gate);
            const auto             kBefore = count;
            std::this_thread::yield();
            count = kBefore + 1;
        }
    };
    std::thread one(kRun);
    std::thread two(kRun);
    {
        std::unique_lock lock(gate);
        changed.wait(lock, [&] { return entered == 2; });
        released = true;
    }
    changed.notify_all();
    one.join();
    two.join();
    return first == 2 && count == 64;
}

bool cancellation() {
    std::atomic<bool> started{};
    bool              stopped = false;
    {
        const std::jthread kWorker([&](const std::stop_token& token) {
            started.store(true, std::memory_order_release);
            started.notify_one();
            while (!token.stop_requested()) {
                std::this_thread::yield();
            }
            stopped = true;
        });
        started.wait(false, std::memory_order_acquire);
        // Leaving this scope must both request stop and join.
    }
    return stopped;
}

bool standard_locks() {
    std::recursive_mutex nested;
    {
        const std::scoped_lock kOuter(nested);
        const std::unique_lock kInner(nested, std::try_to_lock);
        if (!kInner.owns_lock()) {
            return false;
        }
    }
    std::shared_mutex     gate;
    std::latch            entered(1);
    std::binary_semaphore resume(0);
    if (resume.try_acquire()) {
        return false;
    }
    unsigned         value = 0;
    bool             held  = false;
    std::shared_lock reader(gate);
    std::thread      writer([&] {
        {
            const std::unique_lock kAttempt(gate, std::try_to_lock);
            held = !kAttempt.owns_lock();
        }
        entered.count_down();
        resume.acquire();
        const std::unique_lock kExclusive(gate);
        value = 17;
    });
    entered.wait();
    reader.unlock();
    resume.release();
    writer.join();
    return held && value == 17;
}

bool detached() {
    const auto  kValue = std::make_shared<std::atomic<unsigned>>(0);
    std::thread worker([kValue] {
        std::this_thread::yield();
        kValue->store(23, std::memory_order_release);
        kValue->notify_all();
    });
    worker.detach();
    kValue->wait(0, std::memory_order_acquire);
    return !worker.joinable() && kValue->load() == 23;
}

}  // namespace

bool ThreadCases() {
    return std::thread::hardware_concurrency() != 0 && publication() && unrelated_wake() &&
           rendezvous() && cancellation() && standard_locks() && detached();
}

}  // namespace cinux::test::stdlib

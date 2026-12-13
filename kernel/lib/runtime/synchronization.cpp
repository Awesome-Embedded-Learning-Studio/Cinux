#include <array>
#include <atomic>
#include <bits/atomic_wait.h>
#include <bits/c++config.h>
#include <bits/gthr-default.h>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <ctime>
#include <mutex>
#include <thread>  // IWYU pragma: keep - declaration of the target sleep hook
#if _GLIBCXX_RELEASE >= 16
#    include <bits/atomic_timed_wait.h>  // IWYU pragma: keep - target wait declarations
#endif

#include "cinux/assert.hpp"
#include "cinux/spin_mutex.hpp"
#include "kernel/arch/irq_guard.hpp"
#include "kernel/arch/per_cpu.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/time/clock.hpp"

namespace {

using cinux::arch::IrqGuard;
using cinux::proc::Scheduler;
using cinux::runtime::WaitQueue;
using Lock = std::unique_lock<cinux::base::SpinMutex>;

// Only wait-list edits and ownership transfers are serialized. IRQ masking
// spans prepare_to_wait + schedule_blocked, but the gate never spans a switch.
constinit cinux::base::SpinMutex g_gate;
constexpr auto                   kForever = ~0ULL;

int park(Lock& lock, WaitQueue& queue, unsigned long long deadline = kForever) {
    auto&       scheduler = Scheduler::self();
    auto* const kTask     = scheduler.current();
    cinux::base::safety::Check(kTask != nullptr, "blocking outside a task");
    cinux::base::safety::Check(cinux::arch::per_cpu::PerCpu::self().no_reschedule_depth == 0,
                               "standard wait with scheduling disabled");
    auto& waiter = kTask->library_wait;
    cinux::base::safety::Check(!waiter.queued, "already in a standard wait queue");
    waiter.task   = kTask;
    waiter.id     = __gthread_self();
    waiter.queued = true;
    waiter.timed  = deadline != kForever;
    queue.push_back(waiter);
    scheduler.prepare_to_wait();
    if (waiter.timed) {
        waiter.task->timed_park_fired.store(false, std::memory_order_relaxed);
        scheduler.arm_timed_park(*waiter.task, deadline);
    }
    lock.unlock();
    scheduler.schedule_blocked();
    lock.lock();
    // A notified CV may already be destroyed, so never touch its queue again.
    if (waiter.queued) {
        cinux::base::safety::Check(queue.remove(waiter), "standard wait lost its queue link");
        waiter.queued = false;
        if (waiter.timed) {
            scheduler.cancel_timed_park(*waiter.task);
        }
    }
    if (waiter.timed && waiter.task->timed_park_fired.exchange(false, std::memory_order_acq_rel)) {
        return ETIMEDOUT;
    }
    return 0;
}

__gthread_t wake_one(WaitQueue& queue) {
    auto& scheduler = Scheduler::self();
    while (auto* waiter = queue.pop_head()) {
        waiter->queued = false;
        if (waiter->timed) {
            // Serialize with expiry before choosing who consumes notify_one.
            // A fired timer can still be awaiting a free run-queue slot, so
            // unblock it too, then pass the notification to the next waiter.
            scheduler.cancel_timed_park(*waiter->task);
        }
        const auto kId = waiter->id;
        const bool kExpired =
            waiter->timed && waiter->task->timed_park_fired.load(std::memory_order_acquire);
        scheduler.unblock(*waiter->task);
        if (!kExpired) {
            return kId;
        }
    }
    return 0;
}

int acquire(Lock& lock, __gthread_mutex_t& mutex, bool try_only, bool recursive) {
    const auto kSelf = __gthread_self();
    if (mutex.owner == 0) {
        mutex.owner = kSelf;
    } else if (mutex.owner != kSelf || !recursive) {
        if (try_only) {
            return EBUSY;
        }
        if (mutex.owner == kSelf) {
            return EDEADLK;
        }
        // Unlock hands off ownership. An unrelated scheduler wake must not
        // admit a second owner, even if it removed us from the wait list.
        while (mutex.owner != kSelf) {
            park(lock, mutex.waiters);
        }
    }
    return 0;
}

int acquire_recursive(__gthread_recursive_mutex_t& mutex, bool try_only) {
    const IrqGuard kIrq;
    Lock           lock(g_gate);
    const int      kResult = acquire(lock, mutex, try_only, true);
    if (kResult == 0) {
        ++mutex.depth;
    }
    return kResult;
}

// GCC passes realtime absolute deadlines to the non-pthread CV ABI. The
// scheduler uses monotonic nanoseconds; translate the remaining interval once.
unsigned long long monotonic_deadline(const timespec& absolute) {
    constexpr auto kSecond = 1'000'000'000ULL;
    if (absolute.tv_sec < 0) {
        return 0;
    }
    const auto kSeconds = static_cast<unsigned long long>(absolute.tv_sec);
    if (kSeconds >= kForever / kSecond) {
        return kForever;
    }
    const auto kTarget = (kSeconds * kSecond) + static_cast<unsigned long long>(absolute.tv_nsec);
    const auto kNow    = cinux::time::RealtimeNanoseconds();
    if (kNow >= kTarget) {
        return 0;
    }
    const auto kBase = cinux::time::MonotonicNanoseconds();
    return kTarget - kNow < kForever - kBase ? kBase + (kTarget - kNow) : kForever;
}

int wait_until(WaitQueue& queue, __gthread_mutex_t& mutex, unsigned long long deadline) {
    const IrqGuard kIrq;
    Lock           lock(g_gate);
    cinux::base::safety::Check(mutex.owner == __gthread_self(), "wait without owning mutex");
    // Releasing the mutex and parking are indivisible with respect to notify.
    mutex.owner        = wake_one(mutex.waiters);
    const auto kResult = deadline == 0 ? ETIMEDOUT : park(lock, queue, deadline);
    acquire(lock, mutex, false, false);
    return kResult;
}

}  // namespace

int __gthread_mutex_lock(__gthread_mutex_t* mutex) {
    const IrqGuard kIrq;
    Lock           lock(g_gate);
    return acquire(lock, *mutex, false, false);
}

int __gthread_mutex_trylock(__gthread_mutex_t* mutex) {
    const IrqGuard kIrq;
    Lock           lock(g_gate);
    return acquire(lock, *mutex, true, false);
}

int __gthread_mutex_unlock(__gthread_mutex_t* mutex) {
    const IrqGuard kIrq;
    const Lock     kLock(g_gate);
    cinux::base::safety::Check(mutex->owner == __gthread_self(), "std::mutex not owned");
    mutex->owner = wake_one(mutex->waiters);
    return 0;
}

int __gthread_mutex_destroy(const __gthread_mutex_t* mutex) {
    return mutex->owner == 0 && mutex->waiters.empty() ? 0 : EBUSY;
}

int __gthread_recursive_mutex_lock(__gthread_recursive_mutex_t* mutex) {
    return acquire_recursive(*mutex, false);
}

int __gthread_recursive_mutex_trylock(__gthread_recursive_mutex_t* mutex) {
    return acquire_recursive(*mutex, true);
}

int __gthread_recursive_mutex_unlock(__gthread_recursive_mutex_t* mutex) {
    const IrqGuard kIrq;
    const Lock     kLock(g_gate);
    cinux::base::safety::Check(mutex->owner == __gthread_self(), "recursive mutex not owned");
    if (--mutex->depth == 0) {
        mutex->owner = wake_one(mutex->waiters);
    }
    return 0;
}

int __gthread_recursive_mutex_destroy(const __gthread_recursive_mutex_t* mutex) {
    return __gthread_mutex_destroy(mutex);
}

int __gthread_cond_destroy(const __gthread_cond_t* cond) {
    return cond->empty() ? 0 : EBUSY;
}

int __gthread_cond_wait(__gthread_cond_t* cond, __gthread_mutex_t* mutex) {
    return wait_until(*cond, *mutex, kForever);
}

int __gthread_cond_timedwait(__gthread_cond_t* cond, __gthread_mutex_t* mutex,
                             const __gthread_time_t* end) {
    return wait_until(*cond, *mutex, monotonic_deadline(*end));
}

int __gthread_cond_signal(__gthread_cond_t* cond) {
    const IrqGuard kIrq;
    const Lock     kLock(g_gate);
    wake_one(*cond);
    return 0;
}

int __gthread_cond_broadcast(__gthread_cond_t* cond) {
    const IrqGuard kIrq;
    const Lock     kLock(g_gate);
    while (!cond->empty()) {
        wake_one(*cond);
    }
    return 0;
}

// NOLINTBEGIN(bugprone-std-namespace-modification) libstdc++ condition/sleep ABI
std::condition_variable::condition_variable() noexcept  = default;
std::condition_variable::~condition_variable() noexcept = default;
void std::condition_variable::notify_one() noexcept {
    _M_cond.notify_one();
}
void std::condition_variable::notify_all() noexcept {
    _M_cond.notify_all();
}
void std::condition_variable::wait(unique_lock<mutex>& lock) {
    cinux::base::safety::Check(lock.owns_lock(), "condition_variable requires lock");
    _M_cond.wait(*lock.mutex());
}

namespace std::this_thread {
// GCC sleep_for hook
// NOLINTNEXTLINE(bugprone-reserved-identifier,misc-use-internal-linkage,readability-identifier-naming)
void __sleep_for(chrono::seconds seconds, chrono::nanoseconds fraction) {
    const auto     kStart    = cinux::time::MonotonicNanoseconds();
    const auto     kSeconds  = static_cast<unsigned long long>(seconds.count());
    const auto     kFraction = static_cast<unsigned long long>(fraction.count());
    constexpr auto kSecond   = 1'000'000'000ULL;
    const auto     kDeadline = kSeconds < (kForever - kStart - kFraction) / kSecond
                                   ? kStart + (kSeconds * kSecond) + kFraction
                                   : kForever - 1;
    auto&          scheduler = Scheduler::self();
    auto* const    kTask     = scheduler.current();
    cinux::base::safety::Check(kTask != nullptr, "sleep outside a task");
    cinux::base::safety::Check(cinux::arch::per_cpu::PerCpu::self().no_reschedule_depth == 0,
                               "sleep with scheduling disabled");
    while (cinux::time::MonotonicNanoseconds() < kDeadline) {
        const IrqGuard kIrq;
        scheduler.prepare_to_wait();
        scheduler.arm_timed_park(*kTask, kDeadline);
        scheduler.schedule_blocked();
        scheduler.cancel_timed_park(*kTask);
        kTask->timed_park_fired.store(false, memory_order_release);
    }
}
}  // namespace std::this_thread

#if _GLIBCXX_RELEASE >= 16
// GCC 16 moved the generic <atomic> wait pool out of the headers. Snapshot
// the bucket generation *before* libstdc++ reloads the user's object. A
// notify between that load and park then makes the comparison fail.
namespace {
struct AtomicWaitBucket {
    unsigned long long epoch{};
    WaitQueue          sleepers;
};
constinit std::array<AtomicWaitBucket, 32> g_pool{};

AtomicWaitBucket& bucket_for(const void* address) {
    return g_pool[(reinterpret_cast<std::uintptr_t>(address) >> 2U) % g_pool.size()];
}
}  // namespace

namespace std::__detail {
bool __wait_args::_M_setup_proxy_wait(const void* addr) {
    const IrqGuard kIrq;
    const Lock     kLock(g_gate);
    if (addr != nullptr) {
        _M_wait_state = &bucket_for(addr);
    }
    const auto& bucket = *static_cast<AtomicWaitBucket*>(_M_wait_state);
    _M_obj             = &bucket.epoch;
    _M_obj_size        = sizeof(bucket.epoch);
    _M_old             = bucket.epoch;
    return true;
}

namespace {
__wait_result_type wait_on_bucket(const __wait_args_base& args, unsigned long long deadline) {
    const IrqGuard kIrq;
    Lock           lock(g_gate);
    auto&          bucket = *static_cast<AtomicWaitBucket*>(args._M_wait_state);
    if (bucket.epoch != args._M_old) {
        return {bucket.epoch, 1, 0, 0};
    }
    // A zero-duration semaphore probe sets spin_only. It must never park,
    // even on a uniprocessor with no other runnable task to release it.
    const bool kExpired = (args & __wait_flags::__spin_only) ||
                          (deadline != kForever && cinux::time::MonotonicNanoseconds() >= deadline);
    const bool kTimeout = kExpired || park(lock, bucket.sleepers, deadline) == ETIMEDOUT;
    return {bucket.epoch, 1, static_cast<unsigned char>(kTimeout), 0};
}
}  // namespace

// NOLINTNEXTLINE(misc-const-correctness) GCC wait ABI takes mutable arguments
__wait_result_type __wait_impl(const void* /*addr*/, __wait_args_base& args) {
    return wait_on_bucket(args, kForever);
}

// GCC 16 ABI version zero supplies an absolute steady-clock deadline.
// NOLINTNEXTLINE(misc-const-correctness) GCC wait ABI takes mutable arguments
__wait_result_type __wait_until_impl(const void* /*addr*/, __wait_args_base& args,
                                     const chrono::nanoseconds& timeout) {
    return wait_on_bucket(
        args, timeout.count() > 0 ? static_cast<unsigned long long>(timeout.count()) : 0);
}

void __notify_impl(const void* addr, bool /*all*/, const __wait_args_base& /*args*/) {
    const IrqGuard kIrq;
    const Lock     kLock(g_gate);
    auto&          bucket = bucket_for(addr);
    ++bucket.epoch;
    // Distinct addresses can share a bucket. Wake every candidate even for
    // notify_one; libstdc++ checks the actual object before returning.
    while (!bucket.sleepers.empty()) {
        wake_one(bucket.sleepers);
    }
}
}  // namespace std::__detail
#endif
// NOLINTEND(bugprone-std-namespace-modification)

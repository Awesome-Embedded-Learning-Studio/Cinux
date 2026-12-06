/**
 * @file    sync.hpp
 * @brief   The lock family: one spin, two sleeps.
 *
 * Spinlock is the fast lane — interrupts off, a test-and-set and a
 * pause — and everything else rides on it: Mutex and Semaphore guard
 * their metadata with it for the blink of a queue update, release
 * before sleeping, and park on an intrusive wait list. The blocking
 * pair is the scheduler's block_current/unblock; ownership transfers
 * to the woken waiter before the wake, so a Mutex holder resumes
 * already holding and never re-races. Observable by design, per the
 * station's rule: a spinlock records its holder, unlock verifies the
 * same hand lets go, lock refuses re-entry on one core, and sleeping
 * with a spinlock held stops the machine loudly instead of deadlocking
 * it quietly.
 *
 * @author  Charliechen114514
 * @date    2026-10-07
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_proc
 * @copyright Copyright (c) 2026
 */

#pragma once

#include <atomic>
#include <type_traits>

#include "cinux/container/self_list.hpp"
#include "cinux/scoped_guard.hpp"
#include "kernel/arch/per_cpu_config.hpp"
#include "kernel/proc/checks_config.hpp"
#include "kernel/proc/lockdep.hpp"
#include "kernel/proc/spinlock.hpp"
#include "kernel/proc/task.hpp"

namespace cinux::proc {

/**
 * @brief         Blocking mutual exclusion over a wait list.
 * @note          Ownership transfer on wake: unlock hands the lock to
 *                the head waiter and wakes it, so the woken task
 *                resumes holding and nobody re-races for the flag.
 * @since         0.1.0
 * @ingroup       kernel_proc
 */
class Mutex {
public:
    /**
     * @brief     Acquire; parks on the wait list when contended.
     * @since     0.1.0
     * @ingroup   kernel_proc
     */
    void lock();

    /**
     * @brief     Release to the next waiter, or to nobody.
     * @since     0.1.0
     * @ingroup   kernel_proc
     */
    void unlock();

    /**
     * @brief     RAII pair for lock/unlock.
     * @return    Guard holding the mutex for its scope.
     * @since     0.1.0
     * @ingroup   kernel_proc
     */
    [[nodiscard]] MutexGuard guard();

    /**
     * @brief Release the idle mutex's lock identity before storage reuse.
     * @since 0.8.0
     * @ingroup kernel_proc
     */
    void retire();

private:
    Spinlock                                                      spin_;
    Task*                                                         owner_ = nullptr;
    cinux::base::container::SelfList<Task, &Task::sync_wait_link> waiters_;
};

/**
 * @brief         Counting semaphore: waiters sleep, posts wake.
 * @note          Classic counting shape: wait consumes a unit or
 *                parks; post wakes the head waiter (unit transfers,
 *                no count bounce) or banks a unit for the future.
 * @since         0.1.0
 * @ingroup       kernel_proc
 */
class Semaphore {
public:
    constexpr Semaphore() = default;

    /**
     * @brief         Start the count here.
     * @param[in]     initial   Units available before anyone waits.
     * @since         0.1.0
     * @ingroup       kernel_proc
     */
    explicit Semaphore(long long initial);

    /**
     * @brief Forget this semaphore's lock after all users have left.
     * @since 0.3.0
     * @ingroup kernel_proc
     */
    void retire();

    /**
     * @brief     Consume a unit, or park until one arrives.
     * @since     0.1.0
     * @ingroup   kernel_proc
     */
    void wait();

    /**
     * @brief Consumes an available unit without parking.
     * @return True when one unit was acquired.
     * @since 0.8.0
     * @ingroup kernel_proc
     */
    bool try_wait();


    /**
     * @brief     Wake the head waiter or bank a unit.
     * @since     0.1.0
     * @ingroup   kernel_proc
     */
    void post();

private:
    Spinlock                                                      spin_;
    long long                                                     count_ = 0;
    cinux::base::container::SelfList<Task, &Task::sync_wait_link> waiters_;
};

/**
 * @brief         One request's completion: a one-shot state, no tokens.
 * @note          finish() moves Pending to a terminal state exactly
 *                once — later calls change nothing — so an unexpected
 *                extra event cannot make the next waiter leave early
 *                the way a surplus semaphore token could. wait() parks
 *                a task until the terminal state; earlier contexts read
 *                finished() and success() instead of waiting.
 * @since         0.1.0
 * @ingroup       kernel_proc
 */
class Completion {
public:
    constexpr Completion() = default;

    /**
     * @brief     Moves the state to its terminal form, once.
     * @param[in] success   The verdict to publish.
     * @return    True when this call made the transition.
     * @since     0.1.0
     * @ingroup   kernel_proc
     */
    bool finish(bool success);

    /**
     * @brief     Parks the current task until a terminal state.
     * @return    The published verdict.
     * @note      Task contexts only; a stocked state returns without
     *            parking.
     * @since     0.1.0
     * @ingroup   kernel_proc
     */
    bool wait();

    /// @brief Whether a terminal state arrived; safe from any context.
    [[nodiscard]] bool finished() const;

    /// @brief The published verdict; read after finished() turns true.
    [[nodiscard]] bool success() const;

    /**
     * @brief Releases the completed rendezvous's lock identity.
     * @since 0.8.0
     * @ingroup kernel_proc
     */
    void retire();

    /**
     * @brief     Returns a terminal completion to Pending.
     * @note      For request pools that recycle slots: a still-pending
     *            completion stays pending, a terminal one returns to
     *                    pending, and any parked waiter refuses the
     *                    call loudly.
     * @since     0.1.0
     * @ingroup   kernel_proc
     */
    void rearm();

private:
    enum class State : unsigned char {
        kPending,
        kSuccess,
        kFailed,
    };

    mutable Spinlock                                              spin_;
    State                                                         state_ = State::kPending;
    cinux::base::container::SelfList<Task, &Task::sync_wait_link> waiters_;
};

}  // namespace cinux::proc

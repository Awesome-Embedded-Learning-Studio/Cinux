/** @file spinlock.hpp
 * @brief Named, ledger-tracked spin locks without task-definition dependencies.
 * @ingroup kernel_proc
 */
#pragma once
#include <atomic>
#include <type_traits>

#include "cinux/scoped_guard.hpp"
#include "kernel/arch/per_cpu_config.hpp"
#include "kernel/proc/checks_config.hpp"
#include "kernel/proc/lockdep.hpp"
namespace cinux::proc {
class Task;
class Spinlock;
class Mutex;
class Semaphore;

/**
 * @brief         The registry of live spinlock scopes on this core.
 * @note          A small instance class, not loose functions, so a
 *                test world can feed its own ledger to a lock and
 *                stay invisible to the scheduler's sleep check,
 *                which consults the shared default. depth() naming
 *                zero is the "safe to park" answer.
 * @since         0.1.0
 * @ingroup       kernel_proc
 */
class SpinLedger {
public:
    /**
     * @brief     Record one more live spinlock scope.
     * @since     0.1.0
     * @ingroup   kernel_proc
     */
    void note_acquire(const void* lock);

    /**
     * @brief     Record one spinlock scope dropped.
     * @since     0.1.0
     * @ingroup   kernel_proc
     */
    void note_release(const void* lock);

    /**
     * @brief     Live spinlock scopes right now.
     * @return    Nesting depth; zero means nothing is held.
     * @since     0.1.0
     * @ingroup   kernel_proc
     */
    [[nodiscard]] unsigned int depth() const;

    /**
     * @brief     Register the human name of a lock on this ledger.
     * @since     0.4.0
     * @ingroup   kernel_proc
     */
    void name_lock(const void* lock, const char* label);

    /**
     * @brief     Walk this ledger's held chain for the dump face.
     * @since     0.4.0
     * @ingroup   kernel_proc
     */
    void dump_held();

    /**
     * @brief   Drop the identity of an unheld lock before storage reuse.
     * @since   0.1.0
     * @ingroup kernel_proc
     */
    void forget(const void* lock);

private:
    /// Mirrors the LockOrder faces the ledger forwards to, as no-ops,
    /// so the forwarding code compiles unchanged in dump-free builds.
    struct InactiveOrder {
        void name_lock(const void* /*lock*/, const char* /*label*/) {}
        void dump_held() {}
    };
    using Order = std::conditional_t<kLockdepEnabled, LockOrder, InactiveOrder>;
    unsigned int                depth_[arch::per_cpu::kMaxCpus] = {};
    [[no_unique_address]] Order order_{};
};

/**
 * @brief         The shared ledger the kernel's locks run on.
 * @return        Reference to the one default instance.
 * @note          Locks default to this one; the scheduler's
 *                sleep-permission check reads it. Test-made ledgers ride
 *                their own instances and never disturb the check.
 * @since         0.1.0
 * @ingroup       kernel_proc
 */
SpinLedger& DefaultSpinLedger();

/**
 * @brief         RAII scope over one Spinlock.
 * @note          The shell is the shared ScopedGuard; this station
 *                only supplies the enter/exit pair, so lock discipline
 *                is spelled once for the whole kernel.
 * @since         0.1.0
 * @ingroup       kernel_proc
 */
struct SpinLockPolicy {
    /// The lock the guard holds.
    struct State {
        Spinlock& lock;  ///< What enter acquires and exit releases.
    };
    static void enter(State& state);
    static void exit(State& state);
};

/// Scoped spinlock hold; releases, restoring interrupts, on scope exit.
using SpinGuard = cinux::base::ScopedGuard<SpinLockPolicy>;

/**
 * @brief         RAII scope over one Mutex.
 * @since         0.1.0
 * @ingroup       kernel_proc
 */
struct MutexLockPolicy {
    /// The mutex the guard holds.
    struct State {
        Mutex& mutex;  ///< What enter locks and exit unlocks.
    };
    static void enter(State& state);
    static void exit(State& state);
};

/// Scoped mutex hold; wakes the next waiter on scope exit.
using MutexGuard = cinux::base::ScopedGuard<MutexLockPolicy>;

/**
 * @brief         Interrupt-blocking mutual exclusion, the fast lane.
 * @note          Saving IF on the way in and restoring on the way out
 *                is part of the deal: on one core, holding this means
 *                nobody else runs and nothing interrupts, which is
 *                what short metadata stretches want. Re-entry is a
 *                Check failure (it would spin on a flag already set
 *                with interrupts off), unlock by a stranger likewise.
 * @since         0.1.0
 * @ingroup       kernel_proc
 */
class Spinlock {
public:
    /**
     * @brief         Bind this lock to a ledger.
     * @param[in,out] ledger   Which registry counts this lock's
     *                        scopes; defaults to the shared one.
     * @since         0.1.0
     * @ingroup       kernel_proc
     */
    constexpr explicit Spinlock(SpinLedger* ledger = nullptr, const char* name = nullptr)
        : ledger_(ledger), name_(name) {}

    /**
     * @brief   Forget a temporary lock before its address is reused.
     * @note    Requires no holder; permanent locks need no retirement.
     * @since   0.1.0
     * @ingroup kernel_proc
     */
    void retire();

    /**
     * @brief     Take the lock; interrupts off until unlock.
     * @since     0.1.0
     * @ingroup   kernel_proc
     */
    void lock();

    /**
     * @brief     Give the lock back; interrupts return to the state
     *            lock found.
     * @since     0.1.0
     * @ingroup   kernel_proc
     */
    void unlock();

    /**
     * @brief     RAII pair for lock/unlock.
     * @return    Guard holding the lock for its scope.
     * @since     0.1.0
     * @ingroup   kernel_proc
     */
    [[nodiscard]] SpinGuard guard();

    /**
     * @brief     Who holds this lock, for dumps and death reports.
     * @return    Holder task name, or "irq/main" outside tasks.
     * @since     0.1.0
     * @ingroup   kernel_proc
     */
    [[nodiscard]] const char* holder_name() const;

    /**
     * @brief     Give the lock its name in the ledger's registry.
     * @param[in] label   Caller-owned storage outliving the lock.
     * @note      Call once, before the first acquisition; the label is
     *            what the held-chain dump prints for this lock.
     * @since     0.4.0
     * @ingroup   kernel_proc
     */
    void set_name(const char* label);

private:
    friend class SpinGuardImpl;

    std::atomic_flag   held_;
    std::atomic<int>   owner_cpu_{-1};
    unsigned long long irq_state_ = 0;
    Task*              holder_    = nullptr;
    SpinLedger*        ledger_    = nullptr;
    const char*        name_      = nullptr;
};


}

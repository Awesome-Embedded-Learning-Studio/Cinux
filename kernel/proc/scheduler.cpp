#include "kernel/proc/scheduler.hpp"

#include <atomic>
#include <utility>

#include "cinux/assert.hpp"
#include "cinux/memory.hpp"
#include "cinux/result.hpp"
#include "kernel/arch/irq_guard.hpp"
#include "kernel/arch/per_cpu.hpp"
#include "kernel/arch/smp_control.hpp"
#include "kernel/proc/futex.hpp"
#include "kernel/proc/sched_class.hpp"
#include "kernel/proc/signals.hpp"
#include "kernel/proc/sync.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/proc/task_snapshot.hpp"
#include "kernel/syscall/signal.hpp"

namespace cinux::proc {

namespace {

/// Show the held lock names before the scheduling invariant stops the kernel.
void check_may_park() {
    auto& ledger = DefaultSpinLedger();
    if (ledger.depth() != 0) {
        ledger.dump_held();
    }
    base::safety::Check(ledger.depth() == 0, "task parked while holding a spinlock");
}

/// Whether the retired list already holds this image.
/// @note  A zombie is retired once by its exit and again by the walk
///        that reparents a dying parent's children. A second push links
///        a node that is already linked, which makes the list cyclic
///        and the reaper spins on it with interrupts masked: the whole
///        port wedges. The walk is capped so a list that is already
///        broken still returns.
template <auto Link>
bool retired_holds(const cinux::base::container::SelfList<cinux::proc::Task, Link>& list,
                   const cinux::proc::Task& item) {
    unsigned long steps = 0;
    for (const cinux::proc::Task* scan = list.head(); scan != nullptr;
         scan = list.after(*scan)) {
        if (scan == &item) {
            return true;
        }
        if (++steps > 4096UL) {
            return true;  // already cyclic: never push into it again
        }
    }
    return false;
}

}  // namespace


namespace {
char state_letter(TaskState state) {
    switch (state) {
    case TaskState::kRunning:
    case TaskState::kReady:
        return 'R';
    case TaskState::kBlocked:
        return 'S';
    case TaskState::kStopped:
        return 'T';
    default:
        return 'Z';
    }
}

/// Arms the group-exit pair on a member: the code word lands first and
/// the pending word publishes it. A reader on the member's own CPU sees
/// the pair without the queue gate, so the release stores pair with the
/// acquiring reads in group_exit_armed(); on the TSO lanes the order
/// falls out of the machine, and on the weakly ordered lanes (armv7)
/// it is the difference between the right exit word and a stale one.
void arm_group_exit(Task& member, long long code) {
    member.group_exit_code.store(code, std::memory_order_release);
    member.group_exit_pending.store(true, std::memory_order_release);
}

/// Reports whether the group-exit pair is armed; seeing true also
/// means seeing the code word that was stored before it.
bool group_exit_armed(const Task& member) {
    return member.group_exit_pending.load(std::memory_order_acquire);
}
}  // namespace

arch::per_cpu::PerCpu& Scheduler::local() {
    return arch::per_cpu::PerCpu::self();
}

void Scheduler::QueuePolicy::enter(State& state) {
    state.irq = arch::SaveAndDisableIrq();
    if (local().queue_depth++ == 0) {
        state.scheduler.queue_lock_.lock();
    }
}

void Scheduler::QueuePolicy::exit(State& state) {
    if (--local().queue_depth == 0) {
        const bool kNotify     = local().notify_pending;
        local().notify_pending = false;
        state.scheduler.queue_lock_.unlock();
        if (kNotify) {
            arch::NotifyRunnable();
        }
    }
    arch::RestoreIrq(state.irq);
}

void Scheduler::NoReschedulePolicy::enter([[maybe_unused]] State& state) {
    ++local().no_reschedule_depth;
}
void Scheduler::NoReschedulePolicy::exit([[maybe_unused]] State& state) {
    --local().no_reschedule_depth;
}

bool Scheduler::sink_ready() const {
    return sink_ != nullptr;
}

void Scheduler::install_class(SchedulingClass& cls) {
    const QueueGuard kGuard(*this);
    for (const SchedulingClass* resident : classes_.view()) {
        if (resident == &cls) {
            return;
        }
    }
    base::safety::Check(classes_.push(&cls), "scheduling class registry full");
}

unsigned int Scheduler::class_count() const {
    const QueueGuard kGuard(*this);
    return classes_.size();
}

SchedulingClass* Scheduler::class_at(unsigned int index) const {
    const QueueGuard kGuard(*this);
    return index < classes_.size() ? classes_.view()[index] : nullptr;
}

bool Scheduler::seat(Task& task, bool runnable, bool initial_process) {
    const QueueGuard kGuard(*this);
    base::safety::Check(sink_ready(), "scheduler has no sink installed");
    base::safety::Check(!classes_.empty(), "no scheduling class installed");
    if (task.sched_class == nullptr) {
        task.sched_class = classes_.view()[0];
    }
    bool registered = false;
    for (const SchedulingClass* resident : classes_.view()) {
        registered = registered || resident == task.sched_class;
    }
    base::safety::Check(registered, "task points at an unregistered class");
    if (initial_process) {
        for (const Task* scan = tasks_.head(); scan != nullptr; scan = tasks_.after(*scan)) {
            base::safety::Check(scan->pid != 1, "initial process already seated");
        }
        task.pid = 1;
        if (next_pid_ == 1) {
            ++next_pid_;
        }
    } else {
        task.pid = next_pid_++;
    }
    task.tgid  = task.pid;
    task.state = TaskState::kBlocked;
    tasks_.push_back(task);
    if (task.parent != nullptr) {
        offspring_.push_back(task);
    }
    if (runnable) {
        if (!task.sched_class->enqueue(task)) {
            // Row full: the newcomer stays blocked and the caller learns
            // through the return; a full row is load, not a halt.
            ++ready_refusals_;
            return false;
        }
        task.state             = TaskState::kReady;
        local().notify_pending = true;
    }
    return true;
}

base::Result<void> Scheduler::launch(Task* worker) {
    if (worker == nullptr) {
        return base::KernelError::kOutOfMemory;
    }
    base::safety::Check(worker->parent == nullptr, "worker cannot be a waitable child");
    {
        // Keep the registry private until enqueue succeeds or rollback ends.
        const QueueGuard kQueue(*this);
        if (seat(*worker)) {
            return {};
        }
        tasks_.remove(*worker);
        worker->state = TaskState::kDead;
    }
    reclaim_(sink_, *worker);
    return base::KernelError::kWouldBlock;
}

unsigned long long Scheduler::ready_refusals() const {
    const QueueGuard kGuard(*this);
    return ready_refusals_;
}

// One-shot notifications (completion, mutex handoff, atomic notify) cannot
// depend on a second notification. Keep the retry bit in the registry, not
// another queue that could outlive a retiring task. Cold path, queue held.
void Scheduler::retry_wakes() {
    deferred_wakes_ = false;
    for (auto* task = tasks_.head(); task != nullptr; task = tasks_.after(*task)) {
        if (!task->wake_pending) {
            continue;
        }
        task->wake_pending = false;
        if (task->state != TaskState::kBlocked || group_exit_armed(*task)) {
            continue;
        }
        if (task->sched_class->enqueue(*task)) {
            task->state            = TaskState::kReady;
            local().notify_pending = true;
        } else {
            task->wake_pending = true;
            deferred_wakes_    = true;
        }
    }
}

Task* Scheduler::pick_next() {
    for (SchedulingClass* cls : classes_.view()) {
        if (Task* next = cls->pick(); next != nullptr) {
            if (deferred_wakes_) {
                retry_wakes();
            }
            return next;
        }
    }
    if (deferred_wakes_) {
        // A withdrawal, rather than a pick, might have emptied the queue.
        retry_wakes();
        for (SchedulingClass* cls : classes_.view()) {
            if (Task* next = cls->pick(); next != nullptr) {
                return next;
            }
        }
    }
    return nullptr;
}

Task* Scheduler::current() const {
    const arch::IrqGuard kGuard;
    return local().current;
}

void Scheduler::set_current(Task* task) {
    local().current = task;
}

unsigned long long Scheduler::offspring_count() const {
    const QueueGuard kGuard(*this);
    return offspring_.size();
}

bool Scheduler::nth_group_leader(unsigned long ordinal, unsigned long long& pid) {
    const QueueGuard kGuard(*this);
    unsigned long    seen = 0;
    for (Task* scan = tasks_.head(); scan != nullptr; scan = tasks_.after(*scan)) {
        if (scan->pid != scan->tgid) {
            continue;
        }
        if (seen++ == ordinal) {
            pid = scan->pid;
            return true;
        }
    }
    return false;
}

bool Scheduler::snapshot_by_pid(unsigned long long pid, TaskSnapshot& into) {
    const QueueGuard kGuard(*this);
    for (Task* scan = tasks_.head(); scan != nullptr; scan = tasks_.after(*scan)) {
        if (scan->pid != pid) {
            continue;
        }
        into            = TaskSnapshot{};
        into.pid        = static_cast<long>(scan->pid);
        into.parent_pid = static_cast<long>(scan->parent == nullptr ? 0 : scan->parent->pid);
        into.pgid       = static_cast<long>(scan->pgid);
        into.sid        = static_cast<long>(scan->sid);
        into.state      = state_letter(scan->state);
        base::CopyBytes(into.name, scan->comm, kTaskNameMax);
        into.name[kTaskNameMax - 1] = '\0';
        return true;
    }
    return false;
}

void Scheduler::yield() {
    const arch::IrqGuard kGuard;
    Task* const          kPrev = current();
    base::safety::Check(kPrev != nullptr, "yield called outside any task");
    bool rotated = false;
    {
        const QueueGuard kQueue(*this);
        if (kPrev->sched_class->enqueue(*kPrev)) {
            kPrev->state = TaskState::kReady;
            rotated      = true;
        } else {
            // Row full: keep running instead of rotating away from a task
            // the row cannot hold; the next slice offers the slot again.
            ++ready_refusals_;
        }
    }
    if (rotated) {
        rotate_from_interrupt();
    }
}

void Scheduler::rotate_from_interrupt() {
    Task* const kPrev = current();
    Task*       next;
    {
        const QueueGuard kQueue(*this);
        next = pick_next();
        base::safety::Check(next != nullptr, "ready classes lost the outgoing task");
        set_current(next);
        next->state = TaskState::kRunning;
    }
    local().slice_ticks = 0;
    if (next == kPrev) {
        return;
    }
    switch_tasks_(sink_, *kPrev, *next);
    reap_pending();
}

void Scheduler::real_timer(Task& task, unsigned long long now_ns, RealTimerValue& timer,
                           bool replace) {
    const QueueGuard kGuard(*this);
    Task*            owner = &task;
    for (Task* scan = tasks_.head(); scan != nullptr; scan = tasks_.after(*scan)) {
        if (scan->pid == task.tgid) {
            owner = scan;
            break;
        }
    }
    unsigned long long old_value = 0;
    if (owner->real_deadline_ns != 0) {
        old_value = owner->real_deadline_ns > now_ns ? owner->real_deadline_ns - now_ns : 1;
    }
    const auto kOldInterval = owner->real_interval_ns;
    if (replace) {
        owner->real_deadline_ns = timer.value_ns == 0 ? 0 : now_ns + timer.value_ns;
        owner->real_interval_ns = timer.interval_ns;
        if (owner->real_deadline_ns != 0 &&
            owner->real_deadline_ns < next_real_deadline_ns_.load(std::memory_order_relaxed)) {
            next_real_deadline_ns_.store(owner->real_deadline_ns, std::memory_order_release);
        }
    }
    timer = {.value_ns = old_value, .interval_ns = kOldInterval};
}

void Scheduler::expire_real_timers(unsigned long long now_ns) {
    const QueueGuard   kGuard(*this);
    unsigned long long next = ~0ULL;
    for (Task* scan = tasks_.head(); scan != nullptr; scan = tasks_.after(*scan)) {
        if (scan->state == TaskState::kDead || scan->state == TaskState::kZombie ||
            scan->real_deadline_ns == 0) {
            continue;
        }
        if (scan->real_deadline_ns <= now_ns) {
            if (scan->real_interval_ns == 0) {
                scan->real_deadline_ns = 0;
            } else {
                const auto kTail       = (now_ns - scan->real_deadline_ns) % scan->real_interval_ns;
                const auto kDelay      = scan->real_interval_ns - kTail;
                scan->real_deadline_ns = kDelay > ~0ULL - now_ns ? 0 : now_ns + kDelay;
            }
            const auto kGate = scan->signals->gate.guard();
            if (scan->signals->actions[syscall::kSigAlrm - 1].handler != syscall::kSignalIgnore) {
                if (!scan->signals->pending.has(syscall::SigSet{1ULL << (syscall::kSigAlrm - 1)})) {
                    scan->signals->details[syscall::kSigAlrm - 1] = PendingSignal{.code = 128};
                }
                scan->signals->pending =
                    scan->signals->pending |
                    syscall::SigSet{1ULL << static_cast<unsigned>(syscall::kSigAlrm - 1)};
            }
        }
        if (scan->real_deadline_ns != 0 && scan->real_deadline_ns < next) {
            next = scan->real_deadline_ns;
        }
    }
    next_real_deadline_ns_.store(next, std::memory_order_release);
}

void Scheduler::on_timer_tick(unsigned long long now_ns) {
    if (now_ns >= next_real_deadline_ns_.load(std::memory_order_acquire)) {
        expire_real_timers(now_ns);
    }
    if (now_ns >= next_park_deadline_ns_.load(std::memory_order_acquire)) {
        expire_timed_parks(now_ns);
    }
    if (current() != nullptr) {
        current()->cpu_ticks.fetch_add(1, std::memory_order_relaxed);
    }
    if (current() == nullptr || !preemption_.load(std::memory_order_acquire)) {
        return;
    }
    if (current()->sched_class->wants_rotate(++local().slice_ticks)) {
        local().slice_ticks = 0;
        local().rotate_due  = true;
    }
}

void Scheduler::maybe_preempt() {
    if (!local().rotate_due || current() == nullptr ||
        !preemption_.load(std::memory_order_acquire) || local().preempt_depth != 0 ||
        DefaultSpinLedger().depth() != 0 || local().queue_depth != 0) {
        return;
    }
    const arch::IrqGuard kGuard;
    local().rotate_due = false;
    bool rotated       = false;
    {
        const QueueGuard kQueue(*this);
        Task* const      kSelf = current();
        if (kSelf->sched_class->enqueue(*kSelf)) {
            kSelf->state = TaskState::kReady;
            rotated      = true;
        } else {
            // Row full: the current task keeps the CPU rather than
            // switching away from a task no row will hold; the next
            // tick retries once a pick frees a slot.
            ++ready_refusals_;
        }
    }
    if (rotated) {
        rotate_from_interrupt();
    }
}

void Scheduler::set_preemption(bool enabled) {
    const arch::IrqGuard kGuard;
    preemption_.store(enabled, std::memory_order_release);
    local().slice_ticks = 0;
    local().rotate_due  = false;
}

void Scheduler::preempt_disable() {
    const arch::IrqGuard kGuard;
    ++local().preempt_depth;
}

void Scheduler::preempt_enable() {
    const arch::IrqGuard kGuard;
    base::safety::Check(local().preempt_depth != 0, "preempt guard underflow");
    --local().preempt_depth;
}

void Scheduler::exit_current(long long code) {
    const arch::IrqGuard kGuard;
    Task* const          kPrev = current();
    base::safety::Check(kPrev != nullptr, "exit called outside any task");
    if (kPrev->vfork_done != nullptr) {
        auto* const kDone = kPrev->vfork_done;
        kPrev->vfork_done = nullptr;
        kDone->finish(true);
    }
    futex::ReleaseRobustList(*kPrev);
    futex::ClearTidWord(*kPrev);
    kPrev->files.reset();
    reap_pending();
    Task* next;
    {
        const QueueGuard kQueue(*this);
        kPrev->exit_code = code;
        detach_offspring(*kPrev);
        const bool kThreadMember = kPrev->pid != kPrev->tgid;
        if (kPrev->parent != nullptr && !kThreadMember) {
            kPrev->state = TaskState::kZombie;
            SendChildSignal(*kPrev->parent, *kPrev);
            if (waiters_.remove(*kPrev->parent)) {
                unblock(*kPrev->parent);
            }
        } else {
            tasks_.remove(*kPrev);
            if (kPrev->parent != nullptr) {
                offspring_.remove(*kPrev);
            }
            kPrev->state         = TaskState::kDead;
            local().pending_reap = kPrev;
        }
        next = pick_next();
        set_current(next);
        if (next != nullptr) {
            next->state = TaskState::kRunning;
        }
        local().slice_ticks = 0;
    }
    if (next != nullptr) {
        switch_tasks_(sink_, *kPrev, *next);
    } else {
        return_to_main_(sink_, *kPrev);
    }
}

void Scheduler::retire_group_member(Task& member, long long code) {
    Task* const kSelf = current();
    {
        const QueueGuard kQueue(*this);
        if (member.state == TaskState::kDead || member.state == TaskState::kZombie) {
            return;
        }
        if (member.state == TaskState::kRunning && &member != kSelf) {
            // Running on another processor: mark it and let its own
            // syscall return or wake end it. Its files and join word
            // stay untouched while it still executes.
            arm_group_exit(member, code);
            return;
        }
        if (group_exit_armed(member) && member.state != TaskState::kBlocked) {
            // Claimed by exit_group and already on its way out.
            return;
        }
        if (member.state == TaskState::kReady) {
            base::safety::Check(member.sched_class->remove(member), "ready queue lost a group member");
        }
        arm_group_exit(member, code);
        member.exit_code = code;
        detach_offspring(member);
    }
    retire_claimed(member, kSelf);
}

void Scheduler::retire_claimed(Task& member, Task* self) {
    // Side effects run before the member turns zombie: the parent can
    // only reap a zombie, so clearing the join word and dropping the
    // file table here keeps it out of the reap path's reach.
    if (self != nullptr && member.space.get() == self->space.get()) {
        futex::ReleaseRobustList(member);
        futex::ClearTidWord(member);
    } else {
        member.robust_list     = 0;
        member.clear_child_tid = 0;
    }
    member.files.reset();
    bool zombie = false;
    {
        const QueueGuard kQueue(*this);
        Task* const     kParent = member.parent;
        if (member.pid == member.tgid && kParent != nullptr) {
            member.state = TaskState::kZombie;
            zombie       = true;
            SendChildSignal(*kParent, member);
            if (waiters_.remove(*kParent)) {
                unblock(*kParent);
            }
        } else {
            tasks_.remove(member);
            if (kParent != nullptr) {
                offspring_.remove(member);
            }
            member.state = TaskState::kDead;
        }
    }
    if (zombie) {
        return;
    }
    if (std::atomic_ref(member.on_cpu).load(std::memory_order_acquire) == -1) {
        reclaim_(sink_, member);
        return;
    }
    const QueueGuard kQueue(*this);
    if (!retired_holds(retired_, member)) {
        retired_.push_back(member);
    }
}

void Scheduler::exit_group(long long code) {
    const arch::IrqGuard kGuard;
    Task* const          kSelf = current();
    base::safety::Check(kSelf != nullptr, "exit_group called outside any task");
    const unsigned long long kGroup = kSelf->tgid;
    // Claim members while the registry walk holds the queue gate, then
    // retire them outside it. A claimed member is not a zombie yet, so
    // the reap path cannot free it while the pointer is in flight.
    for (;;) {
        Task*    batch[8];
        unsigned taken = 0;
        {
            const QueueGuard kQueue(*this);
            for (Task* scan = tasks_.head(); scan != nullptr && taken < 8;) {
                Task* const kNext = tasks_.after(*scan);
                if (scan == kSelf || scan->tgid != kGroup || group_exit_armed(*scan) ||
                    scan->state == TaskState::kZombie || scan->state == TaskState::kDead) {
                    scan = kNext;
                    continue;
                }
                if (scan->state == TaskState::kRunning || scan->state == TaskState::kBlocked) {
                    // Running elsewhere or parked on someone else's wait
                    // queue: mark only. Its own return or wake retires it.
                    arm_group_exit(*scan, code);
                    // A task parked for a child sits on the scheduler's
                    // own wait list; that one this code may unlink, and
                    // the shared unblock path retires it. Other wait
                    // queues (locks, futex) keep the member until their
                    // owner wakes it.
                    if (scan->state == TaskState::kBlocked && waiters_.remove(*scan)) {
                        batch[taken++] = scan;
                    }
                    scan = kNext;
                    continue;
                }
                if (scan->state == TaskState::kReady) {
                    base::safety::Check(scan->sched_class->remove(*scan),
                                        "ready queue lost a group member");
                }
                arm_group_exit(*scan, code);
                scan->exit_code = code;
                detach_offspring(*scan);
                batch[taken++] = scan;
                scan           = kNext;
            }
        }
        if (taken == 0) {
            break;
        }
        for (unsigned i = 0; i < taken; ++i) {
            Task& member = *batch[i];
            if (member.state == TaskState::kBlocked) {
                // Marked and unlinked from the scheduler's own wait list;
                // the wake path retires it.
                unblock(member);
                continue;
            }
            retire_claimed(member, kSelf);
        }
    }
    exit_current(code);
}

void Scheduler::exit_if_group_pending() {
    Task* const kSelf = current();
    if (kSelf == nullptr || !group_exit_armed(*kSelf)) {
        return;
    }
    // The acquire in group_exit_armed() carried the code word here
    // across the ungated read; take both before lowering the flag.
    const long long kGroupCode = kSelf->group_exit_code.load(std::memory_order_acquire);
    kSelf->group_exit_pending.store(false, std::memory_order_release);
    exit_current(kGroupCode);
}

Task* Scheduler::take_zombie_child(Task& watcher, long long wanted, bool& has_eligible,
                                   unsigned options, bool nowait, ChildReceipt& receipt) {
    has_eligible        = false;
    const bool kAny     = wanted == -1;
    const bool kGrouped = wanted <= 0 && !kAny;
    const auto kGroup   = wanted < -1 ? static_cast<unsigned long long>(-wanted) : watcher.pgid;
    Task*      match    = nullptr;
    for (Task* scan = offspring_.head(); scan != nullptr; scan = offspring_.after(*scan)) {
        if (scan->parent != &watcher || scan->pid != scan->tgid) {
            continue;
        }
        const bool kEligible =
            kAny || (kGrouped ? scan->pgid == kGroup : std::cmp_equal(scan->pid, wanted));
        has_eligible = has_eligible || kEligible;
        if (!kEligible) {
            continue;
        }
        const bool exited    = scan->state == TaskState::kZombie && (options & 4) != 0;
        const bool stopped   = scan->wait_stop_signal != 0 && (options & 2) != 0;
        const bool continued = scan->wait_continued && (options & 8) != 0;
        if (exited || stopped || continued) {
            receipt.pid  = scan->pid;
            receipt.code = exited    ? scan->exit_code
                           : stopped ? (scan->wait_stop_signal << 8) | 0x7f
                                     : 0xffff;
            receipt.cpu_ticks =
                scan->cpu_ticks.load(std::memory_order_relaxed) + scan->children_cpu_ticks;
            receipt.reaped = exited && !nowait;
            if (!nowait) {
                if (exited) {
                    watcher.children_cpu_ticks += receipt.cpu_ticks;
                } else if (stopped) {
                    scan->wait_stop_signal = 0;
                } else {
                    scan->wait_continued = false;
                }
            }
            match = scan;
            break;
        }
    }
    if (match != nullptr && receipt.reaped) {
        offspring_.remove(*match);
        tasks_.remove(*match);
    }
    return match;
}

Task* Scheduler::find_adopter(const Task& dying) {
    for (Task* task = tasks_.head(); task != nullptr; task = tasks_.after(*task)) {
        if (task != &dying && task->pid == 1 && task->space.holds() &&
            task->state != TaskState::kZombie && task->state != TaskState::kDead) {
            return task;
        }
    }
    return nullptr;
}

void Scheduler::detach_offspring(Task& dying) {
    Task* const kAdopter = find_adopter(dying);
    Task*       scan     = offspring_.head();
    while (scan != nullptr) {
        Task* const kNext = offspring_.after(*scan);
        if (scan->parent == &dying) {
            if (kAdopter != nullptr) {
                scan->parent = kAdopter;
                if (scan->state == TaskState::kZombie) {
                    SendChildSignal(*kAdopter, *scan);
                    if (waiters_.remove(*kAdopter)) {
                        unblock(*kAdopter);
                    }
                }
                scan = kNext;
                continue;
            }
            offspring_.remove(*scan);
            scan->parent = nullptr;
            if (scan->state == TaskState::kZombie) {
                tasks_.remove(*scan);
                if (std::atomic_ref(scan->on_cpu).load(std::memory_order_acquire) == -1) {
                    reclaim_(sink_, *scan);
                } else if (!retired_holds(retired_, *scan)) {
                    retired_.push_back(*scan);
                }
            }
        }
        scan = kNext;
    }
}

bool Scheduler::wait_child(long long wanted, bool no_hang, ChildReceipt& receipt, unsigned options,
                           bool nowait) {
    for (;;) {
        const arch::IrqGuard kIrq;
        Task* const          kSelf = current();
        base::safety::Check(kSelf != nullptr, "wait called outside any task");
        Task* match;
        {
            const QueueGuard kQueue(*this);
            bool             has_child = false;
            match = take_zombie_child(*kSelf, wanted, has_child, options, nowait, receipt);
            if (match == nullptr) {
                if (!has_child) {
                    return false;
                }
                if (no_hang) {
                    receipt.pid = 0;
                    return true;
                }
                check_may_park();
                waiters_.push_back(*kSelf);
                kSelf->state = TaskState::kBlocked;
            }
        }
        if (match != nullptr) {
            if (receipt.reaped) {
                reclaim_(sink_, *match);
            }
            return true;
        }
        schedule_blocked();
    }
}

void Scheduler::prepare_to_wait() {
    const QueueGuard kQueue(*this);
    base::safety::Check(current() != nullptr, "block called outside any task");
    current()->state = TaskState::kBlocked;
}

void Scheduler::block_current() {
    const arch::IrqGuard kGuard;
    check_may_park();
    park_current();
}

void Scheduler::park_current() {
    prepare_to_wait();
    schedule_blocked();
}

void Scheduler::schedule_blocked() {
    const arch::IrqGuard kIrq;
    if (local().no_reschedule_depth != 0) {
        return;
    }
    check_may_park();
    Task* const kPrev = current();
    Task*       next;
    {
        const QueueGuard kQueue(*this);
        next = pick_next();
        set_current(next);
        if (next != nullptr) {
            next->state = TaskState::kRunning;
        }
        local().slice_ticks = 0;
    }
    if (next == kPrev) {
        return;
    }
    if (next != nullptr) {
        switch_tasks_(sink_, *kPrev, *next);
        reap_pending();
    } else {
        return_to_main_(sink_, *kPrev);
    }
}

void Scheduler::unblock(Task& task) {
    bool      dying = false;
    long long code  = 0;
    {
        const QueueGuard kGuard(*this);
        if (task.state != TaskState::kBlocked) {
            return;
        }
        if (group_exit_armed(task)) {
            // The group died while this member was parked; the wakeup
            // that pulled it off its wait queue is its exit, not a
            // resume. The retirement itself runs outside this gate: it
            // may wake a joiner through the futex table, and the futex
            // gate is taken before the queue gate on that path.
            code = task.group_exit_code.load(std::memory_order_acquire);
            task.group_exit_pending.store(false, std::memory_order_release);
            dying = true;
        } else if (!task.sched_class->enqueue(task)) {
            task.wake_pending = true;
            deferred_wakes_   = true;
            ++ready_refusals_;
            return;
        } else {
            task.wake_pending      = false;
            task.state             = TaskState::kReady;
            local().notify_pending = true;
            return;
        }
    }
    if (dying) {
        retire_group_member(task, code);
    }
}

void Scheduler::arm_timed_park(Task& task, unsigned long long deadline_ns) {
    const QueueGuard kQueue(*this);
    task.park_deadline_ns = deadline_ns;
    timed_waiters_.push_back(task);
    // Many arms may race the hint; the winner is whichever saw the
    // smaller word, so the loop retries only when it lost to an
    // earlier deadline than its own.
    unsigned long long earliest =
        next_park_deadline_ns_.load(std::memory_order_relaxed);
    while (deadline_ns < earliest &&
           !next_park_deadline_ns_.compare_exchange_weak(
               earliest, deadline_ns, std::memory_order_release)) {
    }
}

void Scheduler::cancel_timed_park(Task& task) {
    const QueueGuard kQueue(*this);
    timed_waiters_.remove(task);
}

void Scheduler::expire_timed_parks(unsigned long long now_ns) {
    unsigned long long earliest = ~0ULL;
    const QueueGuard  kQueue(*this);
    for (Task* scan = timed_waiters_.head(); scan != nullptr;) {
        Task* const kNext = timed_waiters_.after(*scan);
        if (scan->state != TaskState::kBlocked) {
            // A wake won the race; the resume or retire path on the
            // task's own CPU is past this list, so the seat clears here.
            timed_waiters_.remove(*scan);
            scan = kNext;
            continue;
        }
        if (scan->park_deadline_ns > now_ns) {
            if (scan->park_deadline_ns < earliest) {
                earliest = scan->park_deadline_ns;
            }
            scan = kNext;
            continue;
        }
        scan->timed_park_fired.store(true, std::memory_order_release);
        if (!scan->sched_class->enqueue(*scan)) {
            // Row full: the fired task waits for a slot. It keeps its
            // seat and its past deadline, so the next tick retries the
            // enqueue until a pick frees a row. A dropped beat, not a
            // dead machine.
            ++ready_refusals_;
            if (scan->park_deadline_ns < earliest) {
                earliest = scan->park_deadline_ns;
            }
            scan = kNext;
            continue;
        }
        scan->state            = TaskState::kReady;
        local().notify_pending = true;
        timed_waiters_.remove(*scan);
        scan = kNext;
    }
    next_park_deadline_ns_.store(earliest, std::memory_order_release);
}

void Scheduler::stop_current(int signal) {
    const arch::IrqGuard kGuard;
    base::safety::Check(current() != nullptr, "stop called outside any task");
    base::safety::Check(DefaultSpinLedger().depth() == 0, "task stopped while holding a spinlock");
    {
        const QueueGuard kQueue(*this);
        current()->state = TaskState::kStopped;
        current()->wait_stop_signal = signal;
        current()->wait_continued   = false;
        notify_child_state(*current());
    }
    schedule_blocked();
}

void Scheduler::resume(Task& task, bool continued) {
    const QueueGuard kGuard(*this);
    base::safety::Check(task.state == TaskState::kStopped, "resume of a task that is not stopped");
    if (!task.sched_class->enqueue(task)) {
        // Same terms as unblock: a full row defers the resume, the task
        // stays stopped and consistent, and the refusal is counted.
        ++ready_refusals_;
        return;
    }
    task.state             = TaskState::kReady;
    task.wait_stop_signal  = 0;
    task.wait_continued    = continued;
    notify_child_state(task);
    local().notify_pending = true;
}

void Scheduler::notify_child_state(Task& task) {
    if (task.parent != nullptr && task.pid == task.tgid) {
        SendChildSignal(*task.parent, task);
        if (waiters_.remove(*task.parent)) {
            unblock(*task.parent);
        }
    }
}

bool Scheduler::withdraw(Task& task, int signal) {
    const QueueGuard kGuard(*this);
    if (task.state != TaskState::kReady) {
        return false;
    }
    base::safety::Check(task.sched_class->remove(task),
                        "ready queue lost a task the stop signal named");
    task.state = TaskState::kStopped;
    task.wait_stop_signal = signal;
    task.wait_continued   = false;
    notify_child_state(task);
    return true;
}

void Scheduler::run_until_done() {
    const arch::IrqGuard kGuard;
    base::safety::Check(current() == nullptr, "run_until_done called from a task");
    base::safety::Check(sink_ready(), "scheduler has no sink installed");
    for (;;) {
        Task* next;
        {
            const QueueGuard kQueue(*this);
            next = pick_next();
            if (next == nullptr) {
                return;
            }
            set_current(next);
            next->state         = TaskState::kRunning;
            local().slice_ticks = 0;
        }
        enter_from_main_(sink_, *next);
        reap_pending();
    }
}

void Scheduler::reap_pending() {
    Task* const kDead = local().pending_reap;
    if (kDead != nullptr && std::atomic_ref(kDead->on_cpu).load(std::memory_order_acquire) == -1) {
        local().pending_reap = nullptr;
        reclaim_(sink_, *kDead);
    }
    for (;;) {
        Task* ready = nullptr;
        {
            const QueueGuard kQueue(*this);
            unsigned long steps = 0;
            for (Task* scan = retired_.head(); scan != nullptr;
                 scan = retired_.after(*scan)) {
                if (++steps > 4096UL) {
                    break;  // a cyclic list must not spin here
                }
                if (std::atomic_ref(scan->on_cpu).load(std::memory_order_acquire) == -1) {
                    ready = scan;
                    break;
                }
            }
            if (ready != nullptr) {
                retired_.remove(*ready);
            }
        }
        if (ready == nullptr) {
            return;
        }
        reclaim_(sink_, *ready);
    }
}

}  // namespace cinux::proc

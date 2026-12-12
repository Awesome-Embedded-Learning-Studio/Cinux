#include "kernel/proc/signals.hpp"

#include "kernel/arch/signal_delivery.hpp"
#include "kernel/arch/irq_guard.hpp"
#include "kernel/arch/page.hpp"
#include "kernel/mm/layout.hpp"
#include "kernel/mm/vma.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/syscall/signal.hpp"
#include "kernel/syscall/syscall.hpp"

namespace cinux::proc {

cinux::base::Shared<SignalState> CloneSignalState(const SignalState& source) {
    cinux::base::Shared<SignalState> copy = cinux::base::MakeShared<SignalState>();
    if (!copy.holds()) {
        return copy;
    }
    for (unsigned long slot = 0; slot < cinux::syscall::kSignalCount; ++slot) {
        copy->actions[slot] = source.actions[slot];
    }
    copy->blocked = source.blocked;
    return copy;
}


namespace {

using cinux::syscall::SigAction;
using cinux::syscall::SigSet;
using cinux::syscall::SyscallFrame;
using cinux::syscall::kSignalCount;
using cinux::syscall::kSignalDefault;
using cinux::syscall::kSignalIgnore;

/// The set bit naming one signal number, 1-based.
constexpr SigSet bit_for(int number) {
    return SigSet{1ULL << static_cast<unsigned>(number - 1)};
}

/// The mask a delivered handler runs under: the action's own mask,
/// plus the delivered signal itself unless it asked to stay open.
void apply_handler_mask(Task& self, const SigAction& action, int number) {
    self.signals->blocked = syscall::MaskableSignals(self.signals->blocked | action.mask);
    if ((action.flags & syscall::kSaNodefer) == 0) {
        self.signals->blocked = self.signals->blocked | bit_for(number);
    }
}

/**
 * @brief         The lowest unblocked pending signal, zero when none.
 * @param[in]     state   The task's signal world.
 * @return        The signal number, or 0.
 * @since         0.1.0
 * @ingroup       kernel_proc
 */
int lowest_runnable(const SignalState& state) {
    const SigSet kWant = state.pending & ~state.blocked;
    for (int number = 1; number <= kSignalCount; ++number) {
        if (kWant.has(bit_for(number))) {
            return number;
        }
    }
    return 0;
}

/// The four signals whose default disposition is a halt; a continue
/// sweeping these off the pending set is what makes "continue" mean
/// continue rather than "resume into the stop that preceded it".
SigSet stop_class_mask() {
    return bit_for(cinux::syscall::kSigStop) | bit_for(cinux::syscall::kSigTstp) |
           bit_for(cinux::syscall::kSigTtin) | bit_for(cinux::syscall::kSigTtou);
}

/**
 * @brief         Exit the current task killed by an unhandled signal.
 * @param[in]     number   The signal that decided it.
 * @note          The signal number rides out raw as the exit word, so
 *                the parent's wait reads a signal death, not a code.
 *                Only the host test sinks ever see this return.
 * @since         0.1.0
 * @ingroup       kernel_proc
 */
void die_by_signal(int number) {
    Scheduler::self().exit_current(static_cast<long long>(number));
}

bool frame_handler_entry(const Task& self, SyscallFrame& frame, int number, const SigAction& act,
                         SigSet blocked_before, const PendingSignal& details) {
    const bool already_alternate = OnSignalStack(self, frame.user_rsp);
    const bool switch_stack = (act.flags & syscall::kSaOnstack) != 0 &&
                              self.signal_stack.size != 0 && !already_alternate;
    return arch::BuildSignalFrame(frame, {
        .task = self, .number = number, .action = act, .blocked_before = blocked_before,
        .details = details,
        .top = switch_stack ? self.signal_stack.pointer + self.signal_stack.size : frame.user_rsp,
        .already_alternate = already_alternate,
    });
}

}  // namespace

bool OnSignalStack(const Task& task, unsigned long long rsp) {
    return task.signal_stack.size != 0 && rsp >= task.signal_stack.pointer &&
           rsp - task.signal_stack.pointer < task.signal_stack.size;
}

bool SignalStackContains(const Task& task, unsigned long long start, unsigned long long bytes) {
    if (bytes == 0 || start + bytes < start || !task.vmas.holds()) {
        return false;
    }
    return task.vmas->stack_contains(start, bytes) ||
           (OnSignalStack(task, start) && OnSignalStack(task, start + bytes - 1));
}

bool SignalCatchable(int number) {
    return number >= 1 && number <= kSignalCount && number != cinux::syscall::kSigKill &&
           number != cinux::syscall::kSigStop;
}

bool SignalBlockable(int number) {
    return number >= 1 && number <= kSignalCount && number != cinux::syscall::kSigKill &&
           number != cinux::syscall::kSigStop;
}

SignalDisposition DefaultDisposition(int number) {
    switch (number) {
    case cinux::syscall::kSigChld:
    case cinux::syscall::kSigUsr1:
    case cinux::syscall::kSigUsr2:
    case cinux::syscall::kSigWinch:
        return SignalDisposition::kIgnore;
    case cinux::syscall::kSigCont:
        return SignalDisposition::kContinue;
    case cinux::syscall::kSigStop:
    case cinux::syscall::kSigTstp:
    case cinux::syscall::kSigTtin:
    case cinux::syscall::kSigTtou:
        return SignalDisposition::kStop;
    default:
        return SignalDisposition::kTerminate;
    }
}

void SignalState::reset() {
    const arch::IrqGuard kIrq;
    const auto           kGate = gate.guard();
    for (SigAction& act : actions) {
        act = SigAction{};
    }
    blocked              = {};
    pending              = {};
    wait_restore         = {};
    wait_restore_pending = false;
}

void SendToGroup(unsigned long long pgid, int number) {
    Scheduler::self().for_each_task([&](Task& scan) {
        if (scan.pgid == pgid) {
            static_cast<void>(SendSignal(scan, number));
        }
    });
}

bool HasPendingSignal(const Task& task) {
    const arch::IrqGuard kIrq;
    const auto           kGate = task.signals->gate.guard();
    const SigSet runnable = task.signals->pending & ~task.signals->blocked;
    for (int number = 1; number <= kSignalCount; ++number) {
        if (!runnable.has(bit_for(number))) {
            continue;
        }
        const auto handler = task.signals->actions[number - 1].handler;
        if (handler == kSignalIgnore) {
            continue;
        }
        if (handler == kSignalDefault) {
            const auto disposition = DefaultDisposition(number);
            if (disposition == SignalDisposition::kIgnore ||
                disposition == SignalDisposition::kContinue) {
                continue;
            }
        }
        return true;
    }
    return false;
}

bool SendSignal(Task& target, int number, const PendingSignal* supplied) {
    if (number < 1 || number > kSignalCount) {
        return false;
    }
    if (target.state == TaskState::kZombie || target.state == TaskState::kDead) {
        return true;
    }
    SigAction action{};
    {
        const arch::IrqGuard kIrq;
        const auto           kGate = target.signals->gate.guard();
        action                     = target.signals->actions[number - 1];
        if (action.handler == kSignalIgnore) {
            return true;
        }
        if (number == cinux::syscall::kSigCont) {
            target.signals->pending = target.signals->pending & ~stop_class_mask();
        }
        if (!target.signals->pending.has(bit_for(number))) {
            const Task* sender = Scheduler::self().current();
            target.signals->details[number - 1] =
                supplied != nullptr
                    ? *supplied
                    : PendingSignal{
                          .code = 0,
                          .pid  = sender != nullptr ? static_cast<unsigned int>(sender->tgid) : 0,
                          .uid  = sender != nullptr ? sender->uid : 0};
        }
        target.signals->pending = target.signals->pending | bit_for(number);
    }
    if (target.state == TaskState::kStopped &&
        (number == cinux::syscall::kSigCont || number == cinux::syscall::kSigKill)) {
        Scheduler::self().resume(target, number == cinux::syscall::kSigCont);
        return true;
    }
    const bool kStopsNow =
        action.handler == kSignalDefault && DefaultDisposition(number) == SignalDisposition::kStop;
    if (target.state == TaskState::kReady && kStopsNow) {
        Scheduler::self().withdraw(target, number);
    }
    return true;
}

void SendChildSignal(Task& parent, const Task& child) {
    const bool          stopped      = child.state == TaskState::kStopped;
    const bool          continued    = child.state == TaskState::kReady && child.wait_continued;
    const auto          death_signal = static_cast<unsigned int>(child.exit_code) & 0x7f;
    const PendingSignal details{.code   = stopped             ? 5
                                          : continued         ? 6
                                          : death_signal == 0 ? 1
                                                              : 2,
                                .pid    = static_cast<unsigned int>(child.tgid),
                                .uid    = child.uid,
                                .status = stopped     ? child.wait_stop_signal
                                          : continued ? syscall::kSigCont
                                          : death_signal == 0
                                              ? static_cast<int>(child.exit_code >> 8)
                                              : static_cast<int>(death_signal)};
    SendSignal(parent, syscall::kSigChld, &details);
}

void FinishSignalWait(Task& task, SigSet restore) {
    if (HasPendingSignal(task)) {
        task.signals->wait_restore         = restore;
        task.signals->wait_restore_pending = true;
    } else {
        task.signals->blocked = restore;
    }
}
bool DeliverPendingSignals(SyscallFrame& frame) {
    Task* const kSelf = Scheduler::self().current();
    if (kSelf == nullptr) {
        return false;
    }
    const bool   kRestoreWait = kSelf->signals->wait_restore_pending;
    const SigSet kReturnMask =
        kRestoreWait ? kSelf->signals->wait_restore : kSelf->signals->blocked;
    kSelf->signals->wait_restore_pending = false;
    bool rewrote                         = false;
    for (;;) {
        int       number = 0;
        SigAction action{};
        PendingSignal details{};
        {
            const arch::IrqGuard kIrq;
            const auto           kGate = kSelf->signals->gate.guard();
            number                     = lowest_runnable(*kSelf->signals);
            if (number != 0) {
                details                 = kSelf->signals->details[number - 1];
                action                  = kSelf->signals->actions[number - 1];
                kSelf->signals->pending = kSelf->signals->pending & ~bit_for(number);
                if ((action.flags & cinux::syscall::kSaResethand) != 0) {
                    kSelf->signals->actions[number - 1] = SigAction{};
                }
            }
        }
        const int kNumber = number;
        if (kNumber == 0) {
            break;
        }
        if (action.handler == kSignalIgnore) {
            continue;
        }
        if (action.handler == kSignalDefault) {
            if (DefaultDisposition(kNumber) == SignalDisposition::kTerminate) {
                die_by_signal(kNumber);
                break;
            }
            if (DefaultDisposition(kNumber) == SignalDisposition::kStop) {
                Scheduler::self().stop_current(kNumber);
                break;
            }
            continue;
        }
        if (frame_handler_entry(*kSelf, frame, kNumber, action, kReturnMask, details)) {
            apply_handler_mask(*kSelf, action, kNumber);
            rewrote = true;
        } else {
            die_by_signal(cinux::syscall::kSigSegv);
        }
        break;
    }
    if (!rewrote) {
        kSelf->signals->blocked = kReturnMask;
    }
    return rewrote;
}

unsigned long SignalTrampolineAddress() {
    return mm::kUserMmapTop + cinux::arch::page::kSize;
}

}  // namespace cinux::proc

#include "kernel/proc/signals.hpp"
#if defined(__arm__)
#include "kernel/arch/armv7/signal_frame.hpp"

#endif

#include "cinux/byte_order.hpp"
#include "kernel/arch/irq_guard.hpp"
#include "kernel/arch/page.hpp"
#include "kernel/mm/layout.hpp"
#include "kernel/mm/vma.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/syscall/signal.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/uaccess.hpp"

namespace cinux::proc {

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

#if !defined(__arm__)
/// Preserve the interrupted function's red zone as well as alignment
/// slack, the saved context and the handler's return address.
constexpr unsigned long long kRedZoneBytes  = 128;
constexpr unsigned long long kDeliveryBytes = kRedZoneBytes + 15 + sizeof(SigReturnContext) + 8;

/**
 * @brief         Whether the delivery may write its context under rsp.
 * @param[in]     rsp   The interrupted user stack pointer.
 * @return        true when the whole delivery footprint fits inside
 *                the registered stack window.
 * @note          The window check is the overflow answer: a stack so
 *                shallow it cannot hold a signal frame is a task about
 *                to die anyway, and refusing here keeps the kernel from
 *                writing outside its own bookkeeping.
 * @since         0.1.0
 * @ingroup       kernel_proc
 */
bool stack_holds_delivery(unsigned long long rsp) {
    const Task* const kSelf = Scheduler::self().current();
    return rsp >= kDeliveryBytes && kSelf != nullptr && kSelf->vmas.holds() &&
           (kSelf->vmas->stack_contains(rsp - kDeliveryBytes, kDeliveryBytes) ||
            (OnSignalStack(*kSelf, rsp - 1) && OnSignalStack(*kSelf, rsp - kDeliveryBytes)));
}

#endif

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

/**
 * @brief         Build the handler's user stack and point the frame at it.
 * @param[in,out] frame   The frame the task would return on.
 * @param[in]     number   The signal being delivered.
 * @param[in]     act      The installed action.
 * @param[in]     blocked_before   The mask as it stood before delivery.
 * @return        true when the frame was rewritten.
 * @note          The layout under the interrupted red zone, low to high:
 *                the return address, then the context itself. The frame
 *                then reads like a call just happened: the stack
 *                pointer rests on the return slot (eight mod sixteen,
 *                as the ABI demands after a call), rcx carries the
 *                handler, rdi the signal number. The handler's ret
 *                lands on the return word — the action's own restorer
 *                when SA_RESTORER promised one, the kernel trampoline
 *                page otherwise — with the context itself as rsp.
 *                Nothing saved below the return address may survive an
 *                ordinary handler's pushes.
 * @since         0.1.0
 * @ingroup       kernel_proc
 */
bool frame_handler_entry(SyscallFrame& frame, int number, const SigAction& act,
                         const SigSet& blocked_before, const PendingSignal& details) {
    const Task*              self              = Scheduler::self().current();
    const bool               already_alternate = OnSignalStack(*self, frame.user_rsp);
    const unsigned long long top =
        (act.flags & syscall::kSaOnstack) != 0 && self->signal_stack.size != 0 && !already_alternate
            ? self->signal_stack.pointer + self->signal_stack.size
            : frame.user_rsp;
#if defined(__arm__)
    const bool realtime = (act.flags & syscall::kSaSiginfo) != 0;
    const unsigned long prefix = realtime ? 0 : 128;
    const unsigned long bytes = sizeof(arch::ArmSignalFrame) - prefix;
    const unsigned long context  = (top - bytes) & ~7UL;
    if (top < bytes || !self->vmas.holds() ||
        !(self->vmas->stack_contains(context, bytes) ||
          (OnSignalStack(*self, context) && OnSignalStack(*self, context + bytes - 1))))
        return false;
    arch::ArmSignalFrame image{};
    arch::SaveSignalRegisters(frame, image);
    image.info[0] = number;
    image.info[2]  = static_cast<unsigned int>(details.code);
    image.info[3]  = details.pid;
    image.info[4]  = details.uid;
    image.info[5]  = static_cast<unsigned int>(details.status);
    image.stack[0] = static_cast<unsigned int>(self->signal_stack.pointer);
    image.stack[1] = self->signal_stack.size == 0 ? 2 : already_alternate ? 1 : 0;
    image.stack[2] = static_cast<unsigned int>(self->signal_stack.size);
    image.oldmask = static_cast<unsigned int>(blocked_before.raw);
    image.mask[0] = static_cast<unsigned int>(blocked_before.raw);
    image.mask[1] = static_cast<unsigned int>(blocked_before.raw >> 32);
    if (!syscall::uaccess::CopyToUser(context,
            reinterpret_cast<const unsigned char*>(&image) + prefix, bytes)) return false;
    const unsigned long restorer = (act.flags & syscall::kSaRestorer) != 0
        ? act.restorer : SignalTrampolineAddress() + (realtime ? 0 : 8);
    frame.user_rsp = context;
    frame.rbp = (frame.rbp & 0xFFFFFFFF00000000ULL) | restorer;
    frame.rcx = act.handler;
    // Handler entry selects ARM/Thumb independently of the interrupted code.
    frame.r11 &= ~0x0700FC20ULL;  // J, IT and T
    frame.rax = number;
    frame.rdi = number;
    frame.rsi = context;
    frame.rdx = context + 128;
    return true;
#else
    if (!stack_holds_delivery(top)) {
        return false;
    }
    const unsigned long long kContext = (top - kRedZoneBytes - sizeof(SigReturnContext)) & ~0xFULL;
    const unsigned long long kReturnSlot = kContext - 8;
    SigReturnContext         image{};
    image.user_rsp    = frame.user_rsp;
    image.rcx         = frame.rcx;
    image.r11         = frame.r11;
    image.rax         = frame.rax;
    image.rdi         = frame.rdi;
    image.rsi         = frame.rsi;
    image.rdx         = frame.rdx;
    image.r10         = frame.r10;
    image.r8          = frame.r8;
    image.r9          = frame.r9;
    image.rbx         = frame.rbx;
    image.rbp         = frame.rbp;
    image.r12         = frame.r12;
    image.r13         = frame.r13;
    image.r14         = frame.r14;
    image.r15         = frame.r15;
    image.old_blocked = blocked_before;
    image.reserved        = act.flags & syscall::kSaSiginfo;
    auto& context         = image.context;
    context.stack_pointer = self->signal_stack.pointer;
    context.stack_size    = self->signal_stack.size;
    context.stack_flags   = self->signal_stack.size == 0 ? 2 : already_alternate ? 1 : 0;
    const unsigned long long registers[23] = {frame.r8,
                                              frame.r9,
                                              frame.r10,
                                              frame.r11,
                                              frame.r12,
                                              frame.r13,
                                              frame.r14,
                                              frame.r15,
                                              frame.rdi,
                                              frame.rsi,
                                              frame.rbp,
                                              frame.rbx,
                                              frame.rdx,
                                              frame.rax,
                                              frame.rcx,
                                              frame.user_rsp,
                                              frame.rcx,
                                              frame.r11,
                                              0x002B000000000023ULL,
                                              0,
                                              0,
                                              blocked_before.raw,
                                              0};
    for (unsigned n = 0; n < 23; ++n) {
        context.registers[n] = registers[n];
    }
    context.fpstate = kContext + offsetof(SigReturnContext, fpu);
    context.mask[0] = blocked_before.raw;
    base::WriteWord32(image.info, 0, static_cast<unsigned int>(number));
    base::WriteWord32(image.info, 8, static_cast<unsigned int>(details.code));
    base::WriteWord32(image.info, 16, details.pid);
    base::WriteWord32(image.info, 20, details.uid);
    base::WriteWord32(image.info, 24, static_cast<unsigned int>(details.status));
    if (self->fpu_gate_depth != 0) {
        image.fpu = self->entry_fpu;
    } else {
        arch::SaveFpu(image.fpu);
    }
    const unsigned long long kReturnAddress =
        (act.flags & cinux::syscall::kSaRestorer) != 0 ? act.restorer : SignalTrampolineAddress();
    if (!cinux::syscall::uaccess::CopyToUser(kContext, &image, sizeof(image)) ||
        !cinux::syscall::uaccess::CopyToUser(kReturnSlot, &kReturnAddress,
                                             sizeof(kReturnAddress))) {
        return false;
    }
    frame.user_rsp = kReturnSlot;
    frame.rcx      = act.handler;
    frame.rdi      = static_cast<unsigned long long>(number);
    frame.rax      = 0;
    if ((act.flags & syscall::kSaSiginfo) != 0) {
        frame.rsi = kContext + offsetof(SigReturnContext, info);
        frame.rdx = kContext + offsetof(SigReturnContext, context);
    }
    return true;
#endif
}

}  // namespace

bool OnSignalStack(const Task& task, unsigned long long rsp) {
    return task.signal_stack.size != 0 && rsp >= task.signal_stack.pointer &&
           rsp - task.signal_stack.pointer < task.signal_stack.size;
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
        if (frame_handler_entry(frame, kNumber, action, kReturnMask, details)) {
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

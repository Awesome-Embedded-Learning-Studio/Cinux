#include "kernel/syscall/signal/sys_sigtimedwait.hpp"

#include "cinux/bit_ops/bitmask.hpp"
#include "cinux/byte_order.hpp"
#include "kernel/arch/abi.hpp"
#include "kernel/arch/irq_guard.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/signals.hpp"
#include "kernel/syscall/signal.hpp"
#include "kernel/time/clock.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/syscall_internal.hpp"
#include "kernel/syscall/uaccess.hpp"
#include "kernel/syscall/time/wait_time.hpp"

namespace cinux::syscall {

namespace {

int take_pending(proc::Task& task, SigSet wanted, proc::PendingSignal& details) {
    const arch::IrqGuard kIrq;
    const auto           kGate    = task.signals->gate.guard();
    const auto           kPending = task.signals->pending & wanted;
    for (int number = 1; number <= kSignalCount; ++number) {
        const SigSet kBit{
            base::bit::MaskBit<unsigned long long>(static_cast<unsigned>(number - 1)),
        };
        if (kPending.has(kBit)) {
            details               = task.signals->details[number - 1];
            task.signals->pending = task.signals->pending & ~kBit;
            return number;
        }
    }
    return 0;
}
}

long long HandleRtSigtimedwait(const SyscallFrame& frame) {
    if (frame.r10 != sizeof(SigSet)) {
        return -kEinval;
    }
    SigSet wanted{};
    if (!uaccess::CopyFromUser(&wanted, frame.rdi, sizeof(wanted))) {
        return -kEfault;
    }
    unsigned char info[128]{};
    if (frame.rsi != 0 && !UserRangeWritable(frame.rsi, sizeof(info))) {
        return -kEfault;
    }
    wanted                       = MaskableSignals(wanted);
    unsigned long long deadline  = ~0ULL;
    const auto         kDeadline = ReadWaitDeadline(frame.rdx, deadline);
    if (kDeadline != 0) {
        return kDeadline;
    }
    auto& self = *CurrentTask();
    for (;;) {
        proc::PendingSignal details{};
        const auto          kNumber = take_pending(self, wanted, details);
        if (kNumber != 0) {
            base::WriteWord32(info, 0, static_cast<unsigned int>(kNumber));
            base::WriteWord32(info, 8, static_cast<unsigned int>(details.code));
            constexpr unsigned payload = arch::abi::kSiginfoPayloadOffset;
            base::WriteWord32(info, payload, details.pid);
            base::WriteWord32(info, payload + 4, details.uid);
            base::WriteWord32(info, payload + 8, static_cast<unsigned int>(details.status));
            if (frame.rsi != 0 && !uaccess::CopyToUser(frame.rsi, &info, sizeof(info))) {
                return -kEfault;
            }
            return kNumber;
        }
        if (proc::HasPendingSignal(self)) {
            return -kEintr;
        }
        if (time::MonotonicNanoseconds() >= deadline) {
            return -kEagain;
        }
        proc::Scheduler::self().yield();
    }
}

}  // namespace cinux::syscall

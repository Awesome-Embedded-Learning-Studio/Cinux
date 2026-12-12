#include "kernel/syscall/signal/sys_signal.hpp"

#include "kernel/arch/abi.hpp"
#include "kernel/arch/irq_guard.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/signals.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/syscall/signal.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/syscall_internal.hpp"
#include "kernel/syscall/uaccess.hpp"

namespace cinux::syscall {

namespace {

/// rt_sigprocmask's how words: add to the mask, remove from it, replace it.
constexpr Word kSigBlock   = 0;
constexpr Word kSigUnblock = 1;
constexpr Word kSigSetmask = 2;

/// One action record crosses the boundary in this ABI's shape.
constexpr Word kActionBytes = arch::abi::kSigActionLayout.bytes;

/// Reads one action record out of the caller's memory, field by field,
/// so a 20-byte EABI record and a 32-byte x86-64 record both land in
/// the neutral structure.
bool read_action(Word at, SigAction& action) {
    constexpr arch::abi::SigActionLayout kLayout = arch::abi::kSigActionLayout;
    unsigned char raw[kLayout.bytes] = {};
    if (!uaccess::CopyFromUser(raw, at, sizeof(raw))) {
        return false;
    }
    const auto take = [&raw](unsigned long offset, unsigned long width) {
        unsigned long long value = 0;
        for (unsigned long index = 0; index < width; ++index) {
            value |= static_cast<unsigned long long>(raw[offset + index]) << (index * 8U);
        }
        return value;
    };
    action.handler  = take(kLayout.handler_off, kLayout.handler_size);
    action.flags    = take(kLayout.flags_off, kLayout.flags_size);
    action.restorer = take(kLayout.restorer_off, kLayout.restorer_size);
    action.mask     = SigSet{take(kLayout.mask_off, kLayout.mask_size)};
    return true;
}

/// Writes one action record back in the same shape.
bool write_action(Word at, const SigAction& action) {
    constexpr arch::abi::SigActionLayout kLayout = arch::abi::kSigActionLayout;
    unsigned char raw[kLayout.bytes] = {};
    const auto put = [&raw](unsigned long offset, unsigned long width,
                            unsigned long long value) {
        for (unsigned long index = 0; index < width; ++index) {
            raw[offset + index] = static_cast<unsigned char>((value >> (index * 8U)) & 0xFFU);
        }
    };
    put(kLayout.handler_off, kLayout.handler_size, action.handler);
    put(kLayout.flags_off, kLayout.flags_size, action.flags);
    put(kLayout.restorer_off, kLayout.restorer_size, action.restorer);
    put(kLayout.mask_off, kLayout.mask_size, action.mask.raw);
    return uaccess::CopyToUser(at, raw, sizeof(raw));
}

/// One sigset word crosses the boundary whole.
constexpr Word kSetBytes = sizeof(SigSet);

/**
 * @brief         Whether a handler word names something ring 3 owns.
 * @param[in]     handler   The word an action record carries.
 * @return        true for the reserved default and ignore words and
 *                for any address inside the user half.
 * @note          The kernel never checks the address further: a
 *                handler in an unmapped page faults on delivery, and
 *                that fault is the caller's, not the installer's.
 * @since         0.1.0
 * @ingroup       kernel_syscall
 */
bool handler_word_ok(Word handler) {
    return handler < kUserAddressLimit;
}

}  // namespace

long long HandleSigaltstack(const SyscallFrame& frame) {
    auto&              self        = *CurrentTask();
    constexpr unsigned width       = arch::abi::kAbiWordBytes;
    constexpr unsigned bytes       = width == 8 ? 24 : 12;
    constexpr unsigned size_offset = width == 8 ? 16 : 8;
    const bool         active      = proc::OnSignalStack(self, frame.user_rsp);
    unsigned char      input[bytes]{};
    unsigned long long pointer = 0, size = 0;
    unsigned           flags = 0;
    if (frame.rdi != 0) {
        if (!uaccess::CopyFromUser(input, frame.rdi, bytes)) {
            return -kEfault;
        }
        for (unsigned n = 0; n < width; ++n) {
            pointer |= static_cast<unsigned long long>(input[n]) << (8 * n);
            size |= static_cast<unsigned long long>(input[size_offset + n]) << (8 * n);
        }
        for (unsigned n = 0; n < 4; ++n) {
            flags |= unsigned(input[width + n]) << (8 * n);
        }
        if (active) {
            return -kEperm;
        }
        if (flags != 0 && flags != 2) {
            return -kEinval;
        }
        if (flags != 2) {
            if (size < 2048) {
                return -kEnomem;
            }
            if (pointer == 0 || pointer >= kUserAddressLimit ||
                size > kUserAddressLimit - pointer) {
                return -kEinval;
            }
        }
    }
    if (frame.rsi != 0) {
        unsigned char output[bytes]{};
        for (unsigned n = 0; n < width; ++n) {
            output[n] = static_cast<unsigned char>(self.signal_stack.pointer >> (8 * n));
            output[size_offset + n] = static_cast<unsigned char>(self.signal_stack.size >> (8 * n));
        }
        output[width] = self.signal_stack.size == 0 ? 2 : active ? 1 : 0;
        if (!uaccess::CopyToUser(frame.rsi, output, bytes)) {
            return -kEfault;
        }
    }
    if (frame.rdi != 0) {
        self.signal_stack = flags == 2 ? proc::SignalStack{} : proc::SignalStack{pointer, size};
    }
    return 0;
}

long long HandleRtSigpending(const SyscallFrame& frame) {
    if (frame.rsi != sizeof(SigSet)) {
        return -kEinval;
    }
    auto*  self = CurrentTask();
    SigSet pending;
    {
        const arch::IrqGuard kIrq;
        const auto           kGuard = self->signals->gate.guard();
        pending                     = self->signals->pending & self->signals->blocked;
    }
    return uaccess::CopyToUser(frame.rdi, &pending, sizeof(pending)) ? 0 : -kEfault;
}

long long HandleRtSigaction(const SyscallFrame& frame) {
    const int kNumber = static_cast<int>(frame.rdi);
    if (!proc::SignalCatchable(kNumber) || frame.r10 != kSetBytes) {
        return -kEinval;
    }
    SigAction wanted{};
    bool      install = false;
    if (frame.rsi != 0) {
        if (!read_action(frame.rsi, wanted)) {
            return -kEfault;
        }
        if (!handler_word_ok(wanted.handler)) {
            return -kEinval;
        }
        wanted.mask = MaskableSignals(wanted.mask);
        install     = true;
    }
    proc::Task& self = *CurrentTask();
    SigAction   before{};
    {
        const arch::IrqGuard kIrq;
        const auto           kGate = self.signals->gate.guard();
        before                     = self.signals->actions[kNumber - 1];
    }
    if (frame.rdx != 0 && !write_action(frame.rdx, before)) {
        return -kEfault;
    }
    if (install) {
        const arch::IrqGuard kIrq;
        const auto           kGate         = self.signals->gate.guard();
        self.signals->actions[kNumber - 1] = wanted;
    }
    return 0;
}

long long HandleRtSigprocmask(const SyscallFrame& frame) {
    if (frame.r10 != kSetBytes) {
        return -kEinval;
    }
    SigSet wanted{};
    bool   apply = false;
    if (frame.rsi != 0) {
        if (frame.rdi > kSigSetmask) {
            return -kEinval;
        }
        if (!uaccess::CopyFromUser(&wanted, frame.rsi, kSetBytes)) {
            return -kEfault;
        }
        wanted = MaskableSignals(wanted);
        apply  = true;
    }
    proc::Task& self = *CurrentTask();
    if (frame.rdx != 0) {
        const SigSet kNow = self.signals->blocked;
        if (!uaccess::CopyToUser(frame.rdx, &kNow, kSetBytes)) {
            return -kEfault;
        }
    }
    if (!apply) {
        return 0;
    }
    switch (frame.rdi) {
    case kSigBlock:
        self.signals->blocked = self.signals->blocked | wanted;
        break;
    case kSigUnblock:
        self.signals->blocked = self.signals->blocked & ~wanted;
        break;
    default:
        self.signals->blocked = wanted;
        break;
    }
    return 0;
}

long long HandleRtSigsuspend(const SyscallFrame& frame) {
    if (frame.rsi != kSetBytes) {
        return -kEinval;
    }
    SigSet wanted{};
    if (!uaccess::CopyFromUser(&wanted, frame.rdi, kSetBytes)) {
        return -kEfault;
    }
    proc::Task* const kSelf = CurrentTask();
    SigSet restore{};
    {
        const arch::IrqGuard irq;
        const auto gate = kSelf->signals->gate.guard();
        restore = kSelf->signals->blocked;
        kSelf->signals->blocked = MaskableSignals(wanted);
    }
    for (;;) {
        if (proc::HasPendingSignal(*kSelf)) {
            proc::FinishSignalWait(*kSelf, restore);
            return -kEintr;
        }
        proc::Scheduler::self().yield();
    }
}

}  // namespace cinux::syscall

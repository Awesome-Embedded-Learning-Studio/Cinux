#include "kernel/arch/armv7/signal_frame.hpp"

#include <cstddef>

#include "kernel/arch/signal_delivery.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/signals.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/syscall/signal/sys_signal.hpp"
#include "kernel/syscall/uaccess.hpp"

namespace {
constexpr unsigned long kInfoBytes = offsetof(cinux::arch::ArmSignalFrame, flags);
static_assert(kInfoBytes == 128);
}  // namespace

namespace cinux::arch {

bool BuildSignalFrame(syscall::SyscallFrame& frame, const SignalDelivery& delivery) {
    const auto& [self, number, act, blocked_before, details, top, already_alternate] = delivery;
    const bool          realtime = (act.flags & syscall::kSaSiginfo) != 0;
    const unsigned long prefix   = realtime ? 0 : kInfoBytes;
    const unsigned long bytes    = sizeof(arch::ArmSignalFrame) - prefix;
    const unsigned long context  = (top - bytes) & ~7UL;
    if (top < bytes || !proc::SignalStackContains(self, context, bytes)) {
        return false;
    }
    arch::ArmSignalFrame image{};
    arch::SaveSignalRegisters(frame, image);
    image.info[0]  = number;
    image.info[2]  = static_cast<unsigned int>(details.code);
    image.info[3]  = details.pid;
    image.info[4]  = details.uid;
    image.info[5]  = static_cast<unsigned int>(details.status);
    image.stack[0] = static_cast<unsigned int>(self.signal_stack.pointer);
    image.stack[1] = self.signal_stack.size == 0 ? 2 : already_alternate ? 1 : 0;
    image.stack[2] = static_cast<unsigned int>(self.signal_stack.size);
    image.oldmask  = static_cast<unsigned int>(blocked_before.raw);
    image.mask[0]  = static_cast<unsigned int>(blocked_before.raw);
    image.mask[1]  = static_cast<unsigned int>(blocked_before.raw >> 32);
    if (!syscall::uaccess::CopyToUser(
            context, reinterpret_cast<const unsigned char*>(&image) + prefix, bytes)) {
        return false;
    }
    const unsigned long restorer = (act.flags & syscall::kSaRestorer) != 0
                                       ? act.restorer
                                       : proc::SignalTrampolineAddress() + (realtime ? 0 : 8);
    frame.user_rsp               = context;
    frame.rbp                    = (frame.rbp & 0xFFFFFFFF00000000ULL) | restorer;
    frame.rcx                    = act.handler;
    // Handler entry selects ARM/Thumb independently of the interrupted code.
    frame.r11 &= ~0x0700FC20ULL;  // J, IT and T
    frame.rax = number;
    frame.rdi = number;
    frame.rsi = context;
    frame.rdx = context + kInfoBytes;
    return true;
}

}  // namespace cinux::arch

namespace cinux::syscall {

namespace {
long long restore_arm_signal(const SyscallFrame& frame, bool realtime) {
    arch::ArmSignalFrame image{};
    auto* const          self   = proc::Scheduler::self().current();
    const unsigned long  prefix = realtime ? 0 : kInfoBytes;
    const unsigned long  bytes  = sizeof(image) - prefix;
    if ((frame.user_rsp & 7) != 0 || self == nullptr ||
        !proc::SignalStackContains(*self, frame.user_rsp, bytes) ||
        !uaccess::CopyFromUser(reinterpret_cast<unsigned char*>(&image) + prefix, frame.user_rsp,
                               bytes) ||
        (image.regs[16] & 0x1f) != 0x10 || (image.regs[16] & 0x01000000) != 0 ||
        image.regs[15] >= kUserAddressLimit || image.regs[13] >= kUserAddressLimit) {
        proc::Scheduler::self().exit_current(kSigSegv);
        return 0;
    }
    arch::RestoreSignalRegisters(image, const_cast<SyscallFrame&>(frame));
    self->signals->blocked = MaskableSignals(
        SigSet{image.mask[0] | (static_cast<unsigned long long>(image.mask[1]) << 32)});
    return static_cast<long long>(frame.rax);
}
}  // namespace

long long HandleArmSigreturn(const SyscallFrame& frame) {
    return restore_arm_signal(frame, false);
}

long long HandleRtSigreturn(const SyscallFrame& frame) {
    return restore_arm_signal(frame, true);
}

}  // namespace cinux::syscall

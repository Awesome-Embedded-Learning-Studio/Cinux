#include "kernel/arch/x86_64/signal_frame.hpp"

#include "cinux/byte_order.hpp"
#include "kernel/arch/signal_delivery.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/signals.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/syscall/signal/sys_signal.hpp"
#include "kernel/syscall/uaccess.hpp"

namespace cinux::arch {

bool BuildSignalFrame(syscall::SyscallFrame& frame, const SignalDelivery& delivery) {
    const auto& [self, number, act, blocked_before, details, top, already_alternate] = delivery;
    /// Preserve the interrupted function's red zone as well as alignment
    /// slack, the saved context and the handler's return address.
    constexpr unsigned long long kRedZoneBytes                                       = 128;
    constexpr unsigned long long kDeliveryBytes = kRedZoneBytes + 15 + sizeof(SigReturnContext) + 8;
    if (top < kDeliveryBytes ||
        !proc::SignalStackContains(self, top - kDeliveryBytes, kDeliveryBytes)) {
        return false;
    }
    const unsigned long long kContext = (top - kRedZoneBytes - sizeof(SigReturnContext)) & ~0xFULL;
    const unsigned long long kReturnSlot = kContext - 8;
    SigReturnContext         image{};
    image.saved           = frame;
    image.old_blocked     = blocked_before;
    image.reserved        = act.flags & syscall::kSaSiginfo;
    auto& context         = image.context;
    context.stack_pointer = self.signal_stack.pointer;
    context.stack_size    = self.signal_stack.size;
    context.stack_flags   = self.signal_stack.size == 0 ? 2 : already_alternate ? 1 : 0;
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
    if (self.fpu_gate_depth != 0) {
        image.fpu = self.entry_fpu;
    } else {
        arch::SaveFpu(image.fpu);
    }
    const unsigned long long kReturnAddress = (act.flags & cinux::syscall::kSaRestorer) != 0
                                                  ? act.restorer
                                                  : proc::SignalTrampolineAddress();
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
}

}  // namespace cinux::arch

namespace cinux::syscall {

long long HandleRtSigreturn(const SyscallFrame& frame) {
    auto* const self     = proc::Scheduler::self().current();
    const Word  kContext = frame.user_rsp;
    if (self == nullptr ||
        !proc::SignalStackContains(*self, kContext, sizeof(arch::SigReturnContext)) ||
        (kContext & 0xFULL) != 0) {
        proc::Scheduler::self().exit_current(kSigSegv);
        return 0;
    }
    arch::SigReturnContext image{};
    if (!uaccess::CopyFromUser(&image, kContext, sizeof(image))) {
        proc::Scheduler::self().exit_current(kSigSegv);
        return 0;
    }
    if ((image.reserved & kSaSiginfo) != 0) {
        const auto& regs     = image.context.registers;
        image.saved.r8       = regs[0];
        image.saved.r9       = regs[1];
        image.saved.r10      = regs[2];
        image.saved.r12      = regs[4];
        image.saved.r13      = regs[5];
        image.saved.r14      = regs[6];
        image.saved.r15      = regs[7];
        image.saved.rdi      = regs[8];
        image.saved.rsi      = regs[9];
        image.saved.rbp      = regs[10];
        image.saved.rbx      = regs[11];
        image.saved.rdx      = regs[12];
        image.saved.rax      = regs[13];
        image.saved.user_rsp = regs[15];
        image.saved.rcx      = regs[16];
        image.saved.r11      = regs[17];
        image.old_blocked    = SigSet{image.context.mask[0]};
    }
    if (image.context.fpstate != 0 &&
        !uaccess::CopyFromUser(&image.fpu, image.context.fpstate, sizeof(image.fpu))) {
        proc::Scheduler::self().exit_current(kSigSegv);
        return 0;
    }
    // FXSAVE's MXCSR low word has only 16 architectural bits. Never
    // feed untrusted reserved bits into FXRSTOR in the kernel return gate.
    const auto  mxcsr = static_cast<unsigned int>(image.fpu.words[3]);
    const auto& alt   = image.context;
    if (image.saved.user_rsp >= kUserAddressLimit || image.saved.rcx >= kUserAddressLimit ||
        (mxcsr & 0xFFFF0000U) != 0 ||
        ((alt.stack_flags & 2) == 0 && (alt.stack_pointer == 0 || alt.stack_size < 2048 ||
                                        alt.stack_pointer >= kUserAddressLimit ||
                                        alt.stack_size > kUserAddressLimit - alt.stack_pointer))) {
        proc::Scheduler::self().exit_current(kSigSegv);
        return 0;
    }
    image.saved.r11        = (image.saved.r11 & 0x254DD5ULL) | 0x202ULL;
    self->entry_fpu        = image.fpu;
    self->signal_stack     = (alt.stack_flags & 2) != 0
                                 ? proc::SignalStack{}
                                 : proc::SignalStack{alt.stack_pointer, alt.stack_size};
    auto& mutable_frame    = const_cast<SyscallFrame&>(frame);
    mutable_frame          = image.saved;
    self->signals->blocked = MaskableSignals(image.old_blocked);
    return static_cast<long long>(image.saved.rax);
}

}  // namespace cinux::syscall

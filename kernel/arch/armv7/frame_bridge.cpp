#include "kernel/arch/armv7/frame_bridge.hpp"

#include <cstddef>

#include "cinux/memory.hpp"
#include "kernel/arch/armv7/signal_frame.hpp"
#include "kernel/arch/armv7/user_trap.hpp"
#include "kernel/syscall/syscall.hpp"

namespace cinux::arch::frame {

void Load(const UserTrap& trap, cinux::syscall::SyscallFrame& frame) {
    frame.rax      = trap.r7;
    frame.user_rsp = trap.sp;
    frame.rcx      = trap.lr;
    frame.r11      = trap.spsr;
    frame.rdi      = trap.r0;
    frame.rsi      = trap.r1;
    frame.rdx      = trap.r2;
    frame.r10      = trap.r3;
    frame.r8       = trap.r4;
    frame.r9       = trap.r5;
    frame.rbx      = trap.r6;
    // Pack the banked LR and r7 in one neutral callee-saved seat.
    frame.rbp      = trap.user_lr | (static_cast<unsigned long long>(trap.r7) << 32);
    frame.r12      = trap.r8 | (static_cast<unsigned long long>(trap.r9) << 32);
    frame.r13      = trap.r10 | (static_cast<unsigned long long>(trap.r11) << 32);
    frame.r14      = trap.r12;
}

void Store(const cinux::syscall::SyscallFrame& frame, UserTrap& trap) {
    trap.r0               = static_cast<unsigned long>(frame.rax);
    trap.r1               = static_cast<unsigned long>(frame.rsi);
    trap.r2               = static_cast<unsigned long>(frame.rdx);
    trap.r3               = static_cast<unsigned long>(frame.r10);
    trap.r4               = static_cast<unsigned long>(frame.r8);
    trap.r5               = static_cast<unsigned long>(frame.r9);
    trap.r6               = static_cast<unsigned long>(frame.rbx);
    trap.user_lr          = static_cast<unsigned long>(frame.rbp);
    trap.r7               = static_cast<unsigned long>(frame.rbp >> 32);
    trap.r8               = static_cast<unsigned long>(frame.r12);
    trap.r9               = static_cast<unsigned long>(frame.r12 >> 32);
    trap.r10              = static_cast<unsigned long>(frame.r13);
    trap.r11              = static_cast<unsigned long>(frame.r13 >> 32);
    trap.r12              = static_cast<unsigned long>(frame.r14);
    // The exec rewrite: the builder zeroed the frame and seated the
    // new entry, stack, and answer. Load seeded those very seats from
    // this trap, so writing them back is a lossless round trip for
    // every ordinary call and the new world's doorway for exec. The
    // flags seat holds the caller's exact SPSR on an ordinary call,
    // and a fresh user CPSR on exec. In particular, a Thumb caller
    // execing an ARM image must lose its old T/IT/J state.
    // An odd resume address is the arm way of spelling Thumb code: the
    // bit is a state marker, not part of the instruction address, so
    // the program counter takes the even word and the state moves into
    // the SPSR's T bit. A normal call seeded the same value from the
    // trap, including its T bit, so Thumb calls with even saved PCs
    // retain their instruction state too.
    unsigned long kResume = static_cast<unsigned long>(frame.rcx);
    trap.spsr             = static_cast<unsigned long>(frame.r11);
    if ((kResume & 1UL) != 0UL) {
        trap.spsr |= 0x20UL;
        kResume &= ~1UL;
    }
    trap.lr = kResume;
    trap.sp = static_cast<unsigned long>(frame.user_rsp);
}

}  // namespace cinux::arch::frame

namespace cinux::arch {

// r0-r12 form the same prefix in both records. Copy the object representation,
// not an array manufactured from pointers to adjacent struct members.
static_assert(offsetof(UserTrap, sp) == 13 * sizeof(unsigned int));

void SaveSignalRegisters(const syscall::SyscallFrame& frame, ArmSignalFrame& image) {
    UserTrap trap{};
    frame::Store(frame, trap);
    base::CopyBytes(image.regs, &trap, offsetof(UserTrap, sp));
    image.regs[13] = trap.sp;
    image.regs[14] = trap.user_lr;
    image.regs[15] = trap.lr;
    image.regs[16] = trap.spsr;
}

void RestoreSignalRegisters(const ArmSignalFrame& image, syscall::SyscallFrame& frame) {
    UserTrap trap{};
    base::CopyBytes(&trap, image.regs, offsetof(UserTrap, sp));
    trap.sp      = image.regs[13];
    trap.user_lr = image.regs[14];
    trap.lr      = image.regs[15];
    trap.spsr    = image.regs[16];
    frame::Load(trap, frame);
    frame.rax = trap.r0;
}

}  // namespace cinux::arch

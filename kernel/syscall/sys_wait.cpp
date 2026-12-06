#include "kernel/syscall/sys_wait.hpp"

#include <cstdint>

#include "cinux/byte_order.hpp"
#include "kernel/arch/abi.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/syscall/signal.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/syscall_internal.hpp"
#include "kernel/syscall/uaccess.hpp"
#include "kernel/time/tick_config.hpp"

namespace cinux::syscall {
namespace {
constexpr unsigned long kUsageWord  = arch::abi::kTimevalLayout.seconds_size;
constexpr unsigned long kUsageBytes = 18 * kUsageWord;
long long               write_usage(Word address, unsigned long long ticks) {
    if (address == 0) {
        return 0;
    }
    unsigned char raw[kUsageBytes]{};
    const auto    put = [&](unsigned index, unsigned long long value) {
        for (unsigned n = 0; n < kUsageWord; ++n) {
            raw[index * kUsageWord + n] = static_cast<unsigned char>(value >> (n * 8));
        }
    };
    // CPU samples currently do not distinguish user from kernel execution.
    // Charge all observed execution to stime and leave utime zero.
    put(2, ticks / time::kTickHz.value);
    put(3, (ticks % time::kTickHz.value) * (1000000ULL / time::kTickHz.value));
    return uaccess::CopyToUser(address, raw, sizeof(raw)) ? 0 : -kEfault;
}
}
long long HandleGetrusage(const SyscallFrame& frame) {
    const auto who = static_cast<std::int32_t>(frame.rdi);
    if (who != 0 && who != -1 && who != 1) {
        return -kEinval;
    }
    unsigned long long ticks = 0;
    auto*              self  = CurrentTask();
    proc::Scheduler::self().for_each_task([&](const proc::Task& task) {
        if (task.tgid != self->tgid || (who == 1 && &task != self)) {
            return;
        }
        ticks += who == -1 ? task.children_cpu_ticks
                           : __atomic_load_n(&task.cpu_ticks, __ATOMIC_RELAXED);
    });
    if (frame.rsi == 0) {
        return -kEfault;
    }
    return write_usage(frame.rsi, ticks);
}


long long HandleWait4(const SyscallFrame& frame) {
    if (frame.rsi >= kUserAddressLimit) {
        return -kEfault;
    }
    if ((frame.rdx & ~11ULL) != 0) {
        return -kEinval;
    }
    if (frame.rsi != 0 && !UserRangeWritable(frame.rsi, sizeof(int))) {
        return -kEfault;
    }
    if (frame.r10 != 0 && !UserRangeWritable(frame.r10, kUsageBytes)) {
        return -kEfault;
    }
    // pid_t is a signed 32-bit argument. A libc wrapper may leave the
    // upper register bits zero: wait(-1) must not become PID 4294967295.
    const auto                   kWanted  = static_cast<std::int32_t>(frame.rdi);
    constexpr unsigned long long kWNoHang = 1;
    const bool                   kNoHang  = (frame.rdx & kWNoHang) != 0;
    proc::ChildReceipt           receipt{};
    if (!proc::Scheduler::self().wait_child(kWanted, kNoHang, receipt, 4U | (frame.rdx & 10U))) {
        return -kEchild;
    }
    if (receipt.pid == 0) {
        return 0;
    }
    if (frame.rsi != 0) {
        const int kStatus = static_cast<int>(receipt.code);
        if (!uaccess::CopyToUser(frame.rsi, &kStatus, sizeof(kStatus))) {
            return -kEfault;
        }
    }
    const auto usage = write_usage(frame.r10, receipt.cpu_ticks);
    return usage < 0 ? usage : static_cast<long long>(receipt.pid);
}

long long HandleWaitid(const SyscallFrame& frame) {
    constexpr unsigned long long kNoHang = 1;
    constexpr unsigned long long kExited = 4;
    constexpr unsigned long long kStopped = 2, kContinued = 8, kNowait = 0x1000000;
    if ((frame.r10 & (kExited | kStopped | kContinued)) == 0 ||
        (frame.r10 & ~(kNoHang | kExited | kStopped | kContinued | kNowait)) != 0) {
        return -kEinval;
    }
    long long wanted = -1;
    if (frame.rdi == 1) {
        if (frame.rsi == 0 || frame.rsi > 0x7FFF'FFFF) {
            return -kEinval;
        }
        wanted = static_cast<long long>(frame.rsi);
    } else if (frame.rdi == 2) {
        if (frame.rsi > 0x7FFF'FFFF) {
            return -kEinval;
        }
        wanted = -static_cast<long long>(frame.rsi);
    } else if (frame.rdi != 0) {
        return -kEinval;
    }
    if (frame.rdx != 0 && !UserRangeWritable(frame.rdx, 128)) {
        return -kEfault;
    }
    if (frame.r8 != 0 && !UserRangeWritable(frame.r8, kUsageBytes)) {
        return -kEfault;
    }
    proc::ChildReceipt receipt{};
    if (!proc::Scheduler::self().wait_child(wanted, (frame.r10 & kNoHang) != 0, receipt,
                                            frame.r10 & 14U, (frame.r10 & kNowait) != 0)) {
        return -kEchild;
    }
    unsigned char info[128]{};
    if (receipt.pid != 0) {
        const auto status    = static_cast<unsigned int>(receipt.code);
        const auto signal    = status & 0x7fU;
        const bool stopped   = (status & 0xffU) == 0x7f;
        const bool continued = status == 0xffff;
        base::WriteWord32(info, 0, kSigChld);
        base::WriteWord32(info, 8, continued ? 6 : stopped ? 5 : signal == 0 ? 1 : 2);
        constexpr unsigned payload = arch::abi::kTimevalLayout.seconds_size == 8 ? 16 : 12;
        base::WriteWord32(info, payload, static_cast<unsigned int>(receipt.pid));
        base::WriteWord32(info, payload + 8,
                          continued                ? kSigCont
                          : stopped || signal == 0 ? status >> 8U
                                                   : signal);
    }
    if (frame.rdx != 0 && !uaccess::CopyToUser(frame.rdx, info, sizeof(info))) {
        return -kEfault;
    }
    return write_usage(frame.r8, receipt.cpu_ticks);
}

}  // namespace cinux::syscall

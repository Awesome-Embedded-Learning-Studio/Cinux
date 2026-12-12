#include "kernel/syscall/time/sys_clock.hpp"

#include "kernel/arch/abi.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/uaccess.hpp"
#include "kernel/time/clock.hpp"

namespace cinux::syscall {

namespace {

/// Splits monotonic nanoseconds into whole seconds and the tail.
struct ClockSplit {
    unsigned long long seconds;
    unsigned long long nanoseconds_past_second;
};

ClockSplit split_ns(unsigned long long total_ns) {
    return ClockSplit{
        .seconds                 = total_ns / 1'000'000'000ULL,
        .nanoseconds_past_second = total_ns % 1'000'000'000ULL,
    };
}

}  // namespace

long long HandleTime(const SyscallFrame& frame) {
    const unsigned long long kNow = split_ns(time::RealtimeNanoseconds()).seconds;
    if (frame.rdi != 0 && !uaccess::CopyToUser(frame.rdi, &kNow, sizeof(kNow))) {
        return -kEfault;
    }
    return static_cast<long long>(kNow);
}

namespace {

/// Lays a two-word time record down in the caller's own shape.
long long write_time_pair(Word address, unsigned long long seconds, unsigned long long second_word,
                          cinux::arch::abi::TimePairLayout layout) {
    unsigned char raw[16] = {};
    const auto put = [&raw](unsigned long offset, unsigned long width, unsigned long long value) {
        for (unsigned long index = 0; index < width; ++index) {
            raw[offset + index] = static_cast<unsigned char>((value >> (index * 8U)) & 0xFFU);
        }
    };
    put(layout.seconds_off, layout.seconds_size, seconds);
    put(layout.nanoseconds_off, layout.nanoseconds_size, second_word);
    return uaccess::CopyToUser(address, raw, layout.bytes) ? 0 : -kEfault;
}

}  // namespace

long long HandleGettimeofday(const SyscallFrame& frame) {
    if (frame.rdi == 0 || frame.rdi >= kUserAddressLimit) {
        return -kEfault;
    }
    const ClockSplit kSince = split_ns(time::RealtimeNanoseconds());
    return write_time_pair(frame.rdi, kSince.seconds, kSince.nanoseconds_past_second / 1'000ULL,
                           arch::abi::kTimevalLayout);
}

namespace {

long long clock_gettime(const SyscallFrame& frame, arch::abi::TimePairLayout layout) {
    if (frame.rsi == 0) {
        return -kEfault;
    }
    if (const int error = ClockIdError(frame.rdi); error != 0) {
        return error;
    }
    // CLOCK_REALTIME and CLOCK_REALTIME_COARSE include the boot wall clock.
    const bool kWall = frame.rdi == 0 || frame.rdi == 5;
    const auto kNow  = split_ns(kWall ? time::RealtimeNanoseconds() : time::MonotonicNanoseconds());
    return write_time_pair(frame.rsi, kNow.seconds, kNow.nanoseconds_past_second, layout);
}

}  // namespace

long long HandleClockGettime(const SyscallFrame& frame) {
    return clock_gettime(frame, arch::abi::kTimespecLayout);
}

long long HandleClockGettime64(const SyscallFrame& frame) {
    return clock_gettime(frame, arch::abi::kTime64Layout);
}

}  // namespace cinux::syscall

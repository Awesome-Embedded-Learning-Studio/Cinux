#include <chrono>

#include "kernel/time/clock.hpp"

// Match the same boot epoch, resolution and wall-clock availability as the
// kernel time syscalls. Neither clock requires libc or a scheduler.
// NOLINTNEXTLINE(bugprone-std-namespace-modification) libstdc++ clock ABI
std::chrono::steady_clock::time_point std::chrono::steady_clock::now() noexcept {
    return time_point{duration_cast<duration>(nanoseconds{cinux::time::MonotonicNanoseconds()})};
}

// NOLINTNEXTLINE(bugprone-std-namespace-modification) libstdc++ clock ABI
std::chrono::system_clock::time_point std::chrono::system_clock::now() noexcept {
    return time_point{duration_cast<duration>(nanoseconds{cinux::time::RealtimeNanoseconds()})};
}

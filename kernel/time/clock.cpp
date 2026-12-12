#include "kernel/time/clock.hpp"

#include "kernel/platform/clock.hpp"
#include "kernel/time/tick.hpp"

namespace cinux::time {

unsigned long long MonotonicNanoseconds() {
    if (const unsigned long long kFine = platform::FineClockNanoseconds(); kFine != 0ULL) {
        return kFine;
    }
    const unsigned long long kTicks = Tick::self().since_boot();
    return kTicks * kTickNanoseconds;
}

unsigned long long RealtimeNanoseconds() {
    return (platform::BootWallSeconds() * 1'000'000'000ULL) + MonotonicNanoseconds();
}

}  // namespace cinux::time

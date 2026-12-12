#include "kernel/platform/clock.hpp"

#include "kernel/arch/x86_64/platform/hpet/hpet.hpp"
#include "kernel/drivers/rtc/rtc.hpp"

namespace cinux::platform {

bool HasFineClock() {
    return driver::Hpet::self().present();
}

/**
 * @brief         The finest monotonic nanoseconds this port can name.
 * @return        Nanoseconds since boot, or 0 when only the coarse
 *                tick remains — the caller falls back to the shared
 *                tick counter.
 * @since         0.1.0
 * @ingroup kernel_platform
 */
unsigned long long FineClockNanoseconds() {
    return HasFineClock() ? driver::Hpet::self().since_boot_ns() : 0ULL;
}

/// Wall seconds at boot from the battery-backed clock, read once.
unsigned long long BootWallSeconds() {
    static const unsigned long long kRead = driver::Rtc::self().now_seconds();
    return kRead;
}

}  // namespace cinux::platform

#include "kernel/platform/clock.hpp"

namespace cinux::platform {

bool HasFineClock() {
    return false;
}

/**
 * @brief         The finest monotonic nanoseconds this port can name.
 * @return        Always 0 — the GPT counter does not yet publish
 *                nanoseconds, so the shared tick counter answers.
 * @since         0.1.0
 * @ingroup kernel_platform
 */
unsigned long long FineClockNanoseconds() {
    return 0ULL;
}

/// No battery-backed clock on this board; the epoch is the boot.
unsigned long long BootWallSeconds() {
    return 0ULL;
}

}  // namespace cinux::platform

#include <bit>
#include <cstdint>
#include <limits>

namespace {

// GCC lowers the bucket policy's __builtin_floor and __builtin_ceil to
// libm on Cortex-A7. Discard binary64 fraction bits without narrowing to
// an integer (a table size can exceed the signed integer range).
static_assert(std::numeric_limits<double>::is_iec559 && sizeof(double) == 8);

double round_integral(double value, bool up) {
    const auto kBits     = std::bit_cast<std::uint64_t>(value);
    const bool kNegative = (kBits >> 63U) != 0;
    const auto kExponent = static_cast<int>((kBits >> 52U) & 0x7ffU) - 1023;
    if (kExponent >= 52 || value == 0.0) {
        return value;
    }
    if (kExponent < 0) {
        if (kNegative) {
            return up ? -0.0 : -1.0;
        }
        return up ? 1.0 : 0.0;
    }
    const auto kMask  = (1ULL << (52U - static_cast<unsigned>(kExponent))) - 1;
    const auto kWhole = std::bit_cast<double>(kBits & ~kMask);
    if ((kBits & kMask) == 0 || kNegative == up) {
        return kWhole;
    }
    return kWhole + (up ? 1.0 : -1.0);
}

}  // namespace

extern "C" double floor(double value) noexcept {
    return round_integral(value, false);
}

extern "C" double ceil(double value) noexcept {
    return round_integral(value, true);
}

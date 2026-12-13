// GCC's integer <format> dispatcher also formats 128-bit integers. Do not
// import host libgcc code compiled with a red zone into a kernel image.
#include <bit>
#include <cstdint>

#include "cinux/assert.hpp"

namespace {
using Wide = __uint128_t;

unsigned width(Wide value) {
    const auto kHigh = static_cast<std::uint64_t>(value >> 64U);
    return kHigh != 0 ? 64U + std::bit_width(kHigh)
                      : std::bit_width(static_cast<std::uint64_t>(value));
}

struct Division {
    Wide quotient;
    Wide remainder;
};

Division divide(Wide value, Wide divisor) {
    cinux::base::safety::Check(divisor != 0, "128-bit division by zero");
    if (value < divisor) {
        return {.quotient = 0, .remainder = value};
    }
    // Align the highest set bits before subtracting, so no intermediate
    // shift can overflow even when the divisor itself occupies 128 bits.
    const auto kShift = width(value) - width(divisor);
    divisor <<= kShift;
    Wide quotient = 0;
    for (Wide bit = Wide{1} << kShift; bit != 0; bit >>= 1U) {
        if (value >= divisor) {
            value -= divisor;
            quotient |= bit;
        }
        divisor >>= 1U;
    }
    return {.quotient = quotient, .remainder = value};
}
}  // namespace

// NOLINTNEXTLINE(readability-identifier-naming,bugprone-reserved-identifier) GCC integer ABI
extern "C" Wide __udivti3(Wide value, Wide divisor) {
    return divide(value, divisor).quotient;
}

// NOLINTNEXTLINE(readability-identifier-naming,bugprone-reserved-identifier) GCC integer ABI
extern "C" Wide __umodti3(Wide value, Wide divisor) {
    return divide(value, divisor).remainder;
}

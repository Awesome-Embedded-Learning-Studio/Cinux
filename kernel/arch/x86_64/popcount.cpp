#include <array>
#include <bit>
#include <cstdint>

namespace {

// GCC lowers std::popcount to the libgcc ABI when POPCNT isn't in the
// target ISA. Compute the byte table at compile time: no CPU extension,
// runtime recursion, or libgcc built for the userspace red zone.
constexpr auto kByteCounts = [] {
    std::array<unsigned char, 256> counts{};
    for (unsigned i = 0; i < counts.size(); ++i) {
        counts[i] = static_cast<unsigned char>(std::popcount(i));
    }
    return counts;
}();

}  // namespace

// NOLINTNEXTLINE(readability-identifier-naming,bugprone-reserved-identifier) compiler ABI
extern "C" int __popcountdi2(std::uint64_t value) {
    int total = 0;
    while (value != 0) {
        total += kByteCounts[value & 0xffU];
        value >>= 8U;
    }
    return total;
}

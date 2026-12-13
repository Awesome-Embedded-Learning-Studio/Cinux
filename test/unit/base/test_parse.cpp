#include <limits>
#include <string>
#include <string_view>

#include "cinux/parse.hpp"
#include "cinux/result.hpp"
#include "framework.hpp"
#include "test_assert.hpp"

namespace {

using cinux::base::KernelError;
using cinux::base::ParseDecimal;
using cinux::base::ParseOctal;
using namespace std::string_view_literals;

TEST("parse: a decimal field must be consumed exactly") {
    ASSERT_EQ(*ParseDecimal("00091"), 91UL);
    for (const auto kField : {""sv, "-1"sv, "+2"sv, " 7"sv, "12 "sv, "1\0"sv, "0x12"sv}) {
        ASSERT_EQ(ParseDecimal(kField).error(), KernelError::kInvalidArgument);
    }
}

TEST("parse: octal fields stop at the first space or NUL") {
    ASSERT_EQ(*ParseOctal({}), 0UL);
    ASSERT_EQ(*ParseOctal("\0\0"sv), 0UL);
    ASSERT_EQ(*ParseOctal(" 012"), 0UL);
    ASSERT_EQ(*ParseOctal("0017\0z"sv), 15UL);
    ASSERT_EQ(*ParseOctal("170 9"), 120UL);
    ASSERT_EQ(ParseOctal("78 ").error(), KernelError::kInvalidArgument);
}

TEST("parse: refuse overflow rather than wrapping to a different identifier") {
    constexpr auto kMax    = std::numeric_limits<unsigned long>::max();
    const auto     kDigits = std::to_string(kMax);
    ASSERT_EQ(*ParseDecimal(kDigits), kMax);
    ASSERT_EQ(ParseDecimal(kDigits + '0').error(), KernelError::kInvalidArgument);
    ASSERT_EQ(ParseOctal("777777777777777777777777").error(), KernelError::kInvalidArgument);
}

}  // namespace

int main() {
    return cinux::test::RunAll();
}

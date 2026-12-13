/**
 * @file    parse.cpp
 * @brief   The reading half of format: text fields back into numbers.
 *
 * @author  Charliechen114514
 * @date    2026-10-07
 * @version 0.1
 * @since   0.1.0
 * @ingroup base_parse
 * @copyright Copyright (c) 2026
 */

#include "cinux/parse.hpp"

#include <charconv>
#include <string_view>
#include <system_error>

#include "cinux/result.hpp"

namespace cinux::base {

namespace {

Result<unsigned long> parse_unsigned(std::string_view field, int radix) {
    if (field.empty()) {
        return KernelError::kInvalidArgument;
    }
    unsigned long value = 0;
    const char* const kBegin  = field.data();
    const char* const kEnd    = kBegin + field.size();
    const auto        kParsed = std::from_chars(kBegin, kEnd, value, radix);
    if (kParsed.ec != std::errc{} || kParsed.ptr != kEnd) {
        return KernelError::kInvalidArgument;
    }
    return value;
}

}  // namespace

Result<unsigned long> ParseOctal(std::string_view field) {
    const auto kDigits = field.substr(0, field.find_first_of(" \0", 0, 2));
    return kDigits.empty() ? Result<unsigned long>{0UL} : parse_unsigned(kDigits, 8);
}

Result<unsigned long> ParseDecimal(std::string_view field) {
    return parse_unsigned(field, 10);
}

}  // namespace cinux::base

/**
 * @file    radix.cpp
 * @brief   Number and pointer conversion helpers of the format engine.
 *
 * @author  Charliechen114514
 * @date    2026-09-25
 * @version 0.1
 * @since   0.1.0
 * @ingroup base_format
 */

#include <stdint.h>

#include "detail.hpp"

namespace cinux::base::format::detail {

namespace {

unsigned radix_for(char conversion) {
    switch (conversion) {
    case 'o':
        return 8U;
    case 'x':
    case 'X':
    case 'p':
        return 16U;
    default:
        return 10U;
    }
}

}  // namespace

TextView FormatNumber(uint64_t value, char conversion, NumberBuffer& buffer) {
    const unsigned    kRadix  = radix_for(conversion);
    const char* const kDigits = conversion == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
    // The signed source arrived as raw bits. Unsigned subtraction works
    // even for INT64_MIN, whose magnitude does not fit in int64_t.
    const bool kNegative = conversion == 'd' && value > INT64_MAX;
    if (kNegative) {
        value = uint64_t{0} - value;
    }

    int start = sizeof(buffer.digits);
    do {
        buffer.digits[--start] = kDigits[value % kRadix];
        value /= kRadix;
    } while (value != 0);

    if (kNegative) {
        buffer.digits[--start] = '-';
    } else if (conversion == 'p') {
        buffer.digits[--start] = 'x';
        buffer.digits[--start] = '0';
    }
    return {.data = buffer.digits + start,
            .length = static_cast<int>(sizeof(buffer.digits)) - start};
}

}  // namespace cinux::base::format::detail

/**
 * @file    detail.hpp
 * @brief   Private buffer formatter shared by the array and variadic callers.
 *
 * @author  Charliechen114514
 * @date    2026-09-25
 * @version 0.1
 * @since   0.1.0
 * @ingroup base_format
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

namespace cinux::base::format::detail {

/** @brief A counted span of characters, not necessarily NUL-terminated. */
struct TextView {
    const char* data;
    int         length;
};

/**
 * @brief Scratch space for one 64-bit conversion.
 *
 * At most 22 octal digits, 20 decimal characters including a possible
 * sign, or 18 characters for a prefixed pointer.
 */
struct NumberBuffer {
    char digits[22];
};

/**
 * @brief   Format a numeric field into the tail of the supplied scratch space.
 * @return  A counted view valid until the next conversion in that buffer.
 */
TextView FormatNumber(uint64_t value, char conversion, NumberBuffer& buffer);

/** @brief Field controls consumed before the conversion character. */
struct FieldSpec {
    int  width;
    bool left_align;
    bool zero_pad;
    int  length;  // 0: none, 1: l, 2: ll, 3: z
};

/**
 * @brief   Consume flags, width and length, leaving the conversion at cursor.
 * @return  The parsed field controls.
 */
FieldSpec ParseFieldSpec(const char*& cursor);

/** @brief Append-only cursor into the caller's output buffer. */
struct BufferSink {
    char*  data;
    size_t capacity;
    size_t position;

    /** @brief Append one character, reserving a byte for the final NUL. */
    void put(char character);
    /** @brief Append a field with its requested padding. */
    void put_field(TextView text, FieldSpec spec);
    /** @brief Append a string, substituting a literal for a null pointer. */
    void put_string(const char* text, FieldSpec spec);
};

/**
 * @brief   Format into a bounded buffer from either argument source.
 * @tparam  Source  ArraySource for all targets, or VaSource on the host.
 */
template <typename Source>
void RunEngine(char* output, size_t capacity, const char* format, Source& args) {
    if (output == nullptr || capacity == 0) {
        return;
    }
    BufferSink sink{.data = output, .capacity = capacity, .position = 0};
    for (const char* cursor = format; *cursor != '\0'; ++cursor) {
        if (*cursor != '%') {
            sink.put(*cursor);
            continue;
        }

        ++cursor;
        FieldSpec  spec  = ParseFieldSpec(cursor);
        const char kSpec = *cursor;
        if (kSpec == '\0') {
            break;
        }

        NumberBuffer buffer;
        switch (kSpec) {
        case '%':
            sink.put('%');
            break;
        case 'c':
            sink.put(args.next_char());
            break;
        case 's':
            sink.put_string(args.next_string(), spec);
            break;
        case 'd': {
            const auto kBits = static_cast<uint64_t>(args.next_signed(spec.length));
            sink.put_field(FormatNumber(kBits, kSpec, buffer), spec);
            break;
        }
        case 'u':
        case 'o':
        case 'x':
        case 'X':
            sink.put_field(FormatNumber(args.next_unsigned(spec.length), kSpec, buffer), spec);
            break;
        case 'p':
            spec.zero_pad = false;
            sink.put_field(FormatNumber(args.next_pointer(), kSpec, buffer), spec);
            break;
        default:
            sink.put('%');
            sink.put(kSpec);
            break;
        }
    }
    output[sink.position] = '\0';
}

}  // namespace cinux::base::format::detail

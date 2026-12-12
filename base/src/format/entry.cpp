/**
 * @file    entry.cpp
 * @brief   Shared field parser, buffer output and array-based format entry.
 *
 * FormatToBuf takes a type-erased Arg array: plain struct passing keeps one
 * calling convention in every world, including -m16 boot, where C variadic
 * slots are unusable (callers and va_arg disagree on slot width there).
 * The host-only variadic sugar lives in entry_variadic.cpp.
 *
 * @author  Charliechen114514
 * @date    2026-09-25
 * @version 0.2
 * @since   0.1.0
 * @ingroup base_format
 */

#include <stddef.h>
#include <stdint.h>

#include <cinux/format.hpp>
#include <cinux/ptr.hpp>

#include "detail.hpp"

namespace cinux::base::format {

namespace detail {

void BufferSink::put(char character) {
    if (position + 1 < capacity) {
        data[position++] = character;
    }
}

void BufferSink::put_field(TextView text, FieldSpec spec) {
    if (!spec.left_align) {
        for (int i = text.length; i < spec.width; ++i) {
            put(spec.zero_pad ? '0' : ' ');
        }
    }
    for (int i = 0; i < text.length; ++i) {
        put(text.data[i]);
    }
    if (spec.left_align) {
        for (int i = text.length; i < spec.width; ++i) {
            put(' ');
        }
    }
}

void BufferSink::put_string(const char* text, FieldSpec spec) {
    const char* const kText = text == nullptr ? "(null)" : text;
    put_field({.data = kText, .length = static_cast<int>(__builtin_strlen(kText))}, spec);
}

FieldSpec ParseFieldSpec(const char*& cursor) {
    FieldSpec spec{};
    while (*cursor == '-' || *cursor == '0') {
        if (*cursor == '-') {
            spec.left_align = true;
        } else {
            spec.zero_pad = true;
        }
        ++cursor;
    }
    while (*cursor >= '0' && *cursor <= '9') {
        spec.width = (spec.width * 10) + (*cursor - '0');
        ++cursor;
    }
    if (*cursor == 'l') {
        ++cursor;
        spec.length = 1;
        if (*cursor == 'l') {
            ++cursor;
            spec.length = 2;
        }
    } else if (*cursor == 'z') {
        ++cursor;
        spec.length = 3;
    }
    return spec;
}

}  // namespace detail

namespace {

class ArraySource {
public:
    explicit ArraySource(ArgsView args) : args_(args) {}

    char next_char() { return static_cast<char>(take()); }

    const char* next_string() { return base::PtrAt<char>(static_cast<unsigned long>(take())); }

    int64_t next_signed(int /*length*/) { return static_cast<int64_t>(take()); }

    uint64_t next_unsigned(int /*length*/) { return take(); }

    uintptr_t next_pointer() { return static_cast<uintptr_t>(take()); }

private:
    uint64_t take() { return position_ < args_.count ? args_.data[position_++].value : 0; }

    ArgsView args_;
    size_t   position_ = 0;
};

}  // namespace

void FormatToBuf(char* out_buffer, size_t buffer_size, const char* format, ArgsView args) {
    ArraySource source(args);
    detail::RunEngine(out_buffer, buffer_size, format, source);
}

}  // namespace cinux::base::format

/**
 * @file    entry_variadic.cpp
 * @brief   Host-only variadic argument source for the format engine.
 *
 * Never link this into -m16 code: the caller and va_arg disagree about
 * argument slot widths there. Boot code uses FormatToBuf in entry.cpp.
 *
 * @author  Charliechen114514
 * @date    2026-09-27
 * @version 0.1
 * @since   0.1.0
 * @ingroup base_format
 */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include <cinux/format.hpp>

#include "detail.hpp"

namespace cinux::base::format {

namespace {

class VaSource {
public:
    explicit VaSource(va_list& args) : args_(args) {}

    char next_char() { return static_cast<char>(va_arg(args_, int)); }

    const char* next_string() { return va_arg(args_, const char*); }

    int64_t next_signed(int length) {
        if (length == 0) {
            return va_arg(args_, int);
        }
        return va_arg(args_, long long);
    }

    uint64_t next_unsigned(int length) {
        if (length == 0) {
            return va_arg(args_, unsigned int);
        }
        return va_arg(args_, unsigned long long);
    }

    uintptr_t next_pointer() { return reinterpret_cast<uintptr_t>(va_arg(args_, void*)); }

private:
    va_list& args_;
};

}  // namespace

void VformatToBuf(char* out_buffer, size_t buffer_size, const char* format, ...) {
    va_list args;
    va_start(args, format);
    VaSource source(args);
    detail::RunEngine(out_buffer, buffer_size, format, source);
    va_end(args);
}

}  // namespace cinux::base::format

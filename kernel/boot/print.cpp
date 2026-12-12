#include "kernel/boot/print.hpp"

#include "kernel/console/console.hpp"

namespace cinux::print::detail {

void EmitArgs(bool newline, const char* fmt, base::format::ArgsView args) {
    char buffer[192];
    base::format::FormatToBuf(buffer, sizeof(buffer), fmt, args);
    console::PutString(buffer, newline);
}

}  // namespace cinux::print::detail

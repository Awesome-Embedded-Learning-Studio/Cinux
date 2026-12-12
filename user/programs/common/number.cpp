#include "output.hpp"

#include "cinux/format.hpp"

namespace user {

namespace {

void put_number(const char* format, cinux::base::format::Arg value) {
    // Both unsigned maximum and signed minimum fit in 20 characters.
    char text[21];
    cinux::base::format::FormatToBuf(text, sizeof(text), format, {.data = &value, .count = 1});
    Put(text);
}

}  // namespace

void PutUnsigned(unsigned long long value) {
    put_number("%llu", cinux::base::format::NumU(value));
}

void PutSigned(long long value) {
    put_number("%lld", cinux::base::format::NumS(value));
}

}  // namespace user

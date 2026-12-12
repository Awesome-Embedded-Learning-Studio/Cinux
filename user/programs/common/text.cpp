#include "output.hpp"

#include "api/syscall.hpp"
#include "cinux/memory.hpp"

namespace user {

void Put(const char* text, unsigned long long descriptor) {
    Write(descriptor, text, cinux::base::StrLength(text, ~0UL));
}

}  // namespace user

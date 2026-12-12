#include <api/syscall.hpp>
#include "common/output.hpp"

namespace {

/// A ret instruction sitting in writable data, right where code does not
/// belong. With the no-execute bit on its leaf, calling this earns a
/// SIGSEGV; without it the call returns and the program says so.
unsigned char g_payload[16] = {0xC3};

}  // namespace

// NOLINTNEXTLINE(readability-identifier-naming)
extern "C" void UserMain() {
    user::Put("[nxdemo] about to call into writable data\n");
    reinterpret_cast<void (*)()>(g_payload)();
    user::Put("[nxdemo] the call returned, data pages still execute\n");
    user::Exit(0);
}

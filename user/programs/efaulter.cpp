#include <api/syscall.hpp>

#include "cinux/ptr.hpp"
#include "common/output.hpp"

namespace {

/// A hole below the user limit with no mapping and no promise; handing
/// it to the kernel must earn an EFAULT answer, not a dead kernel.
constexpr unsigned long long kHoleAddress = 0x7000'0000'0000ULL;

}  // namespace

// NOLINTNEXTLINE(readability-identifier-naming)
extern "C" void UserMain() {
    user::Put("[efaulter] writing four bytes at the hole address\n");
    const long long kAnswer = user::Write(1, cinux::base::PtrAt<const void>(kHoleAddress), 4);
    user::Put("[efaulter] write answered ");
    user::PutSigned(kAnswer);
    user::Put(" (14 is EFAULT, the door apologized)\n");
    user::Exit(kAnswer == -14 ? 0 : 1);
}

#include <api/syscall.hpp>

#include "kernel/syscall/signal.hpp"
#include "common/output.hpp"

namespace {

volatile unsigned long long g_caught = 0;

/// The caught counter lives in the handler and nowhere else; a wrong
/// return path never brings execution back here, so the number below
/// proves the whole trampoline round trip.
void on_usr1(int /*number*/) {
    g_caught = g_caught + 1ULL;
}

}  // namespace

// NOLINTNEXTLINE(readability-identifier-naming)
extern "C" void UserMain() {
    cinux::syscall::SigAction action{};
    action.handler       = reinterpret_cast<unsigned long long>(&on_usr1);
    const long long kSet = user::Sigaction(cinux::syscall::kSigUsr1, &action, nullptr);
    if (kSet != 0) {
        user::Put("[sigcatch] arming the handler refused\n");
        user::Exit(1);
    }

    user::Put("[sigcatch] handler armed without a restorer, kernel trampoline owns the return\n");
    const long long kRaised =
        user::Kill(static_cast<unsigned long long>(user::Getpid()), cinux::syscall::kSigUsr1);
    if (kRaised != 0) {
        user::Put("[sigcatch] raise refused\n");
        user::Exit(1);
    }

    unsigned long long spins = 0;
    while (g_caught == 0 && spins < 800000000ULL) {
        spins++;
    }
    user::Put("[sigcatch] caught ");
    user::PutUnsigned(g_caught);
    user::Put(" after ");
    user::PutUnsigned(spins);
    user::Put(" spins\n");
    user::Exit(g_caught == 1 ? 0 : 2);
}

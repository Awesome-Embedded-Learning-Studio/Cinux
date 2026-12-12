#include <api/syscall.hpp>

#include "kernel/syscall/signal.hpp"
#include "common/output.hpp"

namespace {

void spin(unsigned long long rounds) {
    volatile unsigned long long sink = 0;
    for (unsigned long long index = 0; index < rounds; ++index) {
        sink = sink + 1ULL;
    }
}

[[noreturn]] void child_loop() {
    unsigned long long tick = 0;
    for (;;) {
        tick++;
        user::Put("  [child] tick ");
        user::PutUnsigned(tick);
        user::Put("\n");
        spin(20000000ULL);
    }
}

}  // namespace

// NOLINTNEXTLINE(readability-identifier-naming)
extern "C" void UserMain() {
    const long long kPid = user::Fork();
    if (kPid == 0) {
        child_loop();
    }
    const auto kChild = static_cast<unsigned long long>(kPid);
    user::Put("[parent] child lives as pid ");
    user::PutUnsigned(kChild);
    user::Put("\n");

    user::Setpgid(kChild, kChild);
    user::Put("[parent] child now leads group ");
    user::PutUnsigned(static_cast<unsigned long long>(user::Getpgid(kChild)));
    user::Put("\n");

    user::Put("[parent] kill(child, 0) probe answers ");
    user::PutUnsigned(static_cast<unsigned long long>(user::Kill(kChild, 0)));
    user::Put("\n");

    user::Put("[parent] SIGSTOP goes out; the ticks should fall silent\n");
    user::Kill(kChild, cinux::syscall::kSigStop);
    spin(600000000ULL);

    int             status = 0;
    const long long kProbe = user::Wait4NoHang(-1, &status);
    user::Put("[parent] WNOHANG wait answers ");
    user::PutUnsigned(static_cast<unsigned long long>(kProbe));
    user::Put(" (zero: halted but alive, nothing to reap)\n");

    user::Put("[parent] SIGCONT goes out; the ticks should come back\n");
    user::Kill(kChild, cinux::syscall::kSigCont);
    spin(600000000ULL);

    user::Put("[parent] SIGKILL on the whole group\n");
    user::Kill(static_cast<unsigned long long>(-static_cast<long long>(kChild)),
               cinux::syscall::kSigKill);
    status                  = 0;
    const long long kReaped = user::Wait4(-1, &status);
    user::Put("[parent] wait reaped pid ");
    user::PutUnsigned(static_cast<unsigned long long>(kReaped));
    user::Put(", killed by signal ");
    user::PutUnsigned(static_cast<unsigned long long>(status) & 0xFFULL);
    user::Put("\n");
    user::Exit(0);
}

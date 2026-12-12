#include <api/syscall.hpp>

// NOLINTNEXTLINE(readability-identifier-naming)
extern "C" void UserMain() {
    constexpr char kGreeting[] = "hello from the volume\n";
    user::Write(1, kGreeting, sizeof(kGreeting) - 1);
    user::Exit(42);
}

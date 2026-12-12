#include <api/syscall.hpp>

#include "cinux/format.hpp"
#include "kernel/arch/page.hpp"
#include "kernel/syscall/syscall.hpp"
#include "common/output.hpp"

namespace {

void put_hex(unsigned long long value) {
    char                           text[19];
    const cinux::base::format::Arg kArgs[] = {cinux::base::format::NumU(value)};
    cinux::base::format::FormatToBuf(text, sizeof(text), "0x%016llX",
                                     cinux::base::format::ArgsView::of(kArgs));
    user::Put(text);
}

unsigned long long stack_pointer() {
    unsigned long long rsp;
    asm volatile("mov %%rsp, %0" : "=r"(rsp));
    return rsp;
}

}  // namespace

// NOLINTNEXTLINE(readability-identifier-naming)
extern "C" void UserMain() {
    const unsigned long long kBreak = user::Brk(0);
    const long long kPage = user::Mmap(0, cinux::arch::page::kSize,
                                       cinux::syscall::kProtRead | cinux::syscall::kProtWrite,
                                       cinux::syscall::kMapPrivate | cinux::syscall::kMapAnonymous,
                                       -1, 0);
    user::Put("[aslrdemo] rsp=");
    put_hex(stack_pointer());
    user::Put(" brk=");
    put_hex(kBreak);
    user::Put(" mmap=");
    put_hex(static_cast<unsigned long long>(kPage));
    user::Put(" uid=");
    put_hex(static_cast<unsigned long long>(user::Getuid()));
    user::Put("\n");
    user::Exit(0);
}

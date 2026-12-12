#include <api/syscall.hpp>

#include "cinux/byte_order.hpp"
#include "cinux/memory.hpp"
#include "kernel/syscall/syscall.hpp"
#include "common/output.hpp"

namespace {

constexpr unsigned long long kTcgets      = 0x5401;
constexpr unsigned long long kTcsets      = 0x5402;
constexpr unsigned long      kRecordBytes = 36;
constexpr unsigned long      kLflagAt     = 12;
constexpr unsigned int       kEchoBit     = 0x0008;

long long fetch_flags(unsigned char* record) {  // NOLINT(misc-const-correctness)
    return user::Syscall3(static_cast<unsigned long long>(cinux::syscall::SyscallNr::kIoctl), 0,
                          kTcgets, reinterpret_cast<unsigned long long>(record));
}

long long push_flags(const unsigned char* record) {
    return user::Syscall3(static_cast<unsigned long long>(cinux::syscall::SyscallNr::kIoctl), 0,
                          kTcsets, reinterpret_cast<unsigned long long>(record));
}

}  // namespace

// NOLINTNEXTLINE(readability-identifier-naming)
extern "C" void UserMain() {
    unsigned char record[kRecordBytes] = {};
    if (fetch_flags(record) != 0) {
        user::Put("ttydemo: TCGETS refused\n");
        user::Exit(1);
    }
    user::Put("ttydemo: echo is on, turning it off for the next line\n");

    unsigned char quiet[kRecordBytes] = {};
    cinux::base::CopyBytes(quiet, record, sizeof(quiet));
    const auto kFlags = cinux::base::ReadWord32(quiet, kLflagAt);
    cinux::base::WriteWord32(quiet, kLflagAt, kFlags & ~kEchoBit);
    if (push_flags(quiet) != 0) {
        user::Put("ttydemo: TCSETS refused\n");
        user::Exit(1);
    }

    user::Put("ttydemo: type a secret line, it will not echo: ");
    unsigned char   heard[128] = {};
    const long long kGot       = user::Read(0, heard, sizeof(heard) - 1);
    user::Put("\n");
    user::Put("ttydemo: heard: ");
    if (kGot > 0) {
        user::Write(1, heard, static_cast<unsigned long long>(kGot));
    }
    user::Put("ttydemo: echo restored\n");
    push_flags(record);
    user::Exit(0);
}

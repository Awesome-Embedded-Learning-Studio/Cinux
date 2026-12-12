#include <api/syscall.hpp>
#include "common/output.hpp"

namespace {

/// arch_prctl op: make addr the caller's FS base.
constexpr unsigned long long kArchSetFs = 0x1002;
/// arch_prctl op: report the caller's FS base through addr.
constexpr unsigned long long kArchGetFs = 0x1003;
/// arch_prctl op: make addr the caller's GS base.
constexpr unsigned long long kArchSetGs = 0x1001;
/// arch_prctl op: report the caller's GS base through addr.
constexpr unsigned long long kArchGetGs = 0x1004;

}  // namespace

// NOLINTNEXTLINE(readability-identifier-naming)
extern "C" void UserMain() {
    unsigned long long probe = 0;

    user::Put("[tls] tid=");
    user::PutSigned(user::Gettid());
    user::Put(" pid=");
    user::PutSigned(user::Getpid());
    user::Put("\n");

    unsigned long long join_word = 0;
    user::Put("[tls] set_tid_address answers ");
    user::PutSigned(user::SetTidAddress(reinterpret_cast<unsigned long long>(&join_word)));
    user::Put("\n");

    user::Put("[tls] arch_prctl(SET_FS, mine) answers ");
    user::PutSigned(user::ArchPrctl(kArchSetFs, reinterpret_cast<unsigned long long>(&probe)));
    user::Put("\n");

    user::Put("[tls] arch_prctl(GET_FS) reads ");
    user::PutSigned(user::ArchPrctl(kArchGetFs, reinterpret_cast<unsigned long long>(&probe)));
    user::Put(" base=");
    user::PutSigned(static_cast<long long>(probe & 0x7FFFFFFFFFFFFFFFULL));
    user::Put("\n");

    user::Put("[tls] arch_prctl(SET_FS, non-canonical) answers ");
    user::PutSigned(user::ArchPrctl(kArchSetFs, 0x0000800000000000ULL));
    user::Put(" (negative: the base was refused)\n");

    user::Put("[tls] arch_prctl(SET_GS + GET_GS) answers ");
    user::PutSigned(user::ArchPrctl(kArchSetGs, reinterpret_cast<unsigned long long>(&join_word)));
    user::Put("/");
    user::PutSigned(user::ArchPrctl(kArchGetGs, reinterpret_cast<unsigned long long>(&probe)));
    user::Put(" base=");
    user::PutSigned(static_cast<long long>(probe));
    user::Put("\n");

    user::Put("[tls] alive and addressing through the new FS base\n");
    user::Exit(0);
}

#include <memory>  // IWYU pragma: keep - declares the control block tag
#include <typeinfo>

#if __has_include(<sys/single_threaded.h>)
#    include <sys/single_threaded.h>
// libstdc++ must never take glibc's single-thread fast path for kernel
// reference counts, even before the APs come online.
extern "C" {
char __libc_single_threaded = 0;
}
#endif

// In this -fno-rtti image make_shared's control block recognizes its own
// tag by address. There is no typeid from a second, RTTI-enabled DSO.
// NOLINTNEXTLINE(bugprone-std-namespace-modification,misc-include-cleaner) internal ABI in <memory>
bool std::_Sp_make_shared_tag::_S_eq(const std::type_info& /*other*/) noexcept {
    return false;
}

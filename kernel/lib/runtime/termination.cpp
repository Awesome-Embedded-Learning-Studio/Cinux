#include <cxxabi.h>

#include <cstdlib>  // IWYU pragma: keep - use the port's declaration of abort
#include <exception>

#include "cinux/assert.hpp"
#include "cinux/format.hpp"

// The freestanding library has no process to signal or exception to unwind.
// Use the port's normal kernel diagnostic path, including for invalid dispatch.
void __cxxabiv1::__cxa_pure_virtual() {
    cinux::base::safety::AssertionFailed("pure virtual call");
}

void __cxxabiv1::__cxa_deleted_virtual() {
    cinux::base::safety::AssertionFailed("deleted virtual call");
}

extern "C" void abort() noexcept {
    cinux::base::safety::AssertionFailed("abort");
}

// NOLINTNEXTLINE(bugprone-std-namespace-modification) implementation of the freestanding ABI
void std::terminate() noexcept {
    cinux::base::safety::AssertionFailed("std::terminate");
}

// Stream sentries query this before flushing. A kernel built without
// exception unwinding can never have a propagating exception.
// NOLINTNEXTLINE(bugprone-std-namespace-modification) libstdc++ stream sentry ABI
bool std::uncaught_exception() noexcept {
    return false;
}
// NOLINTNEXTLINE(bugprone-std-namespace-modification) libstdc++ stream sentry ABI
int std::uncaught_exceptions() noexcept {
    return 0;
}

#ifdef _GLIBCXX_VERBOSE_ASSERT
// Use the compiler's declaration and C++ name mangling, not a literal ELF symbol.
// NOLINTNEXTLINE(bugprone-std-namespace-modification) libstdc++ assertion hook
void std::__glibcxx_assert_fail(const char* file, int line, const char* function,
                                const char* condition) noexcept {
    namespace fmt          = cinux::base::format;
    const fmt::Arg kArgs[] = {
        fmt::Str(condition),
        fmt::Str(file),
        fmt::NumS(line),
        fmt::Str(function),
    };
    char message[256];
    fmt::FormatToBuf(message, sizeof(message), "libstdc++ assertion: %s at %s:%d in %s",
                     fmt::ArgsView::of(kArgs));
    cinux::base::safety::AssertionFailed(message);
}
#endif

#pragma once

#include <array>

namespace cinux::test::stdlib {

struct Case {
    const char* name;
    bool (*run)();
};

// Both kernels run these after heap bring-up, without the host C++ runtime.
extern const std::array<Case, 12> kCases;

/// Mount a private RAM filesystem and exercise the standard file streams.
[[nodiscard]] bool FileCases();

/// Requires a running scheduler task, but no timer or secondary CPU.
[[nodiscard]] bool ThreadCases();

}  // namespace cinux::test::stdlib

#include <functional>  // IWYU pragma: keep - ABI declaration of __throw_bad_function_call
#include <new>         // IWYU pragma: keep - ABI declarations of allocation failures
#include <stdexcept>   // IWYU pragma: keep - libstdc++ throw helpers vary by GCC version

#include "cinux/assert.hpp"

// libstdc++'s out-of-line throw helpers must not return a fabricated value
// or unwind through an interrupt frame. Keep the failing operation visible.
// NOLINTBEGIN(bugprone-std-namespace-modification) libstdc++ non-throwing runtime
void std::__throw_bad_cast() {
    cinux::base::safety::AssertionFailed("std::bad_cast");
}

void std::__throw_ios_failure(const char* message) {
    cinux::base::safety::AssertionFailed(message);
}

void std::__throw_ios_failure(const char* message, int /*error*/) {
    cinux::base::safety::AssertionFailed(message);
}

void std::__throw_system_error(int /*error*/) {
    cinux::base::safety::AssertionFailed("std::system_error");
}

void std::__throw_bad_alloc() {
    cinux::base::safety::AssertionFailed("std::bad_alloc");
}

void std::__throw_bad_array_new_length() {
    cinux::base::safety::AssertionFailed("std::bad_array_new_length");
}

void std::__throw_bad_function_call() {
    cinux::base::safety::AssertionFailed("empty std::function");
}

void std::__throw_length_error(const char* operation) {
    cinux::base::safety::AssertionFailed(operation);
}

void std::__throw_logic_error(const char* operation) {
    cinux::base::safety::AssertionFailed(operation);
}

void std::__throw_invalid_argument(const char* operation) {
    cinux::base::safety::AssertionFailed(operation);
}

void std::__throw_out_of_range(const char* operation) {
    cinux::base::safety::AssertionFailed(operation);
}

void std::__throw_out_of_range_fmt(const char* operation, ...) {
    // Never use the library's printf format string as a kernel format.
    cinux::base::safety::AssertionFailed(operation);
}

void std::__throw_runtime_error(const char* operation) {
    cinux::base::safety::AssertionFailed(operation);
}

void std::__throw_overflow_error(const char* operation) {
    cinux::base::safety::AssertionFailed(operation);
}

void std::__throw_range_error(const char* operation) {
    cinux::base::safety::AssertionFailed(operation);
}

void std::__throw_domain_error(const char* operation) {
    cinux::base::safety::AssertionFailed(operation);
}

void std::__throw_underflow_error(const char* operation) {
    cinux::base::safety::AssertionFailed(operation);
}
// NOLINTEND(bugprone-std-namespace-modification)

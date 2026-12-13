#include <array>
#include <iostream>
#include <streambuf>

#include "cinux/result.hpp"
#include "kernel/console/console.hpp"
#include "kernel/fs/devfs/console_node.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/waiter.hpp"

namespace {

class ConsoleOutput final : public std::streambuf {
protected:
    int_type overflow(int_type value) override {
        if (!traits_type::eq_int_type(value, traits_type::eof())) {
            cinux::console::PutChar(traits_type::to_char_type(value));
        }
        return traits_type::not_eof(value);
    }

    int sync() override {
        cinux::console::Flush();
        return 0;
    }
};

class ConsoleInput final : public std::streambuf {
    std::array<char, 128> buffer_{};

protected:
    int_type underflow() override {
        while (cinux::proc::Scheduler::self().current() != nullptr) {
            const auto kInput = cinux::fs::ReadConsole(buffer_.data(), buffer_.size());
            if (kInput.ok()) {
                if (kInput.value() == 0) {
                    break;
                }
                setg(buffer_.data(), buffer_.data(), buffer_.data() + kInput.value());
                return traits_type::to_int_type(*gptr());
            }
            if (kInput.error() != cinux::base::KernelError::kWouldBlock) {
                break;
            }
            cinux::proc::WaitForNextTurn();
        }
        return traits_type::eof();
    }
};

// The image runs these after heap setup, ahead of ordinary user initializers.
// Panic, IRQ and early boot deliberately use the separate stack-only printer.
[[gnu::init_priority(101)]] ConsoleOutput g_output;
[[gnu::init_priority(101)]] ConsoleInput  g_input;
}  // namespace

// NOLINTBEGIN(bugprone-std-namespace-modification) libstdc++ global streams
namespace std {
[[gnu::init_priority(102)]] ostream cout(&g_output);
[[gnu::init_priority(102)]] ostream cerr(&g_output);
[[gnu::init_priority(102)]] ostream clog(&g_output);
[[gnu::init_priority(102)]] istream cin(&g_input);

// On ELF, <iostream> supplies a strong reference to this library anchor.
// NOLINTNEXTLINE(misc-use-internal-linkage,readability-identifier-naming) libstdc++ ELF anchor
void ios_base_library_init() {
    cin.tie(&cout);
    cerr.tie(&cout);
    cerr.setf(ios_base::unitbuf);
}

ios_base::Init::Init() {
    ios_base_library_init();
}
ios_base::Init::~Init() {
    cout.flush();
}
}  // namespace std
// NOLINTEND(bugprone-std-namespace-modification)

namespace {
[[gnu::init_priority(103)]] std::ios_base::Init g_standard_streams;
}

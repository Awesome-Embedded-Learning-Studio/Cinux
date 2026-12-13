#include <atomic>
#include <bits/gthr-default.h>
#include <cerrno>
#include <new>
#include <thread>

#include "cinux/assert.hpp"
#include "cinux/ptr.hpp"
#include "cinux/ref_count.hpp"
#include "cinux/shared.hpp"
#include "kernel/arch/per_cpu.hpp"
#include "kernel/arch/smp_control.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/task.hpp"

namespace cinux::proc {

// Two owners after publication: the native handle (consumed by join or
// detach) and the task. Neither the PID nor the task stack is a join token.
struct ThreadState : base::RefCount<> {
    void* (*invoke)(void*);
    void*             argument;
    void*             result{};
    std::atomic<bool> done{false};

    ThreadState(void* (*entry)(void*), void* arg) : invoke(entry), argument(arg) {}
};

}  // namespace cinux::proc

namespace {

using cinux::proc::Scheduler;
using cinux::proc::ThreadState;

void run_thread() {
    auto& state  = *Scheduler::self().current()->thread;
    state.result = state.invoke(state.argument);
    // The callable (including any captures) is destroyed before publication.
    state.done.store(true, std::memory_order_release);
    state.done.notify_one();
}

}  // namespace

__gthread_t __gthread_self() noexcept {
    const auto* const kTask = Scheduler::self().current();
    if (kTask == nullptr) {
        return reinterpret_cast<__gthread_t>(&cinux::arch::per_cpu::PerCpu::self());
    }
    if (kTask->thread.holds()) {
        return reinterpret_cast<__gthread_t>(kTask->thread.get());
    }
    return reinterpret_cast<__gthread_t>(kTask);
}

int __gthread_yield() noexcept {
    if (Scheduler::self().current() != nullptr) {
        Scheduler::self().yield();
    }
    return 0;
}

int __gthread_create(__gthread_t* handle, void* (*invoke)(void*), void* arg) {
    if (Scheduler::self().current() == nullptr) {
        return EPERM;
    }
    const cinux::base::Shared<ThreadState> kState{new (std::nothrow) ThreadState(invoke, arg)};
    if (!kState.holds()) {
        return EAGAIN;
    }
    auto* const kTask =
        cinux::proc::TaskBuilder{}.set_entry(run_thread).set_name("std::thread").build();
    if (kTask == nullptr) {
        return EAGAIN;
    }
    kTask->thread = kState;
    if (!Scheduler::self().launch(kTask).ok()) {
        return EAGAIN;
    }
    kState->retain();
    *handle = reinterpret_cast<__gthread_t>(kState.get());
    return 0;
}

int __gthread_join(__gthread_t handle, void** result) {
    if (handle == 0 || Scheduler::self().current() == nullptr) {
        return EINVAL;
    }
    if (handle == __gthread_self()) {
        return EDEADLK;
    }
    const cinux::base::Shared<ThreadState> kState{cinux::base::PtrAt<ThreadState>(handle)};
    kState->done.wait(false, std::memory_order_acquire);
    if (result != nullptr) {
        *result = kState->result;
    }
    return 0;
}

int __gthread_detach(__gthread_t handle) {
    if (handle == 0) {
        return EINVAL;
    }
    const cinux::base::Shared<ThreadState> kRelease{cinux::base::PtrAt<ThreadState>(handle)};
    return 0;
}

// NOLINTBEGIN(bugprone-std-namespace-modification) libstdc++ thread ABI
std::thread::_State::~_State() = default;

void std::thread::_M_start_thread(_State_ptr state, void (* /*dependency*/)()) {
    const auto kRun = +[](void* arg) -> void* {
        const _State_ptr kState{static_cast<_State*>(arg)};
        kState->_M_run();
        return nullptr;
    };
    native_handle_type handle{};
    // A second CPU may run and delete the closure before create returns.
    auto* const        kRaw = state.release();
    if (__gthread_create(&handle, kRun, kRaw) != 0) {
        delete kRaw;
        cinux::base::safety::AssertionFailed("std::thread creation failed");
    }
    _M_id = id(handle);
}

void std::thread::join() {
    cinux::base::safety::Check(__gthread_join(native_handle(), nullptr) == 0,
                               "invalid std::thread join");
    _M_id = {};
}

void std::thread::detach() {
    cinux::base::safety::Check(__gthread_detach(native_handle()) == 0,
                               "invalid std::thread detach");
    _M_id = {};
}

unsigned int std::thread::hardware_concurrency() noexcept {
    return cinux::arch::OnlineCpuCount();
}
// NOLINTEND(bugprone-std-namespace-modification)

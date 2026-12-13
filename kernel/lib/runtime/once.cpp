#include <bits/gthr-default.h>
#include <functional>
#include <mutex>
#include <utility>

// GCC's non-TLS call_once path publishes a closure under one temporary
// mutex. Move it to the calling stack and release that mutex *before*
// waiting on the specific flag or running a possibly nested initializer.
namespace {
std::unique_lock<std::mutex>* g_publication{};

std::function<void()> take_invocation() {
    auto call = std::move(std::__once_functor);
    std::exchange(g_publication, nullptr)->unlock();
    return call;
}
}  // namespace

// NOLINTBEGIN(bugprone-std-namespace-modification) non-TLS libstdc++ ABI
std::function<void()> std::__once_functor;

std::mutex& std::__get_once_mutex() {
    static constinit mutex publication;
    return publication;
}

void std::__set_once_functor_lock_ptr(unique_lock<mutex>* lock) {
    g_publication = lock;
}

void std::__once_proxy() {
    take_invocation()();
}
// NOLINTEND(bugprone-std-namespace-modification)

int __gthread_once(__gthread_once_t* flag, void (*function)()) {
    const auto kCall =
        function == &std::__once_proxy ? take_invocation() : std::function<void()>{function};
    if (const int kError = __gthread_mutex_lock(&flag->gate); kError != 0) {
        return kError;
    }
    if (!flag->done) {
        kCall();
        flag->done = true;
    }
    return __gthread_mutex_unlock(&flag->gate);
}

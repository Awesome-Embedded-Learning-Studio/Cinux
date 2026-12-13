// Target backend selected by GCC's <bits/gthr.h>. Keep this leaf independent
// of <atomic>, <memory> and Task: those headers themselves need this interface.
#pragma once

#include <time.h>

#include "cinux/container/self_list.hpp"

#define __GTHREADS       1
#define __GTHREADS_CXX0X 1
#define __GTHREAD_MUTEX_INIT                                                                       \
    {                                                                                              \
    }
#define __GTHREAD_RECURSIVE_MUTEX_INIT                                                             \
    {                                                                                              \
    }
#define __GTHREAD_COND_INIT                                                                        \
    {                                                                                              \
    }
#define __GTHREAD_ONCE_INIT                                                                        \
    {                                                                                              \
    }

namespace cinux::proc {
struct ThreadWait;
}
namespace cinux::runtime {
using WaitQueue = base::container::SelfList<proc::ThreadWait>;
}  // namespace cinux::runtime

using __gthread_t      = __UINTPTR_TYPE__;
using __gthread_time_t = ::timespec;
// Required for the declaration of synchronized_pool_resource. No TLS keys
// are supplied: code demanding a key operation must fail at build time.
using __gthread_key_t  = unsigned;
struct __gthread_mutex_t {
    __gthread_t               owner{};
    cinux::runtime::WaitQueue waiters;
};
struct __gthread_recursive_mutex_t : __gthread_mutex_t {
    unsigned depth{};
};
using __gthread_cond_t = cinux::runtime::WaitQueue;
struct __gthread_once_t {
    __gthread_mutex_t gate;
    bool              done{};
};

inline constexpr int __gthread_active_p() {
    return 1;
}
inline constexpr int __gthread_equal(__gthread_t a, __gthread_t b) {
    return a == b;
}
__gthread_t __gthread_self() noexcept;
int         __gthread_yield() noexcept;
int         __gthread_create(__gthread_t*, void* (*)(void*), void*);
int         __gthread_join(__gthread_t, void**);
int         __gthread_detach(__gthread_t);
int         __gthread_mutex_lock(__gthread_mutex_t*);
int         __gthread_mutex_trylock(__gthread_mutex_t*);
int         __gthread_mutex_unlock(__gthread_mutex_t*);
int         __gthread_mutex_destroy(const __gthread_mutex_t*);
int         __gthread_recursive_mutex_lock(__gthread_recursive_mutex_t*);
int         __gthread_recursive_mutex_trylock(__gthread_recursive_mutex_t*);
int         __gthread_recursive_mutex_unlock(__gthread_recursive_mutex_t*);
int         __gthread_recursive_mutex_destroy(const __gthread_recursive_mutex_t*);
int         __gthread_cond_destroy(const __gthread_cond_t*);
int         __gthread_cond_wait(__gthread_cond_t*, __gthread_mutex_t*);
int __gthread_cond_timedwait(__gthread_cond_t*, __gthread_mutex_t*, const __gthread_time_t*);
int __gthread_cond_signal(__gthread_cond_t*);
int __gthread_cond_broadcast(__gthread_cond_t*);
int __gthread_once(__gthread_once_t*, void (*)());

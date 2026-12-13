#pragma once

// Kernel-only libstdc++ target configuration. The installed x86 headers
// describe glibc, and newlib's ARM headers describe a single-threaded board.
// Both use our bits/gthr-default.h instead. Select it before <bits/version.h>
// computes the header features, including when <atomic> is the first include.
#include <bits/c++config.h>

#ifndef _GLIBCXX_HAS_GTHREADS
#    define _GLIBCXX_HAS_GTHREADS 1
#endif
#ifndef _GLIBCXX_USE_SCHED_YIELD
#    define _GLIBCXX_USE_SCHED_YIELD 1
#endif
// Instantiate the target headers' templates and the target-only numeric
// specializations in bits/locale_facets.h, not extern instantiations in
// a host libstdc++.so (which would also bring in the wrong thread model).
#undef _GLIBCXX_EXTERN_TEMPLATE
// NOLINTNEXTLINE(bugprone-reserved-identifier,readability-identifier-naming) GCC target macro
#define _GLIBCXX_EXTERN_TEMPLATE 0
#undef _GLIBCXX_HAVE_FLOAT128_MATH
#undef _GLIBCXX_NATIVE_THREAD_ID
#undef _GLIBCXX_HAVE_LINUX_FUTEX
#undef _GLIBCXX_HAVE_TLS
#undef _GLIBCXX_USE_NANOSLEEP
// Let libstdc++ implement timed_mutex and shared_mutex with condition variables.
#undef _GTHREAD_USE_MUTEX_TIMEDLOCK
#undef _GLIBCXX_USE_PTHREAD_COND_CLOCKWAIT
#undef _GLIBCXX_USE_PTHREAD_MUTEX_CLOCKLOCK
#undef _GLIBCXX_USE_PTHREAD_RWLOCK_CLOCKLOCK
#undef _GLIBCXX_USE_PTHREAD_RWLOCK_T
#undef _GLIBCXX_HAVE_POSIX_SEMAPHORE

#include <cxxabi.h>

// ARM EABI puts the object before its destructor. Both ports register with
// the same image-scoped LIFO and propagate registration failure to the caller.
extern "C" int __aeabi_atexit(void* object, void (*destroy)(void*), void* image) noexcept {
    return __cxxabiv1::__cxa_atexit(destroy, object, image);
}

# Only the hosted x86 build supplies the lockdep runtime and sanitizer targets.
if(NOT CINUX_ARCHITECTURE STREQUAL "x86_64")
    foreach(check IN ITEMS CINUX_HOST_ASAN CINUX_HOST_TSAN CINUX_LOCKDEP CINUX_UBSAN)
        if(${check})
            message(FATAL_ERROR "${check} is not supported on ${CINUX_ARCHITECTURE}")
        endif()
    endforeach()
    return()
endif()

option(CINUX_HOST_ASAN "Host tests: AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(CINUX_HOST_TSAN "Host tests: ThreadSanitizer (separate from ASan)" OFF)
option(CINUX_LOCKDEP "Check spinlock acquisition order in host and kernel" OFF)
option(CINUX_UBSAN "Kernel: UndefinedBehaviorSanitizer traps" OFF)

if(CINUX_HOST_ASAN AND CINUX_HOST_TSAN)
    message(FATAL_ERROR "ASan/UBSan and TSan require separate build directories")
endif()

add_library(cinux_host_checks INTERFACE)
if(CINUX_HOST_ASAN)
    target_compile_options(cinux_host_checks INTERFACE
        -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -g)
    target_link_options(cinux_host_checks INTERFACE -fsanitize=address,undefined)
elseif(CINUX_HOST_TSAN)
    target_compile_options(cinux_host_checks INTERFACE
        -fsanitize=thread -fno-omit-frame-pointer -g)
    target_link_options(cinux_host_checks INTERFACE -fsanitize=thread)
endif()

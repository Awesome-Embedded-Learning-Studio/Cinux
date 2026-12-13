# GCC's -ffreestanding hides containers, smart pointers and charconv behind
# __STDC_HOSTED__. Use normal C++ headers without builtin libc assumptions.
# This does not link the host runtime: both image link steps use -nostdlib.
# All kernel TUs must see the same headers (ODR). The boot chain is separate.
add_library(cinux_kernel_cxx INTERFACE)
# Select the Cinux GCC thread model only for the kernel, never for the host,
# bootloader, or guest programs (which have their own pthread/libc ABI).
target_include_directories(cinux_kernel_cxx SYSTEM INTERFACE
    $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_SOURCE_DIR}/kernel/lib/runtime/gcc>)
target_compile_options(cinux_kernel_cxx INTERFACE
    $<$<COMPILE_LANGUAGE:CXX>:-fno-builtin>
    # -fno-builtin does not stop glibc headers from redirecting wmemcpy to
    # __wmemcpy_chk in optimized builds. The kernel supplies its own C ABI.
    $<$<COMPILE_LANGUAGE:CXX>:-U_FORTIFY_SOURCE>
    $<$<COMPILE_LANGUAGE:CXX>:-include${CMAKE_SOURCE_DIR}/kernel/lib/runtime/gcc/config.hpp>
    $<$<NOT:$<COMPILE_LANGUAGE:CXX>>:-ffreestanding>
    -fno-exceptions -fno-rtti -fno-pie)

# Non-template algorithms from gcc-mirror/gcc, releases/gcc-14.3.0/libstdc++-v3.
# Keep the upstream paths, licenses and notices. The monotonic resource is
# an extract of src/c++17/memory_resource.cc, not the pthread pool runtime.
# Rebuild with the target ABI rather than linking a host libstdc++.a which
# can use the red zone, unwind exceptions or assume a running libc.
function(cinux_add_kernel_runtime)
    set(upstream "${CMAKE_SOURCE_DIR}/third_party/libstdcxx")
    set(runtime "${CMAKE_SOURCE_DIR}/kernel/lib/runtime")
    add_library(cinux_runtime STATIC
        ${runtime}/chrono.cpp
        ${runtime}/classic.cpp
        ${runtime}/iostream.cpp
        ${runtime}/fstream.cpp
        ${runtime}/lifetime.cpp
        ${runtime}/static_init.cpp
        ${runtime}/termination.cpp
        ${runtime}/thread.cpp
        ${runtime}/synchronization.cpp
        ${runtime}/once.cpp
        ${runtime}/failure.cpp
        ${runtime}/memory_resource.cpp
        ${runtime}/string.cpp
        ${runtime}/wide.cpp
        ${runtime}/shared_ptr.cpp
        ${upstream}/config/locale/generic/numeric_members.cc
        ${upstream}/libsupc++/hash_bytes.cc
        ${upstream}/src/c++98/codecvt.cc
        ${upstream}/src/c++98/ios_locale.cc
        ${upstream}/src/c++98/istream-string.cc
        ${upstream}/src/c++98/locale_facets.cc
        ${upstream}/src/c++11/ctype.cc
        ${upstream}/src/c++11/ios.cc
        ${upstream}/src/c++98/list.cc
        ${upstream}/src/c++98/tree.cc
        ${upstream}/src/c++11/hashtable_c++0x.cc
        ${upstream}/src/c++17/monotonic_buffer_resource.cc)
    # Do not turn a lowering loop inside a C ABI primitive into a recursive
    # call to that same primitive, even with aggressive loop optimization.
    set_property(SOURCE ${CMAKE_SOURCE_DIR}/kernel/lib/mem.cpp
                 ${CMAKE_SOURCE_DIR}/kernel/lib/freestanding.cpp ${runtime}/wide.cpp
                 APPEND PROPERTY COMPILE_OPTIONS -fno-tree-loop-distribute-patterns)
    target_compile_options(cinux_runtime PRIVATE -ffunction-sections -fdata-sections)
    set_target_properties(cinux_runtime PROPERTIES POSITION_INDEPENDENT_CODE OFF)
endfunction()

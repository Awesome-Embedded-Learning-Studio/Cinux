# The demo programs use their own entry point and no hosted runtime.
add_library(user_freestanding INTERFACE)
target_compile_options(user_freestanding INTERFACE
    -ffreestanding
    -fno-exceptions
    -fno-rtti
    -fno-pie
    -fno-stack-protector
    -mcmodel=small
    -mno-red-zone
    -Wall
    -Wextra
    -O2)
target_include_directories(user_freestanding INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/base/include)
target_link_libraries(user_freestanding INTERFACE cinux_generated_headers)
target_link_options(user_freestanding INTERFACE -nostdlib -static -no-pie -Wl,-e,_start -lgcc)

# Keep text and numbers in separate archive members: text-only programs
# need neither the formatter nor its freestanding strlen implementation.
add_library(user_program_support STATIC
    programs/common/text.cpp
    programs/common/number.cpp
    ${CMAKE_SOURCE_DIR}/kernel/lib/freestanding.cpp
    ${CMAKE_SOURCE_DIR}/base/src/format/entry.cpp
    ${CMAKE_SOURCE_DIR}/base/src/format/radix.cpp)
target_link_libraries(user_program_support PUBLIC user_freestanding)

add_library(user_start OBJECT start.S)
target_link_libraries(user_start PRIVATE user_freestanding)

foreach(program IN ITEMS shell hello mapper sigdemo sigcatch nxdemo efaulter
        smepdemo aslrdemo tlsdemo threaddemo ttydemo smpstress)
    add_executable(user_${program} programs/${program}.cpp $<TARGET_OBJECTS:user_start>)
    target_link_libraries(user_${program} PRIVATE user_program_support)
    set_target_properties(user_${program} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/user
        OUTPUT_NAME "${program}.elf")
endforeach()

add_executable(user_ecotest rootfs/ecotest.c)
target_compile_options(user_ecotest PRIVATE -std=gnu17 -O2 -Wall -Wextra -Werror -fno-pie)
# No runpath: the development volume keeps the cross toolchain's glibc in
# /lib, and the guest loader must resolve the host libc the way every
# gcc-built guest program does.
target_link_options(user_ecotest PRIVATE -no-pie
    -Wl,--dynamic-linker=/lib64/ld-linux-x86-64.so.2)
set_target_properties(user_ecotest PROPERTIES OUTPUT_NAME ecotest
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/glibc)

add_subdirectory(examples EXCLUDE_FROM_ALL)

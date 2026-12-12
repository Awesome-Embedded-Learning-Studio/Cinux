set(CINUX_PER_CPU_SLOTS 4)
set(CINUX_BUILDROOT_CONFIG cinux_armv7_defconfig)
set(CINUX_OVERLAY_TARGETS vesper_desk)

# The kernel is freestanding. The separate Linux toolchain builds userland.
set(CINUX_ARM_TOOLCHAIN_PREFIX "" CACHE STRING "ARM compiler prefix (empty = search PATH)")
if(NOT CINUX_ARM_TOOLCHAIN_PREFIX)
    find_program(CINUX_ARM_GCC NAMES arm-none-eabi-gcc arm-none-linux-gnueabihf-gcc
                 arm-linux-gnueabihf-gcc REQUIRED)
    string(REGEX REPLACE "gcc$" "" CINUX_ARM_TOOLCHAIN_PREFIX "${CINUX_ARM_GCC}")
endif()
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR armv7)
set(CMAKE_C_COMPILER "${CINUX_ARM_TOOLCHAIN_PREFIX}gcc")
set(CMAKE_CXX_COMPILER "${CINUX_ARM_TOOLCHAIN_PREFIX}g++")
set(CMAKE_ASM_COMPILER "${CMAKE_C_COMPILER}")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

function(cinux_arch_targets)
    add_subdirectory(kernel/arch/armv7)
    add_custom_target(vesper_desk
        COMMAND bash "${CMAKE_SOURCE_DIR}/scripts/create/build-armv7-vesper-desk.sh"
                "${CMAKE_BINARY_DIR}/armv7-vesper/desk"
        BYPRODUCTS "${CMAKE_BINARY_DIR}/armv7-vesper/desk"
        COMMENT "Cross-compiling the ARM desktop for the Buildroot overlay"
        VERBATIM)
    add_subdirectory(user/rootfs/buildroot)
    include(cmake/qemu/armv7/run.cmake)
endfunction()

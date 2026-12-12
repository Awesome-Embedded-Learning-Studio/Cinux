set(CINUX_PER_CPU_SLOTS 8)
set(CINUX_BUILDROOT_CONFIG cinux_defconfig)
set(CINUX_OVERLAY_TARGETS toolchain_staging vesper_desk)

function(cinux_arch_targets)
    include(cmake/compilers/boot_modes.cmake)
    include(cmake/compilers/kernel_modes.cmake)
    include(cmake/test/kernel_catalog.cmake)
    include(cmake/boot/layout_table.cmake)
    find_package(Threads REQUIRED)

    add_subdirectory(base)
    add_subdirectory(user)
    add_subdirectory(kernel)
    add_subdirectory(kernel/arch/x86_64/boot)

    # Staging tools produce the inputs for the Buildroot overlay.
    include(cmake/rootfs.cmake)
    add_subdirectory(user/rootfs/buildroot)
    # The native test suite boots cinux-boot.img alongside this volume.
    add_dependencies(buildroot_rootfs boot_image)
    include(cmake/qemu/devices.cmake)
    add_subdirectory(test EXCLUDE_FROM_ALL)
    include(cmake/qemu/run.cmake)
endfunction()

set(CINUX_QEMU_PROGRAM qemu-system-x86_64 CACHE STRING "QEMU binary driving Cinux")
set(_slirp_wakeup_default OFF)
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    set(_slirp_wakeup_default ON)
endif()
option(CINUX_QEMU_SLIRP_WAKEUP "Wake the host QEMU main loop after libslirp input"
       ${_slirp_wakeup_default})
set(CINUX_QEMU_COMMAND ${CINUX_QEMU_PROGRAM})
if(CINUX_QEMU_SLIRP_WAKEUP AND CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    add_library(cinux_qemu_slirp_wakeup SHARED EXCLUDE_FROM_ALL
        ${CMAKE_CURRENT_LIST_DIR}/slirp_wakeup.c)
    target_compile_features(cinux_qemu_slirp_wakeup PRIVATE c_std_11)
    target_compile_options(cinux_qemu_slirp_wakeup PRIVATE -Wall -Wextra -Werror)
    target_link_libraries(cinux_qemu_slirp_wakeup PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
    set_target_properties(cinux_qemu_slirp_wakeup PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/host-tools)
    set(CINUX_QEMU_COMMAND ${CINUX_PYTHON_EXECUTABLE}
        ${CMAKE_SOURCE_DIR}/scripts/mcp/qemu_launch.py ${CINUX_QEMU_PROGRAM}
        $<TARGET_FILE:cinux_qemu_slirp_wakeup>)
    add_dependencies(boot_image cinux_qemu_slirp_wakeup)
endif()
function(cinux_export_qemu_args stem)
    string(JOIN "\n" lines ${ARGN})
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/${stem}.txt" CONTENT "${lines}\n")
endfunction()
cinux_export_qemu_args(qemu-command ${CINUX_QEMU_COMMAND})

include("${CMAKE_CURRENT_LIST_DIR}/acceleration.cmake")

# The run targets boot the development volume lightroot writes. Naming a
# different CINUX_QEMU_ROOTFS selects a custom volume, which the card then
# tracks as a plain input instead of building it.
set(CINUX_QEMU_ROOTFS "${CINUX_LIGHTROOT_VOLUME}"
    CACHE FILEPATH "Development volume used by every run target")
set(CINUX_RUN_ROOTFS "${CINUX_LIGHTROOT_VOLUME}")
set(_cinux_rootfs_target lightroot_rootfs)
if(CINUX_QEMU_ROOTFS AND NOT CINUX_QEMU_ROOTFS STREQUAL CINUX_LIGHTROOT_VOLUME)
    set(CINUX_RUN_ROOTFS "${CINUX_QEMU_ROOTFS}")
    set(_cinux_rootfs_target "")
endif()

set(CINUX_QEMU_MEMORY 1024 CACHE STRING "QEMU runtime memory in MiB")
option(CINUX_QEMU_NVME "Attach a scratch NVMe namespace" ON)
if(CINUX_QEMU_NVME)
    set(CINUX_NVME_IMG "${CMAKE_BINARY_DIR}/boot/nvme-scratch.img")
    add_custom_command(OUTPUT "${CINUX_NVME_IMG}"
        COMMAND ${CINUX_PYTHON_EXECUTABLE} "${CMAKE_CURRENT_LIST_DIR}/create_disk.py"
                "${CINUX_NVME_IMG}" 8388608
        DEPENDS "${CMAKE_CURRENT_LIST_DIR}/create_disk.py"
        VERBATIM)
    add_custom_target(qemu_disks DEPENDS "${CINUX_NVME_IMG}")
else()
    add_custom_target(qemu_disks)
endif()
if(TARGET cinux_qemu_slirp_wakeup)
    add_dependencies(qemu_disks cinux_qemu_slirp_wakeup)
endif()

# Select the AHCI payload structurally. A custom development rootfs must not
# change the disk used by kernel or ecosystem tests.
function(cinux_qemu_devices out volume)
    cmake_parse_arguments(ARGS "GUI" "" "" ${ARGN})
    set(devices -accel ${CINUX_QEMU_ACCEL_SELECTED} -cpu ${CINUX_QEMU_CPU} -smp 2)
    if(NOT ARGS_GUI)
        list(APPEND devices -display none)
    endif()
    list(APPEND devices
        -no-reboot
        -device isa-debug-exit,iobase=0xf4,iosize=0x04
        -device ahci,id=sata0
        -drive "format=raw,file=${volume},if=none,id=spare"
        -device ide-hd,drive=spare,bus=sata0.0
        -device qemu-xhci,id=xhci0)
    if(NOT ARGS_GUI)
        list(APPEND devices -device usb-kbd,bus=xhci0.0)
    endif()
    list(APPEND devices
        -device usb-tablet,bus=xhci0.0
        -netdev user,id=net0
        -device e1000,netdev=net0)
    if(CINUX_QEMU_NVME)
        list(APPEND devices
            -drive "format=raw,file=${CINUX_NVME_IMG},if=none,id=nvme_disk"
            -device nvme,drive=nvme_disk,serial=cinux-nvme)
    endif()
    set(${out} "${devices}" PARENT_SCOPE)
endfunction()

cinux_qemu_devices(CINUX_QEMU_DEVICE_ARGS "${CINUX_QEMU_ROOTFS}")
cinux_export_qemu_args(qemu-device-args ${CINUX_QEMU_DEVICE_ARGS})

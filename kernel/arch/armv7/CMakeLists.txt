# armv7 bring-up image: a freestanding Cortex-A7 binary that QEMU's
# mcimx6ul-evk can load with -kernel.
#
# One core, two images. arm_image is the production kernel: the init lane
# and the desktop. arm_selftest is the self-check kernel the arm_boot lane
# boots. The self-check suite and the seated world compile only into the
# second one, so a production boot carries neither their code nor their
# console noise.

cinux_kernel_font(elf32-littlearm arm)

set(ARM_CORE_SOURCES
    start.S
    console_world.cpp
    root_port.cpp
    uart.cpp
    timer.cpp
    gic.cpp
    irq.cpp
    vectors.S
    context_switch.S
    user_entry.S
    faults.cpp
    exception_dispatch.cpp
    frame_bridge.cpp
    signal_frame.cpp
    svc.cpp
    lcdif.cpp
    entropy.cpp
    uart_input.cpp
    ${CMAKE_SOURCE_DIR}/kernel/mm/demand.cpp
    ${CMAKE_SOURCE_DIR}/kernel/loader/loader.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/fd/sys_close.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/fd/sys_lseek.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/path/sys_open.cpp
    ${CMAKE_SOURCE_DIR}/kernel/arch/armv7/fork_resume.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/proc/sys_fork.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/proc/sys_clone.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/proc/sys_wait.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/proc/sys_yield.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/fork.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/clone.cpp
    ${CMAKE_SOURCE_DIR}/kernel/arch/armv7/user_access.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/io/sys_read.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/proc/sys_exec.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/mm/sys_brk.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/mm/sys_mmap.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/mm/sys_mprotect.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/stat/sys_stat.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/stat/sys_stat_record.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/stat/sys_statx.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/ipc/sys_ppoll.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/time/wait_time.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/fault_resolve.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/proc/sys_pgrp.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/ipc/sys_pipe.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/signal/sys_kill.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/signal/sys_signal.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/proc/sys_id.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/system/sys_uname.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/path/sys_getcwd.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/system/sys_getrandom.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/proc/sys_prlimit.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/path/sys_readlink.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/time/sys_itimer.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/io/sys_sendfile.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/mm/sys_msync.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/pipe.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/ipc/sys_eventfd.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/path/sys_openat.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/io/sys_writev.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/proc/sys_set_tid_address.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/system/sys_probe.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/fd/sys_fcntl.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/stat/sys_fstat.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/path/sys_getdents.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/fd/sys_ioctl.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/io/sys_write.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/io/sys_positioned.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/path/sys_utimensat.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/mm/sys_munmap.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/uaccess.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/sys_common.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/path/sys_path.cpp
    ${CMAKE_SOURCE_DIR}/kernel/loader/elf_layout.cpp
    ${CMAKE_SOURCE_DIR}/kernel/loader/entry_picture.cpp
    ${CMAKE_SOURCE_DIR}/kernel/loader/exec_arguments.cpp
    ${CMAKE_SOURCE_DIR}/kernel/loader/interpreter.cpp
    ${CMAKE_SOURCE_DIR}/kernel/loader/program_seat.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/framebuffer/framebuffer.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/device/device.cpp
    platform/serial.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/usb/ehci.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/usb/hcd.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/usb/usb_device.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/usb/usb_keyboard.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/usb/usb_tablet.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/usb/tablet_report.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/usdhc/usdhc.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/block/block_queue.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/block/block_cache.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/ext2/ext2.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/ext2/ext2_layout.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/ext2/ext2_mutation.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/ext2/ext2_write.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/usb/xhci_layout.cpp
    ${CMAKE_SOURCE_DIR}/kernel/console/console.cpp
    ${CMAKE_SOURCE_DIR}/kernel/mm/hardware_frames.cpp
    ${CMAKE_SOURCE_DIR}/kernel/console/font.cpp
    ${CMAKE_SOURCE_DIR}/kernel/console/screen.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/waiter.cpp
    ${CMAKE_SOURCE_DIR}/kernel/mm/kernel_tables.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/block_volume.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/device_tree.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/devfs/console_node.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/devfs/devfs.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/devfs/fb_node.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/devfs/input_node.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/devfs/pty_node.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/input/event_stream.cpp
    fdt.cpp
    firmware.cpp
    assert_hook.cpp
    user_fs.cpp
    user_seat.cpp
    ${CMAKE_SOURCE_DIR}/kernel/mm/pmm.cpp
    ${CMAKE_SOURCE_DIR}/kernel/mm/heap.cpp
    ${CMAKE_SOURCE_DIR}/kernel/mm/heap_runtime.cpp
    ${CMAKE_SOURCE_DIR}/kernel/mm/address_space.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/file_table.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/tty/console_tty.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/tty/pty.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/tty/tty.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/ifaces.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/net_world.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/net/loopback.cpp
    ${CMAKE_SOURCE_DIR}/kernel/time/timer_table.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/arp.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/icmp.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/ipv4.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/net_stack.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/net_layout.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/local_socket.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/socket.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/raw.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/tcp.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/udp.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/file_world.cpp
    ${CMAKE_SOURCE_DIR}/kernel/init/init_thread.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/vfs.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/fs_context.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/permissions.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/credentials.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/file_lock.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/ramfs/ramfs.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/procfs/procfs.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/procfs/procfs_init.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/task.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/scheduler.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/signals.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/signal_trampoline.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/futex.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/ipc/sys_futex.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/task_runtime.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/sched_class.cpp
    ${CMAKE_SOURCE_DIR}/kernel/boot/print.cpp
    ${CMAKE_SOURCE_DIR}/kernel/arch/armv7/platform/clock.cpp
    ${CMAKE_SOURCE_DIR}/kernel/time/clock.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/time/sys_clock.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/path/sys_chdir.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/signal/sys_sigtimedwait.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/path/sys_access.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/ipc/sys_socket.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/proc/sys_exit.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/time/sys_nanosleep.cpp
    ${CMAKE_SOURCE_DIR}/kernel/mm/vma.cpp
    ${CMAKE_SOURCE_DIR}/base/src/parse.cpp
    ${CMAKE_SOURCE_DIR}/base/src/path.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/sync.cpp
    ${CMAKE_SOURCE_DIR}/kernel/lib/mem.cpp
    ${CMAKE_SOURCE_DIR}/kernel/mm/cow.cpp
    cow_release.cpp
    cow_repair.cpp
    ${CMAKE_SOURCE_DIR}/base/src/format/entry.cpp
    ${CMAKE_SOURCE_DIR}/base/src/format/radix.cpp
    ${CMAKE_SOURCE_DIR}/kernel/lib/freestanding.cpp)

add_library(arm_core OBJECT ${ARM_CORE_SOURCES})
# Select the same hard-float multilib at link time. Without these options
# the GCC driver can pull soft-float helpers (e.g. __popcountsi2) into the image.
add_library(arm_compile INTERFACE)
set(arm_abi -mcpu=cortex-a7 -marm -mfloat-abi=hard -mfpu=vfpv4)
target_link_options(arm_compile INTERFACE ${arm_abi})
target_compile_options(arm_compile INTERFACE ${arm_abi}
    -fno-stack-protector
    -O2
    -g)

target_link_libraries(arm_compile INTERFACE cinux_kernel_cxx cinux_warnings cinux_generated_headers)

cinux_add_kernel_runtime()
target_sources(cinux_runtime PRIVATE libc_support.cpp rounding.cpp)
target_link_libraries(cinux_runtime PRIVATE arm_compile)

target_include_directories(arm_compile INTERFACE
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/base/include)

target_link_libraries(arm_core PRIVATE arm_compile)
set_target_properties(arm_core PROPERTIES POSITION_INDEPENDENT_CODE OFF)

# Both images share the core objects and add their own entry and extras.
# ARGN is the list of sources only one image needs.
function(add_arm_image target output_name)
    add_executable(${target}
        kmain.cpp
        vmm_bringup.cpp
        ${ARGN}
        $<TARGET_OBJECTS:arm_core>)

    target_link_libraries(${target} PRIVATE arm_compile cinux_font cinux_runtime gcc)

    target_link_options(${target} PRIVATE
        -nostdlib
        -no-pie
        -T${CMAKE_CURRENT_SOURCE_DIR}/link.ld
        -Wl,--build-id=none
        # The font blob object carries no .note.GNU-stack; state the
        # stack is data explicitly instead of taking a warning per link.
        -Wl,-z,noexecstack
        -Wl,--no-warn-rwx-segments)

    set_target_properties(${target} PROPERTIES
        OUTPUT_NAME "${output_name}"
        SUFFIX ".elf"
        LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/link.ld)
endfunction()

add_arm_image(arm_image arm)
add_arm_image(arm_selftest arm-selftest
    selftest/selfcheck.cpp
    ${CMAKE_SOURCE_DIR}/test/kernel/lib/stdlib_cases.cpp
    ${CMAKE_SOURCE_DIR}/test/kernel/lib/thread_cases.cpp
    ${CMAKE_SOURCE_DIR}/test/kernel/lib/file_cases.cpp
    selftest/devices.cpp
    selftest/task_switch.cpp
    selftest/seat_probe.cpp
    selftest/seat_prog.S)
target_compile_definitions(arm_selftest PRIVATE CINUX_ARM_SELFTEST=1)

# A successful link alone cannot tell whether probes leaked into the init image.
add_test(NAME arm_image_isolation
    COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM}
            -DPRODUCTION=$<TARGET_FILE:arm_image> -DSELFTEST=$<TARGET_FILE:arm_selftest>
            -P ${CMAKE_SOURCE_DIR}/cmake/test/arm_image_isolation.cmake)

# Consumers read the selected file from its producer instead of rebuilding paths.
find_program(CINUX_DTC dtc REQUIRED)
function(add_arm_dtb target source output)
    set(blob "${CMAKE_BINARY_DIR}/${output}")
    add_custom_command(OUTPUT "${blob}"
        COMMAND ${CINUX_DTC} -I dts -O dtb -o "${blob}" "${CMAKE_CURRENT_SOURCE_DIR}/${source}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${source}" VERBATIM)
    add_custom_target(${target} DEPENDS "${blob}")
    set_property(TARGET ${target} PROPERTY CINUX_DTB "${blob}")
endfunction()

add_arm_dtb(arm_dtb qemu.dts armv7-qemu.dtb)
add_arm_dtb(arm_init_dtb qemu-init.dts armv7-init.dtb)
add_arm_dtb(arm_init_gui_dtb qemu-init-gui.dts armv7-init-gui.dtb)
add_arm_dtb(arm_init_gui_trace_dtb qemu-init-gui-trace.dts armv7-init-gui-trace.dtb)
add_dependencies(arm_image arm_init_gui_dtb arm_init_dtb arm_dtb)
add_dependencies(arm_selftest arm_dtb)

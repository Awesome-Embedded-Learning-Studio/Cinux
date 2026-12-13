include("${CMAKE_SOURCE_DIR}/cmake/test/host.cmake")

add_cinux_arch_test(e820)
add_cinux_test(base/format)
add_cinux_test(base/framework)
add_cinux_test(base/result)
add_cinux_arch_test(vesa)
add_cinux_test(base/bits)
add_cinux_test(base/checksum)
add_cinux_test(net/net_layout $<TARGET_OBJECTS:host_net_layout>)
add_cinux_test(net/net_arp $<TARGET_OBJECTS:host_arp> $<TARGET_OBJECTS:host_net_layout>)
add_cinux_test(net/net_stack ${host_loopback_stack})
add_cinux_test(net/net_udp ${host_loopback_stack} $<TARGET_OBJECTS:host_udp>)
add_cinux_test(net/net_tcp ${host_loopback_stack} ${host_tcp})
add_cinux_test(net/net_socket
    $<TARGET_OBJECTS:host_runtime>
    $<TARGET_OBJECTS:host_task>
    $<TARGET_OBJECTS:host_sched_class>
    $<TARGET_OBJECTS:host_vfs>
    $<TARGET_OBJECTS:host_permissions>
    ${host_sockets}
    $<TARGET_OBJECTS:host_loopback>
    ${CMAKE_SOURCE_DIR}/kernel/syscall/time/sys_itimer.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/net_world.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/ipc/sys_socket.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/fd/sys_ioctl.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/tty/tty.cpp
    ${host_paths})
add_cinux_arch_test(gdt)
add_cinux_arch_test(idt)
add_cinux_arch_test(layout)
add_cinux_test(mm/mm_layout)
add_cinux_test(mm/vmm)
add_cinux_test(mm/page)
add_cinux_arch_test(cpu_bits)
add_cinux_arch_test(firmware_config ${CMAKE_SOURCE_DIR}/kernel/arch/x86_64/firmware_config.cpp
                               mock/firmware_config.cpp)
add_cinux_arch_test(extable)
add_cinux_test(base/random)
add_cinux_test(syscall/uaccess
    ${CMAKE_SOURCE_DIR}/kernel/syscall/uaccess.cpp
    ${CMAKE_SOURCE_DIR}/kernel/arch/${CINUX_ARCHITECTURE}/user_access.cpp)
add_cinux_test(proc/sched_row ${host_process})
add_cinux_test(loader/image)
add_cinux_test(base/bitmap)
add_cinux_test(time/time)
add_cinux_test(time/timer $<TARGET_OBJECTS:host_timer>)
add_cinux_test(base/path)
add_cinux_test(base/parse)
add_cinux_test(base/text)
add_cinux_test(drivers/rtc)
add_cinux_arch_test(hpet)
add_cinux_test(drivers/nvme)
add_cinux_arch_test(madt ${CMAKE_SOURCE_DIR}/kernel/arch/x86_64/platform/acpi/madt.cpp)
add_cinux_test(drivers/font)
add_cinux_test(drivers/console)
add_cinux_test(syscall/syscall_face
    ${host_mount}
    ${host_sockets}
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/stat/sys_stat_record.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/system/sys_uname.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/system/sys_capability.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/signal/sys_tgkill.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/fd/sys_close.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/ipc/sys_pipe.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/io/sys_sendfile.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/pipe.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/ramfs/ramfs.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/ipc/sys_epoll.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/ipc/sys_eventfd.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/ipc/sys_ppoll.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/waiter.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/io/sys_read.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/io/sys_write.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/mm/sys_mmap.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/io/sys_pread.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/io/sys_positioned.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/path/sys_utimensat.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/signal/sys_sigtimedwait.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/proc/sys_wait.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/time/wait_time.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/proc/sys_prlimit.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/fd/sys_fcntl.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/ipc/sys_futex.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/path/sys_getdents.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/system/sys_getrandom.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/path/sys_openat.cpp
    ${host_paths}
    ${CMAKE_SOURCE_DIR}/kernel/syscall/io/sys_writev.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/time/sys_clock.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/proc/sys_id.cpp)

add_cinux_test(drivers/keyboard ${CMAKE_SOURCE_DIR}/kernel/drivers/keyboard/scancode.cpp)
add_cinux_test(drivers/input ${CMAKE_SOURCE_DIR}/kernel/drivers/input/event_stream.cpp
                      ${CMAKE_SOURCE_DIR}/kernel/drivers/keyboard/scancode.cpp
                      ${CMAKE_SOURCE_DIR}/kernel/drivers/mouse/mouse_packet.cpp)
target_link_libraries(test_input PRIVATE Threads::Threads)
add_cinux_test(drivers/input_node
    ${host_mount}
    ${CMAKE_SOURCE_DIR}/kernel/drivers/input/event_stream.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/devfs/input_node.cpp
    $<TARGET_OBJECTS:host_devfs>)
add_cinux_arch_test(ps2_controller ${CMAKE_SOURCE_DIR}/kernel/arch/x86_64/platform/ps2/controller.cpp
                             $<TARGET_OBJECTS:host_clock>)
add_cinux_test(mm/pmm ${CMAKE_SOURCE_DIR}/kernel/mm/pmm.cpp)
add_cinux_test(mm/heap ${CMAKE_SOURCE_DIR}/kernel/mm/heap.cpp)
add_cinux_test(time/tick)
target_link_libraries(test_tick PRIVATE Threads::Threads)
add_cinux_test(proc/lockdep ${CMAKE_SOURCE_DIR}/kernel/proc/lockdep.cpp)
add_cinux_test(base/directed_graph)
add_cinux_test(base/static_stack)
add_cinux_test(base/slot_table)
add_cinux_test(base/ref_count)
target_link_libraries(test_ref_count PRIVATE Threads::Threads)
add_cinux_test(proc/context $<TARGET_OBJECTS:host_task>
                        ${CMAKE_SOURCE_DIR}/kernel/fs/file_table.cpp)
add_cinux_test(proc/fpu_gate
    $<TARGET_OBJECTS:host_runtime>
    $<TARGET_OBJECTS:host_sched_class>
    $<TARGET_OBJECTS:host_clock>
    ${CMAKE_SOURCE_DIR}/kernel/proc/fpu_gate.cpp)
set_source_files_properties(unit/proc/test_fpu_gate.cpp PROPERTIES COMPILE_OPTIONS "-mno-sse;-mno-sse2")
add_cinux_test(base/self_list)
add_cinux_test(base/shared)
add_cinux_test(loader/elf ${CMAKE_SOURCE_DIR}/kernel/loader/elf_layout.cpp
                    ${CMAKE_SOURCE_DIR}/kernel/loader/entry_picture.cpp
                    ${CMAKE_SOURCE_DIR}/kernel/loader/exec_arguments.cpp)
add_cinux_test(proc/sync
    $<TARGET_OBJECTS:host_runtime>
    $<TARGET_OBJECTS:host_task>
    $<TARGET_OBJECTS:host_clock>)
add_cinux_test(base/guard)
add_cinux_test(proc/scheduler ${host_process})
target_link_libraries(test_scheduler PRIVATE Threads::Threads)
add_cinux_test(proc/sched_class ${host_process})
add_cinux_test(fs/vfs ${host_mount})
add_cinux_test(fs/devfs
    ${host_mount}
    $<TARGET_OBJECTS:host_devfs>)
add_cinux_test(drivers/device_model
    ${host_mount}
    $<TARGET_OBJECTS:host_devfs>)
add_cinux_test(net/net_loopback $<TARGET_OBJECTS:host_loopback>)
add_cinux_test(drivers/tty ${CMAKE_SOURCE_DIR}/kernel/drivers/tty/tty.cpp)
add_cinux_test(fs/pty ${CMAKE_SOURCE_DIR}/kernel/drivers/tty/pty.cpp
                      ${CMAKE_SOURCE_DIR}/kernel/drivers/tty/tty.cpp)
add_cinux_test(fs/pty_node
    ${host_mount}
    ${CMAKE_SOURCE_DIR}/kernel/drivers/tty/pty.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/tty/tty.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/devfs/pty_node.cpp
    $<TARGET_OBJECTS:host_devfs>
    ${CMAKE_SOURCE_DIR}/kernel/syscall/io/sys_read.cpp
    ${host_paths})
add_cinux_test(fs/procfs
    ${host_mount}
    ${CMAKE_SOURCE_DIR}/kernel/fs/procfs/procfs.cpp)
add_cinux_test(fs/file_table ${CMAKE_SOURCE_DIR}/kernel/fs/file_table.cpp)
target_link_libraries(test_file_table PRIVATE Threads::Threads)
add_cinux_test(fs/flock ${CMAKE_SOURCE_DIR}/kernel/fs/file_lock.cpp)
add_cinux_test(fs/ramfs
    $<TARGET_OBJECTS:host_runtime>
    $<TARGET_OBJECTS:host_task>
    $<TARGET_OBJECTS:host_clock>
    $<TARGET_OBJECTS:host_vfs>
    $<TARGET_OBJECTS:host_permissions>
    ${CMAKE_SOURCE_DIR}/kernel/fs/ramfs/ramfs.cpp)
add_cinux_test(fs/ext2
    $<TARGET_OBJECTS:host_runtime>
    $<TARGET_OBJECTS:host_task>
    $<TARGET_OBJECTS:host_clock>
    $<TARGET_OBJECTS:host_permissions>
    ${CMAKE_SOURCE_DIR}/kernel/fs/ext2/ext2_layout.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/ext2/ext2.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/ext2/ext2_write.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/ext2/ext2_mutation.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/block/block_cache.cpp
    ${CMAKE_SOURCE_DIR}/kernel/drivers/block/block_queue.cpp)
add_cinux_arch_test(pci ${CMAKE_SOURCE_DIR}/kernel/arch/x86_64/platform/pci/pci_layout.cpp)
add_cinux_arch_test(msi_layout ${CMAKE_SOURCE_DIR}/kernel/arch/x86_64/platform/pci/pci_layout.cpp
                            ${CMAKE_SOURCE_DIR}/kernel/arch/x86_64/platform/msi/msi_layout.cpp
                            ${CMAKE_SOURCE_DIR}/kernel/arch/x86_64/platform/msi/msix.cpp)
add_cinux_test(interrupt/irq ${CMAKE_SOURCE_DIR}/kernel/interrupt/irq.cpp)
add_cinux_test(drivers/xhci_layout ${CMAKE_SOURCE_DIR}/kernel/drivers/usb/xhci_layout.cpp
                           ${CMAKE_SOURCE_DIR}/kernel/drivers/usb/tablet_report.cpp)
add_cinux_test(base/async)
add_cinux_test(drivers/ahci ${CMAKE_SOURCE_DIR}/kernel/drivers/ahci/ahci_identify.cpp
                    ${CMAKE_SOURCE_DIR}/kernel/drivers/ahci/ahci_layout.cpp)
add_cinux_test(drivers/block
    $<TARGET_OBJECTS:host_runtime>
    $<TARGET_OBJECTS:host_task>
    $<TARGET_OBJECTS:host_clock>
    ${CMAKE_SOURCE_DIR}/kernel/drivers/block/block_queue.cpp)
add_cinux_test(mm/vma ${CMAKE_SOURCE_DIR}/kernel/mm/vma.cpp)
add_cinux_test(fs/fs_context ${CMAKE_SOURCE_DIR}/kernel/fs/fs_context.cpp)
add_cinux_test(proc/signal
    ${host_process}
    ${CMAKE_SOURCE_DIR}/kernel/syscall/signal/sys_signal.cpp
    $<TARGET_OBJECTS:host_sys_common>)
add_cinux_test(proc/thread_exit ${host_process})
add_cinux_test(debug/kallsyms ${CMAKE_SOURCE_DIR}/kernel/debug/kallsyms.cpp)

add_test(NAME arch_boundary
    COMMAND ${CMAKE_COMMAND}
            -DTEST_DIR=${CMAKE_CURRENT_SOURCE_DIR}
            -DARCH=${CINUX_ARCHITECTURE}
            -P ${CMAKE_SOURCE_DIR}/cmake/test/test_arch_boundary.cmake)

add_test(NAME kernel_image
    COMMAND ${CMAKE_COMMAND}
            -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
            -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/kernel_image
            -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
            -DOBJCOPY=${CMAKE_OBJCOPY}
            -P ${CMAKE_SOURCE_DIR}/cmake/test/test_kernel_image.cmake)

include("${CMAKE_SOURCE_DIR}/cmake/test/kernel.cmake")

set(CINUX_CTEST_JOBS "$ENV{CINUX_CHECK_JOBS}")
if(NOT CINUX_CTEST_JOBS)
    set(CINUX_CTEST_JOBS 2)
endif()

add_custom_target(test_host
    COMMAND ${CMAKE_CTEST_COMMAND} -j ${CINUX_CTEST_JOBS}
            --test-dir ${CMAKE_CURRENT_BINARY_DIR}
            -E ^kernel_test_ --output-on-failure
    DEPENDS ${ALL_HOST_TESTS}
    USES_TERMINAL
    COMMENT "Running host unit tests..."
)

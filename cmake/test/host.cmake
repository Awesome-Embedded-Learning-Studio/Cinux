set(TEST_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/test/framework
    ${CMAKE_SOURCE_DIR}/base/include
    ${CMAKE_SOURCE_DIR}
)

# Each binary keeps its own globals and main, but common code compiles only once.
function(add_host_objects target)
    add_library(${target} OBJECT ${ARGN})
    target_include_directories(${target} PRIVATE ${TEST_INCLUDE_DIRS})
    target_link_libraries(${target} PRIVATE cinux_base cinux_warnings cinux_generated_headers)
endfunction()

add_host_objects(host_framework
    ${CMAKE_SOURCE_DIR}/kernel/boot/print.cpp
    framework/framework.cpp
    framework/assert_host.cpp
    framework/console_host.cpp
    framework/per_cpu_host.cpp
    framework/irq_guard_host.cpp)

add_host_objects(host_runtime
    ${CMAKE_SOURCE_DIR}/kernel/arch/${CINUX_ARCHITECTURE}/signal_frame.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/scheduler.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/futex.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/signals.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/sync.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/lockdep.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/file_table.cpp
    ${CMAKE_SOURCE_DIR}/kernel/mm/vma.cpp
    ${CMAKE_SOURCE_DIR}/kernel/syscall/uaccess.cpp
    ${CMAKE_SOURCE_DIR}/kernel/arch/${CINUX_ARCHITECTURE}/user_access.cpp)

add_host_objects(host_permissions
    ${CMAKE_SOURCE_DIR}/kernel/fs/permissions.cpp
    ${CMAKE_SOURCE_DIR}/kernel/proc/credentials.cpp)

add_host_objects(host_vfs ${CMAKE_SOURCE_DIR}/kernel/fs/vfs.cpp)
add_host_objects(host_task ${CMAKE_SOURCE_DIR}/kernel/proc/task.cpp)
add_host_objects(host_sched_class ${CMAKE_SOURCE_DIR}/kernel/proc/sched_class.cpp)
add_host_objects(host_clock framework/clock_host.cpp)
add_host_objects(host_devfs
    ${CMAKE_SOURCE_DIR}/kernel/drivers/device/device.cpp
    ${CMAKE_SOURCE_DIR}/kernel/fs/devfs/devfs.cpp)
add_host_objects(host_sys_common ${CMAKE_SOURCE_DIR}/kernel/syscall/sys_common.cpp)
add_host_objects(host_sys_path ${CMAKE_SOURCE_DIR}/kernel/syscall/fs/path/sys_path.cpp)
set(host_paths $<TARGET_OBJECTS:host_sys_common> $<TARGET_OBJECTS:host_sys_path>)

# The syscall suite supplies its own loopback, so keep it out of host_sockets.
add_host_objects(host_net_layout ${CMAKE_SOURCE_DIR}/kernel/net/net_layout.cpp)
add_host_objects(host_arp ${CMAKE_SOURCE_DIR}/kernel/net/arp.cpp)
add_host_objects(host_ipv4
    ${CMAKE_SOURCE_DIR}/kernel/net/net_stack.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/ipv4.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/icmp.cpp)
add_host_objects(host_loopback ${CMAKE_SOURCE_DIR}/kernel/drivers/net/loopback.cpp)
add_host_objects(host_udp ${CMAKE_SOURCE_DIR}/kernel/net/udp.cpp)
add_host_objects(host_tcp_transport ${CMAKE_SOURCE_DIR}/kernel/net/tcp.cpp)
add_host_objects(host_timer ${CMAKE_SOURCE_DIR}/kernel/time/timer_table.cpp)
add_host_objects(host_socket_api
    ${CMAKE_SOURCE_DIR}/kernel/net/raw.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/local_socket.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/socket.cpp
    ${CMAKE_SOURCE_DIR}/kernel/net/ifaces.cpp)
set(host_stack $<TARGET_OBJECTS:host_net_layout> $<TARGET_OBJECTS:host_ipv4>)
set(host_loopback_stack ${host_stack} $<TARGET_OBJECTS:host_loopback>)
set(host_tcp $<TARGET_OBJECTS:host_tcp_transport> $<TARGET_OBJECTS:host_timer>)
set(host_sockets ${host_stack} ${host_tcp} $<TARGET_OBJECTS:host_arp>
    $<TARGET_OBJECTS:host_udp> $<TARGET_OBJECTS:host_socket_api>)

# Keep the clock, task and scheduling policy replaceable by individual test doubles.
set(host_process $<TARGET_OBJECTS:host_runtime> $<TARGET_OBJECTS:host_task>
                 $<TARGET_OBJECTS:host_sched_class> $<TARGET_OBJECTS:host_clock>)
set(host_mount ${host_process} $<TARGET_OBJECTS:host_vfs> $<TARGET_OBJECTS:host_permissions>)

function(add_host_test name directory labels)
    add_executable(test_${name} ${directory}/test_${name}.cpp ${ARGN})
    target_include_directories(test_${name} PRIVATE ${TEST_INCLUDE_DIRS})
    target_link_libraries(test_${name} PRIVATE host_framework cinux_base cinux_warnings cinux_generated_headers)
    add_test(NAME ${name} COMMAND test_${name})
    set_tests_properties(${name} PROPERTIES LABELS "${labels}")
    set(ALL_HOST_TESTS ${ALL_HOST_TESTS} test_${name} PARENT_SCOPE)
endfunction()

# Capability tests use neutral headers; only architecture tests may depend on a port.
function(add_cinux_test spec)
    get_filename_component(module "${spec}" DIRECTORY)
    get_filename_component(name "${spec}" NAME)
    add_host_test(${name} unit/${module} "${module};capability" ${ARGN})
    set(ALL_HOST_TESTS ${ALL_HOST_TESTS} PARENT_SCOPE)
endfunction()

function(add_cinux_arch_test name)
    add_host_test(${name} arch/${CINUX_ARCHITECTURE} arch ${ARGN})
    set(ALL_HOST_TESTS ${ALL_HOST_TESTS} PARENT_SCOPE)
endfunction()

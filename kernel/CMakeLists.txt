# The root selects the dedicated ARM build before entering this x86 boot chain.
# Match paths relative to this directory: the checkout itself may live under
# an arch/ directory. GLOB_RECURSE returns the files in lexical order.
file(GLOB_RECURSE CINUX_KERNEL_TREE_SOURCES RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    CONFIGURE_DEPENDS "*.cpp" "*.S")
set(CINUX_KERNEL_PORTABLE_SOURCES ${CINUX_KERNEL_TREE_SOURCES})
# The runtime is a separate archive: only pull in the pieces an image uses.
list(FILTER CINUX_KERNEL_PORTABLE_SOURCES EXCLUDE REGEX "^(arch|lib/runtime)/")
list(REMOVE_ITEM CINUX_KERNEL_PORTABLE_SOURCES kernel.cpp)

# The 16/32-bit boot chain has its own targets and compiler flags.
set(CINUX_KERNEL_ARCH_SOURCES ${CINUX_KERNEL_TREE_SOURCES})
list(FILTER CINUX_KERNEL_ARCH_SOURCES INCLUDE REGEX "^arch/${CINUX_ARCHITECTURE}/")
list(FILTER CINUX_KERNEL_ARCH_SOURCES EXCLUDE REGEX "^arch/${CINUX_ARCHITECTURE}/boot/")

# Packet processing nests on a 16 KiB thread stack. Reject accidental
# connection-control-block temporaries before they corrupt a caller's stack.
set_source_files_properties(net/tcp.cpp
    PROPERTIES COMPILE_OPTIONS "-Wframe-larger-than=4096")

set(CINUX_KERNEL_CORE_SOURCES
    ${CINUX_KERNEL_PORTABLE_SOURCES}
    ${CINUX_KERNEL_ARCH_SOURCES}
    ${CMAKE_SOURCE_DIR}/base/src/format/entry.cpp
    ${CMAKE_SOURCE_DIR}/base/src/format/radix.cpp
    ${CMAKE_SOURCE_DIR}/base/src/parse.cpp
    ${CMAKE_SOURCE_DIR}/base/src/path.cpp)

set(CINUX_KERNEL_NO_SSE_ISLAND
    boot/print.cpp
    arch/x86_64/platform/clock.cpp
    arch/x86_64/popcount.cpp
    arch/x86_64/division.cpp
    time/clock.cpp
    syscall/time/sys_clock.cpp
    arch/x86_64/platform/hpet/hpet.cpp
    lib/mem.cpp
    lib/runtime/chrono.cpp
    lib/runtime/lifetime.cpp
    lib/runtime/termination.cpp
    lib/runtime/static_init.cpp
    lib/runtime/failure.cpp
    lib/runtime/string.cpp
    lib/runtime/wide.cpp
    lib/runtime/shared_ptr.cpp
    lib/runtime/memory_resource.cpp
    arch/x86_64/isr.cpp
    arch/x86_64/exception.cpp
    arch/x86_64/pic.cpp
    arch/x86_64/irq_stubs.cpp
    arch/x86_64/platform/apic/local_apic.cpp
    arch/x86_64/platform/apic/io_apic.cpp
    drivers/usb/xhci.cpp
    drivers/usb/xhci_layout.cpp
    drivers/usb/hcd.cpp
    drivers/usb/usb_device.cpp
    drivers/usb/usb_keyboard.cpp
    drivers/usb/usb_tablet.cpp
    drivers/usb/tablet_report.cpp
    interrupt/irq.cpp
    debug/trace.cpp
    debug/kallsyms.cpp
    debug/panic.cpp
    arch/x86_64/irq_guard.cpp
    proc/task.cpp
    proc/task_runtime.cpp
    proc/scheduler.cpp
    proc/sched_class.cpp
    proc/sync.cpp
    proc/lockdep.cpp
    proc/fpu_gate.cpp
    mm/cow.cpp
    arch/x86_64/cow_resolve.cpp
    mm/demand.cpp
    proc/fault_resolve.cpp
    proc/fork.cpp
    arch/x86_64/fork_resume.cpp)

set_source_files_properties(${CINUX_KERNEL_NO_SSE_ISLAND} PROPERTIES COMPILE_OPTIONS "-mgeneral-regs-only")

function(cinux_kernel_compile_settings name)
    target_link_libraries(${name} PRIVATE cinux_warnings cinux_kernel_flags cinux_generated_headers)
    target_compile_options(${name} PRIVATE -mcmodel=kernel)
    target_include_directories(${name} PRIVATE
        ${CMAKE_SOURCE_DIR}/base/include
        ${CMAKE_SOURCE_DIR})
endfunction()

function(cinux_kernel_link_settings name)
    target_link_options(${name} PRIVATE
        -m64
        -no-pie
        -nostdlib
        -Wl,-T,${CMAKE_SOURCE_DIR}/kernel/arch/x86_64/kernel.ld
        -Wl,--build-id=none
        # The blob objects (font, kallsyms) carry no .note.GNU-stack, so
        # binutils 2.39+ warns an executable stack into every link; the
        # kernel stack is data, never code.
        -Wl,-z,noexecstack
        -Wl,--no-warn-rwx-segments
        -Wl,--gc-sections
        -Wl,-e,KernelEntry)
    set_property(TARGET ${name} APPEND PROPERTY LINK_DEPENDS
        ${CMAKE_SOURCE_DIR}/kernel/arch/x86_64/kernel.ld)
endfunction()

function(cinux_kallsyms_bridge bare_target generated_source)
    add_custom_command(
        OUTPUT ${generated_source}
        COMMAND ${CINUX_PYTHON_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/create/gen_kallsyms.py
                --nm ${CMAKE_NM} --output ${generated_source}
                $<TARGET_FILE:${bare_target}>
        DEPENDS ${bare_target} ${CMAKE_SOURCE_DIR}/scripts/create/gen_kallsyms.py
        VERBATIM)
endfunction()

cinux_kernel_font(elf64-x86-64 i386:x86-64)

cinux_add_kernel_runtime()
cinux_kernel_compile_settings(cinux_runtime)

# Core flags and sources are identical for production and every ktest. Only the
# entry, framework and selected cases see ENTRY_SYMBOL and KTEST_STAGE_*.
add_library(cinux_kernel_core OBJECT ${CINUX_KERNEL_CORE_SOURCES})
set_property(TARGET cinux_kernel_core PROPERTY POSITION_INDEPENDENT_CODE OFF)
cinux_kernel_compile_settings(cinux_kernel_core)

function(add_cinux_image_targets name bin_stem stage)
    set(kallsyms_source ${CMAKE_CURRENT_BINARY_DIR}/${name}_kallsyms.cpp)
    set(extra_args "")
    if(stage)
        set(extra_args EXCLUDE_FROM_ALL)
        string(TOUPPER "${stage}" stage_upper)
    endif()

    # Compile each entry once. The symbol table is the only additional
    # translation unit in the second link.
    add_library(${name}_entry OBJECT ${extra_args} ${ARGN})
    cinux_kernel_compile_settings(${name}_entry)
    target_compile_definitions(${name}_entry PRIVATE ENTRY_SYMBOL=KernelEntry)
    if(stage)
        target_include_directories(${name}_entry PRIVATE ${CMAKE_SOURCE_DIR}/test/framework)
        target_compile_definitions(${name}_entry PRIVATE KTEST_STAGE_${stage_upper})
    endif()

    foreach(target IN ITEMS ${name}_unsym ${name})
        add_executable(${target} ${extra_args}
            $<TARGET_OBJECTS:cinux_kernel_core>
            $<TARGET_OBJECTS:${name}_entry>)
        target_link_libraries(${target} PRIVATE cinux_font cinux_runtime)
        cinux_kernel_link_settings(${target})
    endforeach()
    cinux_kernel_compile_settings(${name})
    cinux_kallsyms_bridge(${name}_unsym ${kallsyms_source})
    target_sources(${name} PRIVATE ${kallsyms_source})

    add_custom_command(
        OUTPUT ${CMAKE_BINARY_DIR}/kernel/${bin_stem}.bin
        COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${name}>
                ${CMAKE_BINARY_DIR}/kernel/${bin_stem}.bin
        COMMAND ${CMAKE_COMMAND}
                -DIMAGE_FILE=${CMAKE_BINARY_DIR}/kernel/${bin_stem}.bin
                -P ${CMAKE_SOURCE_DIR}/cmake/kernel/image_size_check.cmake
        DEPENDS $<TARGET_FILE:${name}>
                ${CMAKE_SOURCE_DIR}/cmake/kernel/image_size_check.cmake
    )

    add_custom_target(${bin_stem}_bin
        DEPENDS ${CMAKE_BINARY_DIR}/kernel/${bin_stem}.bin
    )
endfunction()

add_cinux_image_targets(cinux_kernel kernel "" ${CMAKE_SOURCE_DIR}/kernel/kernel.cpp)

configure_file(${CMAKE_SOURCE_DIR}/cmake/debug/kernel.gdb.in
               ${CMAKE_BINARY_DIR}/kernel.gdb @ONLY)

foreach(ktest IN LISTS CINUX_KTEST_NAMES)
    set(ktest_module "${CINUX_KTEST_${ktest}_MODULE}")
    add_cinux_image_targets(cinux_ktest_${ktest} cinux_ktest_${ktest} ${CINUX_KTEST_${ktest}_STAGE}
        ${CMAKE_SOURCE_DIR}/test/kernel/kernel/test_main.cpp
        ${CMAKE_SOURCE_DIR}/test/framework/framework_kernel.cpp
        ${CMAKE_SOURCE_DIR}/test/kernel/${ktest_module}/test_${ktest}.cpp)
endforeach()

target_sources(cinux_ktest_stdlib_entry PRIVATE
    ${CMAKE_SOURCE_DIR}/test/kernel/lib/file_cases.cpp
    ${CMAKE_SOURCE_DIR}/test/kernel/lib/stdlib_cases.cpp
    ${CMAKE_SOURCE_DIR}/test/kernel/lib/thread_cases.cpp)
target_sources(cinux_ktest_smp_entry PRIVATE ${CMAKE_SOURCE_DIR}/test/kernel/lib/thread_cases.cpp)

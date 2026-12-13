# Expose the generated include directory only to targets using kernel headers.
set(CINUX_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
add_library(cinux_generated_headers INTERFACE)
target_include_directories(cinux_generated_headers INTERFACE "${CINUX_GENERATED_DIR}")

configure_file(kernel/arch/per_cpu_config.hpp.in
    "${CINUX_GENERATED_DIR}/kernel/arch/per_cpu_config.hpp" @ONLY)
set(CINUX_LOCKDEP_BOOL false)
if(CINUX_LOCKDEP)
    set(CINUX_LOCKDEP_BOOL true)
endif()
configure_file(cmake/checks/checks_config.hpp.in
    "${CINUX_GENERATED_DIR}/kernel/proc/checks_config.hpp" @ONLY)

function(cinux_forward_headers group prefix)
    foreach(header IN LISTS ARGN)
        set(backend "kernel/arch/${CINUX_ARCHITECTURE}/${prefix}${header}.hpp")
        if(NOT EXISTS "${CMAKE_SOURCE_DIR}/${backend}")
            message(FATAL_ERROR "Missing ${group} backend: ${backend}")
        endif()
        file(GENERATE OUTPUT "${CINUX_GENERATED_DIR}/cinux/${group}/${header}.hpp"
             CONTENT "#pragma once\n#include \"${backend}\"  // IWYU pragma: export\n")
    endforeach()
endfunction()

cinux_forward_headers(port ""
    abi context cpuid debug_frame firmware halt instructions irq_guard kernel_stack
    page page_entry page_walk_shape per_cpu platform_name random signal_frame
    smp_control space_control space_layout syscall_abi syscall_numbers task_context
    task_switch user_entry)
cinux_forward_headers(platform "platform/" bus firmware interrupt io ps2)

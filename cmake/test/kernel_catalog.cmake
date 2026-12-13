# Each module/name:stage selects test/kernel/<module>/test_<name>.cpp,
# the initialization stage and one image for one or two CPU configurations.
set(CINUX_KTEST_STAGES exceptions irq keyboard mm proc block)
set(CINUX_KTESTS kernel/selfcheck:exceptions drivers/console:exceptions time/tick:irq
    drivers/keyboard:keyboard mm/vmm:mm mm/heap:mm lib/stdlib:proc mm/aspace:mm mm/cow:mm
    mm/tlb_shootdown:proc mm/vma:mm mm/demand:mm loader/loader:mm proc/uaccess:proc proc/sched:proc
    drivers/block:block drivers/block_error:block fs/ext2:block
    fs/vfs_sync:proc
    proc/pipe:proc drivers/tty:keyboard proc/smp:proc proc/smp_pipe:proc
    drivers/xhci:block net/net:block)
set(CINUX_KTESTS_DUAL_CPU block smp smp_pipe tlb_shootdown)

# Parse and validate once before emitting any of the three target families.
set(CINUX_KTEST_NAMES "")
foreach(entry IN LISTS CINUX_KTESTS)
    if(NOT entry MATCHES "^([a-z0-9_]+)/([a-z0-9_]+):([a-z0-9_]+)$")
        message(FATAL_ERROR "Malformed kernel test '${entry}', expected module/name:stage")
    endif()
    set(module "${CMAKE_MATCH_1}")
    set(name "${CMAKE_MATCH_2}")
    set(stage "${CMAKE_MATCH_3}")
    if(name IN_LIST CINUX_KTEST_NAMES)
        message(FATAL_ERROR "Duplicate kernel test name '${name}'")
    endif()
    if(NOT stage IN_LIST CINUX_KTEST_STAGES)
        message(FATAL_ERROR "Unknown kernel test stage '${stage}' in '${entry}'")
    endif()
    list(APPEND CINUX_KTEST_NAMES "${name}")
    set(CINUX_KTEST_${name}_MODULE "${module}")
    set(CINUX_KTEST_${name}_STAGE "${stage}")
endforeach()
foreach(name IN LISTS CINUX_KTESTS_DUAL_CPU)
    if(NOT name IN_LIST CINUX_KTEST_NAMES)
        message(FATAL_ERROR "Unknown dual-CPU kernel test '${name}'")
    endif()
endforeach()

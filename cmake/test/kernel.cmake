# The kernel suite always gets the test fixture, even with a custom run volume.
cinux_qemu_devices(CINUX_KTEST_DEVICE_ARGS "${CINUX_EXT2_KTEST_IMG}")
set(CINUX_KTEST_IMAGE_TARGETS "")
foreach(ktest IN LISTS CINUX_KTEST_NAMES)
    set(ktest_module "${CINUX_KTEST_${ktest}_MODULE}")
    get_target_property(ktest_image boot_ktest_${ktest} CINUX_IMAGE)
    set(ktest_cpus 1 2)
    if(ktest IN_LIST CINUX_KTESTS_DUAL_CPU)
        set(ktest_cpus 2)
    endif()
    foreach(cpus IN LISTS ktest_cpus)
        set(test_name kernel_test_${ktest}_cpu${cpus})
        add_test(NAME ${test_name}
            COMMAND ${CMAKE_COMMAND}
                    "-DQEMU_PROGRAM=${CINUX_QEMU_COMMAND}"
                    "-DQEMU_DEVICE_ARGS=${CINUX_KTEST_DEVICE_ARGS}"
                    -DCPU_COUNT=${cpus}
                    "-DIMAGE_FILE=${ktest_image}"
                    -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/${test_name}
                    -P ${CMAKE_SOURCE_DIR}/cmake/test/run_kernel_tests.cmake)
        set_tests_properties(${test_name} PROPERTIES
            TIMEOUT 120 LABELS "kernel;capability;${ktest_module};cpu${cpus}"
            RESOURCE_LOCK cinux_qemu)
    endforeach()
    list(APPEND CINUX_KTEST_IMAGE_TARGETS boot_ktest_${ktest})
    add_dependencies(boot_ktest_${ktest} ext2_ktest_img)
endforeach()

add_custom_target(test_kernel
    COMMAND ${CMAKE_CTEST_COMMAND} -j 1
            --test-dir ${CMAKE_CURRENT_BINARY_DIR}
            -R ^kernel_test_ --output-on-failure
    DEPENDS ${CINUX_KTEST_IMAGE_TARGETS} qemu_disks
    USES_TERMINAL
    COMMENT "Running kernel tests in QEMU..."
)

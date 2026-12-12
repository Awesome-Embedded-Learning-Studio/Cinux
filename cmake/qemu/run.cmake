# The interactive targets boot one assembled card. A custom volume bypasses
# Buildroot, but still participates in the image's file dependencies.
set(_cinux_boot_dir ${CMAKE_BINARY_DIR}/kernel/arch/x86_64/boot)
add_cinux_layout_image(card_image cinux-x86_64.json
    SOURCES mbr=${_cinux_boot_dir}/mbr.bin
            stage2=${_cinux_boot_dir}/stage2.bin
            kernel=${CMAKE_BINARY_DIR}/kernel/kernel.bin
            volume=${CINUX_QEMU_ROOTFS}
    DEPENDS mbr_bin stage2_size_check kernel_bin)
unset(_cinux_boot_dir)

if(CINUX_QEMU_ROOTFS STREQUAL CINUX_BUILDROOT_VOLUME)
    add_dependencies(card_image buildroot_volume)
endif()
get_target_property(card_path card_image CINUX_IMAGE)
cinux_qemu_devices(console_args "${card_path}")
list(APPEND console_args -m ${CINUX_QEMU_MEMORY}M)
cinux_export_qemu_args(qemu-run-args ${console_args})

cinux_qemu_devices(gui_args "${card_path}" GUI)
list(APPEND gui_args -m ${CINUX_QEMU_MEMORY}M -display gtk,gl=off,zoom-to-fit=on
    -fw_cfg name=opt/cinux/init-env,string=CINUX_SESSION=gui)
cinux_export_qemu_args(qemu-gui-args ${gui_args})

function(cinux_add_run_target name)
    add_custom_target(${name}
        COMMAND ${CINUX_QEMU_COMMAND} ${ARGN}
        DEPENDS card_image qemu_disks
        USES_TERMINAL VERBATIM)
endfunction()

cinux_add_run_target(run ${console_args} -serial stdio)
cinux_add_run_target(run_debug ${console_args} -serial stdio -S -s)
cinux_add_run_target(run_gui ${gui_args} -serial stdio)
cinux_add_run_target(run_gui_debug ${gui_args} -serial stdio -S -s)

# Guest tests boot the kernel-only image and a separate ecosystem volume.
cinux_qemu_devices(eco_args "${CINUX_ECO_VOLUME}")
cinux_export_qemu_args(qemu-eco-args ${eco_args})
get_target_property(boot_image_path boot_image CINUX_IMAGE)
function(cinux_add_guest_test name script)
    add_test(NAME guest_${name}
        COMMAND ${CMAKE_COMMAND} -E env TMPDIR=${CMAKE_BINARY_DIR}
                ${CINUX_PYTHON_EXECUTABLE} ${CMAKE_SOURCE_DIR}/test/${script} ${ARGN})
    set_tests_properties(guest_${name} PROPERTIES
        TIMEOUT 420 LABELS "guest;${name}")
    if(CINUX_QEMU_ACCEL_SELECTED STREQUAL "tcg")
        set_tests_properties(guest_${name} PROPERTIES RESOURCE_LOCK cinux_qemu)
    endif()
endfunction()
cinux_add_guest_test(ecosystem test_ecosystem.py
    --image ${boot_image_path})
cinux_add_guest_test(selfhost test_selfhost.py
    --image ${boot_image_path})
cinux_add_guest_test(net_ping test_net_ping.py
    --image ${boot_image_path}
    --log ${CMAKE_BINARY_DIR}/net-ping.log)
cinux_add_guest_test(net_tcp test_net_tcp.py
    --build-dir ${CMAKE_BINARY_DIR} --log-dir ${CMAKE_BINARY_DIR}/tcp-smoke)
cinux_add_guest_test(desktop test_desktop.py
    --image ${boot_image_path})
add_custom_target(test_guest DEPENDS boot_image eco_img qemu_disks)

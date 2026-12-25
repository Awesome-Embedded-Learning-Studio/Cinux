# QEMU side of the armv7 lane: the interactive run target and the boot check.

find_program(CINUX_ARM_QEMU qemu-system-arm REQUIRED)
set(CINUX_ARM_RUN_SECONDS 55 CACHE STRING "How long the arm_boot check lets QEMU run")
set(CINUX_ARM_DTB_ADDR 0x81000000)

# The run and boot-check targets mount the SD card lightroot assembles from
# the development partition.
set(CINUX_ARM_ROOTFS_VOLUME "${CINUX_LIGHTROOT_VOLUME}")
set(_cinux_arm_rootfs_target lightroot_rootfs)

# Validate the actual arguments, not regex matches in the CMake source.
set(arm_boot_args
    "-DCINUX_PYTHON_EXECUTABLE=${CINUX_PYTHON_EXECUTABLE}"
    "-DQEMU_PROGRAM=${CINUX_ARM_QEMU}"
    "-DIMAGE_FILE=$<TARGET_FILE:arm_selftest>"
    "-DRUN_SECONDS=${CINUX_ARM_RUN_SECONDS}"
    "-DDEVICE_FILE=$<TARGET_PROPERTY:arm_dtb,CINUX_DTB>"
    "-DDEVICE_ADDR=${CINUX_ARM_DTB_ADDR}"
    "-DSD_FILE=${CINUX_ARM_ROOTFS_VOLUME}"
    "-DEXPECTED_BANNER=Cinux armv7: alive on i.MX6ULL"
    "-DEXPECTED_TICK=tick 1"
    "-DEXPECTED_MEMORY=dtb memory 0x80000000"
    "-DEXPECTED_FIRMWARE=firmware init-env console=ttymxc0 seat=dtb"
    "-DEXPECTED_PMM=pmm free pages"
    "-DEXPECTED_SELFCHECK=selfcheck pmm ok"
    "-DEXPECTED_CONSOLE=console up"
    "-DEXPECTED_STATIC_INIT=selfcheck static init ok"
    "-DEXPECTED_HEAP=selfcheck heap ok"
    "-DEXPECTED_PAGED=paged heap live"
    "-DEXPECTED_STDLIB=selfcheck standard library ok"
    "-DEXPECTED_MAP=mapped page ok"
    "-DEXPECTED_CONTEXT=context switch ok"
    "-DEXPECTED_SIGNAL_FRAME=signal frame roundtrip ok"
    "-DEXPECTED_PERCPU=per-cpu ok"
    "-DEXPECTED_CPUID=cpu id ARM C07"
    "-DEXPECTED_PROCCPU=proc cpuinfo"
    "-DEXPECTED_STREAMS=[streams] standard console 42"
    "-DEXPECTED_FILES=selfcheck fstream ok"
    "-DEXPECTED_THREADS=selfcheck standard threads ok"
    "-DEXPECTED_SCHED=sched roundtrip ok"
    "-DEXPECTED_LCDIF=lcdif 640x480 fb"
    "-DEXPECTED_USDHC=usdhc card 4194304 sectors mbr 55AA"
    "-DEXPECTED_USDHC_WRITE=usdhc write readback ok"
    "-DEXPECTED_MMCBLK0=dev mmcblk0 4194304 sectors mbr 55AA"
    "-DEXPECTED_MMCBLK1=mmcblk0 p1 at 2048"
    "-DEXPECTED_EXT2=ext2 mounted, motd is 99 bytes"
    "-DEXPECTED_EHCI=ehci 2184200 rev 100 ports 1, port 1 attached"
    "-DEXPECTED_EHCI_SEATED=ehci device 0627:0001 seated"
    "-DEXPECTED_EHCI_KEYBOARD=ehci keyboard street ok"
    "-DEXPECTED_USBKBD=dev usbkbd seated"
    "-DEXPECTED_FB0=dev fb0 640x480"
    "-DEXPECTED_EVENT0=dev event0 48 bytes"
    "-DEXPECTED_SEATWRITE=[seat] scheduler task writes from user m"
    "-DEXPECTED_SEATOK=sched user seat ok"
    "-DEXPECTED_TEARDOWN=space teardown ok"
    "-DEXPECTED_COW=cow ledger ok"
    "-DEXPECTED_SHARED=shared frame ok"
    "-DEXPECTED_FORKCLONE=fork clone ok"
    "-DEXPECTED_TASKS=two tasks ok"
    "-DEXPECTED_USER=user mode round trip ok"
    "-DEXPECTED_FAULT=data abort at 51000000 status 805 code 2"
    "-DSERIAL_LOG=${CMAKE_BINARY_DIR}/serial-test.log")
set(arm_boot_keys "")
foreach(arg IN LISTS arm_boot_args)
    if(NOT arg MATCHES "^-D([A-Z0-9_]+)=.+$")
        message(FATAL_ERROR "Invalid arm_boot argument: ${arg}")
    endif()
    set(key "${CMAKE_MATCH_1}")
    if(key IN_LIST arm_boot_keys)
        message(FATAL_ERROR "Repeated arm_boot argument: ${key}")
    endif()
    list(APPEND arm_boot_keys "${key}")
endforeach()
add_test(NAME arm_boot COMMAND ${CMAKE_COMMAND} ${arm_boot_args}
    -P "${CMAKE_CURRENT_LIST_DIR}/boot_check.cmake")

add_test(NAME arm_init
    COMMAND ${CMAKE_COMMAND} -E env
            "CINUX_ARM_BUILD=${CMAKE_BINARY_DIR}"
            "CINUX_ARM_RUN_SECONDS=${CINUX_ARM_RUN_SECONDS}"
            "CINUX_PYTHON_EXECUTABLE=${CINUX_PYTHON_EXECUTABLE}"
            "CINUX_ARM_QEMU=${CINUX_ARM_QEMU}"
            "CINUX_ARM_ROOTFS=${CINUX_ARM_ROOTFS_VOLUME}"
            "CINUX_ARM_ROOTFS_TARGET=${_cinux_arm_rootfs_target}"
            bash "${CMAKE_SOURCE_DIR}/scripts/checks/check-armv7-init.sh")
set_tests_properties(arm_init PROPERTIES TIMEOUT 300)

add_test(NAME arm_desk
    COMMAND ${CMAKE_COMMAND} -E env
            "CINUX_ARM_BUILD=${CMAKE_BINARY_DIR}"
            "CINUX_ARM_QEMU=${CINUX_ARM_QEMU}"
            "CINUX_PYTHON_EXECUTABLE=${CINUX_PYTHON_EXECUTABLE}"
            "CINUX_ARM_ROOTFS=${CINUX_ARM_ROOTFS_VOLUME}"
            "CINUX_ARM_ROOTFS_TARGET=${_cinux_arm_rootfs_target}"
            bash "${CMAKE_SOURCE_DIR}/scripts/checks/check-armv7-desk.sh")
set_tests_properties(arm_desk PROPERTIES TIMEOUT 900)
add_test(NAME arm_gui_keyboard
    COMMAND ${CINUX_PYTHON_EXECUTABLE} "${CMAKE_SOURCE_DIR}/test/test_armv7_gui_keyboard.py"
            --build "${CMAKE_BINARY_DIR}" --qemu "${CINUX_ARM_QEMU}"
            --rootfs "${CINUX_ARM_ROOTFS_VOLUME}")
set_tests_properties(arm_gui_keyboard PROPERTIES TIMEOUT 150)

set_tests_properties(arm_boot arm_init arm_desk arm_gui_keyboard PROPERTIES RESOURCE_LOCK cinux_qemu)

add_custom_target(test_arm DEPENDS arm_selftest arm_image arm_init_gui_trace_dtb ${_cinux_arm_rootfs_target})

# An explicitly named custom card replaces the development volume.
set(CINUX_ARM_ROOTFS "" CACHE FILEPATH "Optional custom SD card for the GUI")
if(NOT CINUX_ARM_ROOTFS OR CINUX_ARM_ROOTFS STREQUAL CINUX_LIGHTROOT_VOLUME)
    set(CINUX_ARM_ROOTFS "${CINUX_ARM_ROOTFS_VOLUME}")
endif()
add_custom_target(run
    COMMAND ${CINUX_ARM_QEMU} -M mcimx6ul-evk -kernel $<TARGET_FILE:arm_image>
            -device loader,file=$<TARGET_PROPERTY:arm_init_gui_dtb,CINUX_DTB>,addr=${CINUX_ARM_DTB_ADDR},force-raw=on
            -drive if=sd,format=raw,file=${CINUX_ARM_ROOTFS}
            -display gtk,gl=off -serial stdio -monitor none
            -device usb-kbd,bus=usb-bus.0 -device usb-tablet,bus=usb-bus.1
    DEPENDS arm_image
    USES_TERMINAL
    VERBATIM
    COMMENT "Booting full Cinux on armv7 (GUI desk, console shell on this terminal)")
if(CINUX_ARM_ROOTFS STREQUAL CINUX_ARM_ROOTFS_VOLUME)
    add_dependencies(run ${_cinux_arm_rootfs_target})
endif()

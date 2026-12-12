# The configure-time list is the only registry. Every supplied literal must
# participate in the final verdict, including the legacy EXPECTED banner.
cmake_minimum_required(VERSION 3.20)
if(NOT CINUX_PYTHON_EXECUTABLE)
    find_program(CINUX_PYTHON_EXECUTABLE python3 REQUIRED)
endif()
get_cmake_property(variables VARIABLES)
set(checks "")
foreach(key IN LISTS variables)
    if(key MATCHES "^EXPECTED(_.*)?$")
        if("${${key}}" STREQUAL "")
            message(FATAL_ERROR "Empty boot expectation: ${key}")
        endif()
        list(APPEND checks --expect "${${key}}")
    endif()
endforeach()
if(STDIN_FILE)
    list(APPEND checks --input "${STDIN_FILE}")
    if(DEFINED STDIN_AFTER)
        list(APPEND checks --after "${STDIN_AFTER}")
    endif()
endif()
if(NOT DEFINED USB_DEVICES)
    set(USB_DEVICES -device usb-kbd)
else()
    string(REPLACE ";" " " USB_DEVICES "${USB_DEVICES}")
    separate_arguments(USB_DEVICES UNIX_COMMAND "${USB_DEVICES}")
endif()

math(EXPR timeout "${RUN_SECONDS} + 20")
execute_process(
    COMMAND "${CINUX_PYTHON_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/../../../test/arch/armv7/boot.py"
            --seconds "${timeout}" --log "${SERIAL_LOG}" ${checks} --
            "${QEMU_PROGRAM}" -accel tcg -M mcimx6ul-evk -kernel "${IMAGE_FILE}"
            -device "loader,file=${DEVICE_FILE},addr=${DEVICE_ADDR},force-raw=on"
            -sd "${SD_FILE}" -snapshot -nographic -monitor none ${USB_DEVICES}
    COMMAND_ERROR_IS_FATAL ANY)

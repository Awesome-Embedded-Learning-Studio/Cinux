set(CINUX_QEMU_ACCEL auto CACHE STRING
    "QEMU accelerator: auto, kvm, whpx, hvf or tcg")
set_property(CACHE CINUX_QEMU_ACCEL PROPERTY STRINGS auto kvm whpx hvf tcg)

# Ask this QEMU build which accelerators it can initialise. The answer is a
# configure-time snapshot, so upgrading QEMU needs a reconfigure.
execute_process(
    COMMAND ${CINUX_QEMU_PROGRAM} -accel help
    RESULT_VARIABLE _cinux_accel_help_status
    OUTPUT_VARIABLE _cinux_accel_help
    ERROR_QUIET
    OUTPUT_STRIP_TRAILING_WHITESPACE)

# KVM is listed in -accel help even when /dev/kvm is absent or unreadable,
# so the device check is what actually decides. Windows and macOS hosts
# never pass that check, which is fine: their accelerators are WHPX and HVF.
function(_cinux_qemu_accel_usable accel result)
    set(_usable FALSE)
    if(_cinux_accel_help_status EQUAL 0 AND
       _cinux_accel_help MATCHES "(^|\n)${accel}(\r?\n|$)")
        set(_usable TRUE)
    endif()
    if(_usable AND accel STREQUAL "kvm")
        execute_process(COMMAND test -c /dev/kvm -a -w /dev/kvm
                        RESULT_VARIABLE _cinux_kvm_status ERROR_QUIET)
        if(NOT _cinux_kvm_status EQUAL 0)
            set(_usable FALSE)
        endif()
    endif()
    set(${result} ${_usable} PARENT_SCOPE)
endfunction()

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
    set(_cinux_accel_order whpx tcg)
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
    set(_cinux_accel_order hvf tcg)
else()
    set(_cinux_accel_order kvm tcg)
endif()

set(CINUX_QEMU_ACCEL_SELECTED "")
if(NOT CINUX_QEMU_ACCEL STREQUAL "auto")
    if(NOT CINUX_QEMU_ACCEL MATCHES "^(kvm|whpx|hvf|tcg)$")
        message(FATAL_ERROR
            "CINUX_QEMU_ACCEL=${CINUX_QEMU_ACCEL} is not one of auto, kvm, whpx, hvf, tcg")
    endif()
    _cinux_qemu_accel_usable(${CINUX_QEMU_ACCEL} _cinux_accel_usable)
    if(_cinux_accel_usable)
        set(CINUX_QEMU_ACCEL_SELECTED ${CINUX_QEMU_ACCEL})
    else()
        set(CINUX_QEMU_ACCEL_SELECTED tcg)
        message(WARNING
            "CINUX_QEMU_ACCEL=${CINUX_QEMU_ACCEL} is not usable on this machine; "
            "falling back to tcg (emulated, slow)")
    endif()
else()
    foreach(_cinux_candidate IN LISTS _cinux_accel_order)
        _cinux_qemu_accel_usable(${_cinux_candidate} _cinux_accel_usable)
        if(_cinux_accel_usable)
            set(CINUX_QEMU_ACCEL_SELECTED ${_cinux_candidate})
            break()
        endif()
    endforeach()
    if(CINUX_QEMU_ACCEL_SELECTED STREQUAL "")
        set(CINUX_QEMU_ACCEL_SELECTED tcg)
    endif()
endif()

# Hardware accelerators execute the guest on the real CPU; WHPX and TCG must
# describe a CPU model instead of borrowing the host one. WHPX on real Windows
# aborts with "Unexpected VP exit code 4" when the guest runs with -cpu max
# (seen with QEMU 11.0.1, msys2 build), so keep a conservative model there.
if(CINUX_QEMU_ACCEL_SELECTED STREQUAL "kvm" OR
   CINUX_QEMU_ACCEL_SELECTED STREQUAL "hvf")
    set(CINUX_QEMU_CPU host)
elseif(CINUX_QEMU_ACCEL_SELECTED STREQUAL "whpx")
    set(CINUX_QEMU_CPU qemu64)
else()
    set(CINUX_QEMU_CPU max)
endif()
if(CINUX_QEMU_ACCEL STREQUAL "auto" AND
   CINUX_QEMU_ACCEL_SELECTED STREQUAL "tcg")
    message(STATUS
        "QEMU acceleration: no hardware accelerator usable on ${CMAKE_HOST_SYSTEM_NAME}, "
        "falling back to tcg (emulated, slow)")
else()
    message(STATUS
        "QEMU acceleration: ${CINUX_QEMU_ACCEL_SELECTED} (-cpu ${CINUX_QEMU_CPU})")
endif()

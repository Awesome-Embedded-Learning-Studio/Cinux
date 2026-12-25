# lightroot builds the Cinux development volume: boot/native-build.ext2 on
# x86_64, the same file name as an assembled SD card on armv7.
#
# lightroot carries only the generic parts: BusyBox and its Buildroot patch
# set, the Bootlin toolchain recipes, the ext2 writer and the hook runner.
# Everything that knows Cinux's layout (the skeleton, the development layer
# generator, the sector marker, the armv7 link address) lives in Cinux.

set(CINUX_LIGHTROOT "${CMAKE_SOURCE_DIR}/third_party/lightroot" CACHE PATH
    "LightRoot source checkout (defaults to the submodule)")
if(NOT EXISTS "${CINUX_LIGHTROOT}/CMakeLists.txt")
    message(FATAL_ERROR
        "lightroot is missing at ${CINUX_LIGHTROOT} "
        "(run git submodule update --init --recursive, or set CINUX_LIGHTROOT)")
endif()
set(CINUX_OVERLAY_GENERATOR "${CMAKE_SOURCE_DIR}/user/rootfs/prepare.py" CACHE FILEPATH
    "Cinux development layer generator")
set(CINUX_OVERLAY_OUTPUT "overlay" CACHE STRING
    "Generator output relative to its private build directory")
if(NOT CINUX_OVERLAY_OUTPUT OR IS_ABSOLUTE "${CINUX_OVERLAY_OUTPUT}" OR
   CINUX_OVERLAY_OUTPUT MATCHES "(^|/)[.][.]?(/|$)|//|/$")
    message(FATAL_ERROR "Expected a normalized relative CINUX_OVERLAY_OUTPUT")
endif()
set(CINUX_LIGHTROOT_LANE "${CMAKE_CURRENT_SOURCE_DIR}")
if(CINUX_LIGHTROOT STREQUAL "${CMAKE_SOURCE_DIR}/third_party/lightroot")
    set(CINUX_LIGHTROOT_BINARY_DIR "${CMAKE_BINARY_DIR}/third_party/lightroot")
else()
    string(SHA256 _checkout "${CINUX_LIGHTROOT}")
    string(SUBSTRING "${_checkout}" 0 12 _checkout)
    set(CINUX_LIGHTROOT_BINARY_DIR "${CMAKE_BINARY_DIR}/lightroot/host-${_checkout}")
endif()
set(CINUX_LIGHTROOT_VOLUME "${CMAKE_BINARY_DIR}/boot/native-build.ext2")
# Filled into the architecture profile.
set(CINUX_SOURCE "${CMAKE_SOURCE_DIR}")
set(CINUX_BINARY_DIR "${CMAKE_BINARY_DIR}")
# Archives land beside the Buildroot downloads, shared by every build directory.
set(CINUX_LIGHTROOT_CACHE "${CMAKE_SOURCE_DIR}/.cache/rootfs/lightroot")
set(CINUX_LIGHTROOT_JOBS 4 CACHE STRING "Parallel jobs for lightroot native packages")
# lightroot stages its scratch space next to its output and refuses to replace
# an output that already exists. The overlay hook requires that scratch space
# to lie outside both the source and the build tree, so the default lives in
# the user's cache directory, one subdirectory per build directory.
set(CINUX_LIGHTROOT_OUT_DIR "$ENV{HOME}/.cache/cinux/lightroot" CACHE PATH
    "Parent of lightroot's output directories, kept outside the source and build trees")
file(REAL_PATH "${CINUX_LIGHTROOT_OUT_DIR}" CINUX_LIGHTROOT_OUT_DIR)
get_filename_component(_lightroot_build_name "${CMAKE_BINARY_DIR}" NAME)
set(CINUX_LIGHTROOT_OUT "${CINUX_LIGHTROOT_OUT_DIR}/${_lightroot_build_name}/${CINUX_ARCHITECTURE}")

# Fails at configure time with the reason, instead of deep inside the overlay hook.
function(cinux_lightroot_check_outside tree)
    file(RELATIVE_PATH _inside "${tree}" "${CINUX_LIGHTROOT_OUT_DIR}")
    if(NOT IS_ABSOLUTE "${_inside}" AND NOT _inside MATCHES "^\\.\\.($|/)")
        message(FATAL_ERROR
            "CINUX_LIGHTROOT_OUT_DIR '${CINUX_LIGHTROOT_OUT_DIR}' is inside ${tree}; "
            "lightroot's scratch space must stay outside the source and build trees")
    endif()
endfunction()
if(NOT CINUX_LIGHTROOT_JOBS MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "CINUX_LIGHTROOT_JOBS must be a positive integer")
endif()
cinux_lightroot_check_outside("${CMAKE_SOURCE_DIR}")
cinux_lightroot_check_outside("${CMAKE_BINARY_DIR}")

# lightroot is run from its build tree; nothing installs it. Its header-only
# dependencies (spdlog, nlohmann json, toml++) are fetched by its own configure
# step, so the first build needs network access to GitHub.
set(_lightroot_binary "${CINUX_LIGHTROOT_BINARY_DIR}/lightroot")

# A submodule bump must reach the binary: the build follows lightroot's
# sources rather than a stamp, and the volume follows the binary's time.
file(GLOB_RECURSE CINUX_LIGHTROOT_SOURCES CONFIGURE_DEPENDS
    "${CINUX_LIGHTROOT}/src/*" "${CINUX_LIGHTROOT}/cmake/*")
add_custom_command(
    OUTPUT "${_lightroot_binary}"
    COMMAND ${CMAKE_COMMAND} -S "${CINUX_LIGHTROOT}" -B "${CINUX_LIGHTROOT_BINARY_DIR}"
            "-G${CMAKE_GENERATOR}" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
    COMMAND ${CMAKE_COMMAND} --build "${CINUX_LIGHTROOT_BINARY_DIR}"
    DEPENDS ${CINUX_LIGHTROOT_SOURCES} "${CINUX_LIGHTROOT}/CMakeLists.txt"
    COMMENT "Building the LightRoot host tool from ${CINUX_LIGHTROOT}"
    USES_TERMINAL VERBATIM)
add_custom_target(lightroot DEPENDS "${_lightroot_binary}")

# BusyBox reads CONFIG_EXTRA_* from the selected .config. The armv7 loader
# requires a different address than Linux, even with the same Bootlin SDK.
set(_busybox_config "${CMAKE_SOURCE_DIR}/user/rootfs/busybox.config")
set(CINUX_LIGHTROOT_BUSYBOX_CONFIG "${_busybox_config}")
if(CINUX_ARCHITECTURE STREQUAL "armv7")
    set(_sd_layout "${CMAKE_SOURCE_DIR}/scripts/create/meta/cinux-sdcard-armv7.json")
    file(READ "${_sd_layout}" _card)
    string(JSON _size GET "${_card}" size_bytes)
    string(JSON _count LENGTH "${_card}" entries)
    math(EXPR _last "${_count} - 1")
    foreach(_index RANGE ${_last})
        string(JSON _kind GET "${_card}" entries ${_index} kind)
        if(_kind STREQUAL "mbr")
            string(JSON _start GET "${_card}" entries ${_index} partition start_lba)
            break()
        endif()
    endforeach()
    math(EXPR _bytes "${_size} - ${_start} * 512")
    math(EXPR _remainder "${_bytes} % 1048576")
    if(_bytes LESS_EQUAL 0 OR _remainder)
        message(FATAL_ERROR "Expected an ARM SD partition sized in whole MiB")
    endif()
    math(EXPR CINUX_LIGHTROOT_PARTITION_MIB "${_bytes} / 1048576")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_busybox_config}")
    file(READ "${_busybox_config}" _config)
    set(_CFLAGS "-mcpu=cortex-a7 -mfpu=vfpv4-d16 -mfloat-abi=hard")
    set(_LDFLAGS "-Wl,-Ttext-segment=0x40010000")
    foreach(_kind CFLAGS LDFLAGS)
        set(_key "CONFIG_EXTRA_${_kind}")
        if(NOT _config MATCHES "\n${_key}=\"\"\n")
            message(FATAL_ERROR "Expected an empty ${_key} in ${_busybox_config}")
        endif()
        string(REPLACE "\n${_key}=\"\"\n" "\n${_key}=\"${_${_kind}}\"\n" _config "${_config}")
    endforeach()
    set(CINUX_LIGHTROOT_BUSYBOX_CONFIG "${CMAKE_BINARY_DIR}/lightroot/busybox-armv7.config")
    file(CONFIGURE OUTPUT "${CINUX_LIGHTROOT_BUSYBOX_CONFIG}" CONTENT "@_config@" @ONLY)
    # The bare partition lightroot writes is only an input of the SD card.
    set(CINUX_LIGHTROOT_PARTITION "${CMAKE_BINARY_DIR}/boot/armv7-partition.ext2")
    set(_overlay_files "${CMAKE_BINARY_DIR}/armv7-vesper/desk")
    foreach(_seed motd.txt zh.txt zh_ascii.txt)
        list(APPEND _overlay_files "${CMAKE_SOURCE_DIR}/scripts/create/ext2_seed/${_seed}")
    endforeach()
else()
    set(_overlay_files "${CINUX_TOOLCHAIN_STAGING}/hello.s" "${CINUX_VESPER_DESK}")
    set(CINUX_LIGHTROOT_PARTITION "${CINUX_LIGHTROOT_VOLUME}")
    # The development layer seats the host's shared libraries at their host
    # paths, and the validator searches every directory they land in. Debian
    # style hosts keep them in a multiarch directory named after the
    # compiler's target; elsewhere that directory does not exist and the
    # validator simply finds nothing there.
    set(CINUX_LIBRARY_DIRS "/usr/lib" "/lib" "/lib64")
    if(DEFINED ENV{CINUX_GCC_BIN})
        set(_host_gcc "$ENV{CINUX_GCC_BIN}")
    else()
        set(_host_gcc gcc)
    endif()
    execute_process(COMMAND "${_host_gcc}" -dumpmachine
        OUTPUT_VARIABLE _host_triplet OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(_host_triplet)
        list(APPEND CINUX_LIBRARY_DIRS "/lib/${_host_triplet}" "/usr/lib/${_host_triplet}")
    endif()
    execute_process(COMMAND "${_host_gcc}" -print-file-name=libgcc_s.so.1
        OUTPUT_VARIABLE _host_libgcc OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(IS_ABSOLUTE "${_host_libgcc}")
        get_filename_component(_gcc_lib_real "${_host_libgcc}" REALPATH)
        get_filename_component(_gcc_lib_dir "${_gcc_lib_real}" DIRECTORY)
        list(APPEND CINUX_LIBRARY_DIRS "${_gcc_lib_dir}")
    endif()
    list(REMOVE_DUPLICATES CINUX_LIBRARY_DIRS)
    list(TRANSFORM CINUX_LIBRARY_DIRS PREPEND "\"")
    list(TRANSFORM CINUX_LIBRARY_DIRS APPEND "\"")
    string(JOIN ", " CINUX_LIBRARY_DIRS_TOML ${CINUX_LIBRARY_DIRS})
endif()

# Cinux-side files the overlay generator reads. The boot config it merges is
# Cinux's wherever the generator itself lives.
file(GLOB_RECURSE CINUX_OVERLAY_INPUTS CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/user/rootfs/overlay/*")
list(APPEND CINUX_OVERLAY_INPUTS
    "${CINUX_OVERLAY_GENERATOR}" "${CINUX_LIGHTROOT_BUSYBOX_CONFIG}" ${_overlay_files})
set(CINUX_LIGHTROOT_PROFILE "${CMAKE_BINARY_DIR}/lightroot/${CINUX_ARCHITECTURE}.toml")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CINUX_LIGHTROOT_LANE}/layout.toml")
file(READ "${CINUX_LIGHTROOT_LANE}/layout.toml" CINUX_LIGHTROOT_LAYOUT)
configure_file("${CINUX_ARCHITECTURE}.toml.in" "${CINUX_LIGHTROOT_PROFILE}" @ONLY)
file(GLOB_RECURSE CINUX_LIGHTROOT_INPUTS CONFIGURE_DEPENDS
    "${CINUX_LIGHTROOT_LANE}/skeleton/*" "${CINUX_LIGHTROOT_LANE}/hooks/*.py"
    "${CINUX_LIGHTROOT}/packages/busybox/*"
    "${CINUX_LIGHTROOT}/toolchains/bootlin/*")
add_custom_command(
    OUTPUT "${CINUX_LIGHTROOT_PARTITION}"
    # build.py only replaces its known output files and refuses unrelated
    # directory contents.
    COMMAND "${CINUX_PYTHON_EXECUTABLE}" -IB "${CINUX_LIGHTROOT_LANE}/build.py"
            "${_lightroot_binary}" "${CINUX_LIGHTROOT_PROFILE}" "${CINUX_LIGHTROOT_OUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/boot"
    COMMAND ${CMAKE_COMMAND} -E copy "${CINUX_LIGHTROOT_OUT}/rootfs.ext2" "${CINUX_LIGHTROOT_PARTITION}.tmp"
    COMMAND ${CMAKE_COMMAND} -E rename "${CINUX_LIGHTROOT_PARTITION}.tmp" "${CINUX_LIGHTROOT_PARTITION}"
    DEPENDS "${_lightroot_binary}" ${CINUX_OVERLAY_TARGETS}
            "${CINUX_LIGHTROOT_LANE}/build.py"
            ${CINUX_LIGHTROOT_PROFILE}
            ${CINUX_OVERLAY_INPUTS}
            ${CINUX_LIGHTROOT_INPUTS}
    COMMENT "lightroot ${CINUX_ARCHITECTURE} development partition"
    USES_TERMINAL VERBATIM)
if(CINUX_ARCHITECTURE STREQUAL "armv7")
    include("${CMAKE_SOURCE_DIR}/cmake/boot/layout_table.cmake")
    add_cinux_layout_image(lightroot_rootfs cinux-sdcard-armv7.json
        OUTPUT "${CINUX_LIGHTROOT_VOLUME}" SOURCES "volume=${CINUX_LIGHTROOT_PARTITION}")
else()
    add_custom_target(lightroot_rootfs DEPENDS "${CINUX_LIGHTROOT_VOLUME}")
endif()
set(CINUX_LIGHTROOT_VOLUME "${CINUX_LIGHTROOT_VOLUME}" PARENT_SCOPE)

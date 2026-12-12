include(${CMAKE_SOURCE_DIR}/cmake/boot/boot_target.cmake)

add_executable(mbr mbr.cpp)
add_cinux_boot_binary(mbr 16 mbr.ld -Wl,--gc-sections)

add_library(boot_pm OBJECT
    pm/pm.cpp
    lm/lm_switch.cpp
    lm/page_tables.cpp
    load/ferry32.cpp
    ${CMAKE_SOURCE_DIR}/kernel/arch/x86_64/platform/io.cpp
    ${CMAKE_SOURCE_DIR}/kernel/arch/x86_64/platform/serial.cpp)
target_link_libraries(boot_pm PRIVATE cinux_warnings cinux_boot32)
target_include_directories(boot_pm PRIVATE
    ${CMAKE_SOURCE_DIR}/base/include
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(lm_blob lm/lm.cpp ${CMAKE_SOURCE_DIR}/kernel/arch/x86_64/platform/io.cpp ${CMAKE_SOURCE_DIR}/kernel/arch/x86_64/platform/serial.cpp)
add_cinux_boot_binary(lm_blob 64 lm/lm.ld)
target_compile_options(lm_blob PRIVATE -mcmodel=small)

add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/lm_blob.tmp.o
           ${CMAKE_CURRENT_BINARY_DIR}/lm_blob.o
    COMMAND ${CMAKE_OBJCOPY} -I binary -O elf32-i386 -B i386
            --rename-section .data=.lm_blob
            ${CMAKE_CURRENT_BINARY_DIR}/lm_blob.bin
            ${CMAKE_CURRENT_BINARY_DIR}/lm_blob.tmp.o
    COMMAND ${CMAKE_OBJCOPY} --set-section-flags .lm_blob=alloc,load,readonly,data
            ${CMAKE_CURRENT_BINARY_DIR}/lm_blob.tmp.o
            ${CMAKE_CURRENT_BINARY_DIR}/lm_blob.o
    DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/lm_blob.bin)
add_custom_target(lm_blob_obj
    DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/lm_blob.o)

add_executable(stage2
    stage2.cpp
    ${CMAKE_SOURCE_DIR}/kernel/boot/print.cpp
    bios.cpp
    gdt/gdt.cpp
    pm/pm_switch.cpp
    load/ferry.cpp
    load/loader.cpp
    ${CMAKE_SOURCE_DIR}/kernel/lib/freestanding.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/lm_blob.o
    ${CMAKE_SOURCE_DIR}/base/src/format/entry.cpp
    ${CMAKE_SOURCE_DIR}/base/src/format/radix.cpp
    $<TARGET_OBJECTS:boot_pm>)
add_cinux_boot_binary(stage2 16 stage2.ld -Wl,--gc-sections)
target_compile_options(mbr PRIVATE -ffunction-sections)
target_include_directories(stage2 PRIVATE ${CMAKE_SOURCE_DIR}/base/src)
target_compile_options(stage2 PRIVATE -ffunction-sections)
add_dependencies(stage2 lm_blob_obj)

# Only the check consumes the numeric limit. Read the header at build time
# so it remains a regular compiler input, not a CMake regeneration output.
set(stage2_check "${CMAKE_SOURCE_DIR}/cmake/boot/stage2_size_check.cmake")
add_custom_command(OUTPUT stage2.checked
    COMMAND ${CMAKE_COMMAND}
            "-DSIZE_FILE=${CMAKE_CURRENT_BINARY_DIR}/stage2.bin"
            "-DLAYOUT_HEADER=${CMAKE_CURRENT_SOURCE_DIR}/layout.hpp"
            -P "${stage2_check}"
    COMMAND ${CMAKE_COMMAND} -E touch stage2.checked
    DEPENDS stage2_bin "${CMAKE_CURRENT_BINARY_DIR}/stage2.bin" layout.hpp "${stage2_check}"
    VERBATIM)
add_custom_target(stage2_size_check ALL DEPENDS stage2.checked)

function(add_cinux_image name kernel_stem)
    add_cinux_layout_image(${name} cinux-boot-x86_64.json ${ARGN}
        SOURCES mbr=${CMAKE_CURRENT_BINARY_DIR}/mbr.bin
                stage2=${CMAKE_CURRENT_BINARY_DIR}/stage2.bin
                kernel=${CMAKE_BINARY_DIR}/kernel/${kernel_stem}.bin
        DEPENDS mbr_bin stage2_size_check ${kernel_stem}_bin)
endfunction()

add_cinux_image(boot_image kernel)
add_custom_target(cinux_image ALL DEPENDS boot_image)
foreach(ktest IN LISTS CINUX_KTEST_NAMES)
    add_cinux_image(boot_ktest_${ktest} cinux_ktest_${ktest}
        OUTPUT ${CMAKE_BINARY_DIR}/boot/cinux_ktest_${ktest}.img)
endforeach()

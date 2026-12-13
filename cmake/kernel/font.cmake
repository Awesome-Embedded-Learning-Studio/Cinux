# Run in assets/ so objcopy derives stable symbols from the basename alone.
function(cinux_kernel_font format machine)
    set(blob "${CMAKE_CURRENT_BINARY_DIR}/font_blob.o")
    add_custom_command(
        OUTPUT "${blob}"
        COMMAND ${CMAKE_OBJCOPY} -I binary -O ${format} -B ${machine}
                --rename-section .data=.rodata.font
                --redefine-sym _binary_font_psf_start=g_font_psf_start
                --redefine-sym _binary_font_psf_end=g_font_psf_end
                --set-section-flags .rodata.font=alloc,load,readonly,data
                font.psf "${blob}"
        DEPENDS "${CMAKE_SOURCE_DIR}/assets/font.psf"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}/assets"
        VERBATIM)
    # Give recursive Make one producer even when multiple images link in parallel.
    add_custom_target(cinux_font_blob DEPENDS "${blob}")
    add_library(cinux_font INTERFACE)
    add_dependencies(cinux_font cinux_font_blob)
    target_sources(cinux_font INTERFACE "${blob}")
endfunction()

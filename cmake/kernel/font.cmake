# Keep the binary input name stable: objcopy derives the symbol names from it.
function(cinux_kernel_font format machine)
    add_custom_command(
        OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/font_blob.o
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/assets/font.psf
                ${CMAKE_CURRENT_BINARY_DIR}/font.psf
        COMMAND ${CMAKE_OBJCOPY} -I binary -O ${format} -B ${machine}
                --rename-section .data=.rodata.font
                --redefine-sym _binary_font_psf_start=g_font_psf_start
                --redefine-sym _binary_font_psf_end=g_font_psf_end
                --set-section-flags .rodata.font=alloc,load,readonly,data
                font.psf
                font_blob.o
        DEPENDS ${CMAKE_SOURCE_DIR}/assets/font.psf
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        VERBATIM)
endfunction()

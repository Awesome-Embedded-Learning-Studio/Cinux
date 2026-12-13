add_library(cinux_kernel_flags INTERFACE)
target_link_libraries(cinux_kernel_flags INTERFACE cinux_kernel_cxx)
target_compile_options(cinux_kernel_flags INTERFACE
    -m64
    $<IF:$<CONFIG:Debug>,-O0,-O2>
    -fno-pic
    -fstack-protector-strong
    -mstack-protector-guard=global
    -fno-asynchronous-unwind-tables
    -fno-ident
    -mno-red-zone
    -fno-omit-frame-pointer
    -ftree-vectorize
)

if(CINUX_UBSAN)
    target_compile_options(cinux_kernel_flags INTERFACE
        -fsanitize=undefined -fsanitize-undefined-trap-on-error)
endif()

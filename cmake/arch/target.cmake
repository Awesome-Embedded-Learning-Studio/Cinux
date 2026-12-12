# Select the port before project() probes the compiler. A helper in this
# directory must never be accepted as an architecture profile.
list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/../platform")
set(CINUX_ARCHITECTURE x86_64 CACHE STRING "Cinux target architecture")
set_property(CACHE CINUX_ARCHITECTURE PROPERTY STRINGS x86_64 armv7)
get_property(_ports CACHE CINUX_ARCHITECTURE PROPERTY STRINGS)
if(NOT CINUX_ARCHITECTURE IN_LIST _ports)
    message(FATAL_ERROR "Unknown CINUX_ARCHITECTURE '${CINUX_ARCHITECTURE}', choose ${_ports}")
endif()
if(DEFINED CINUX_CONFIGURED_ARCH AND NOT CINUX_CONFIGURED_ARCH STREQUAL CINUX_ARCHITECTURE)
    message(FATAL_ERROR "This build directory targets ${CINUX_CONFIGURED_ARCH}. "
                        "Use a fresh directory for ${CINUX_ARCHITECTURE}.")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/${CINUX_ARCHITECTURE}.cmake")
set(CINUX_CONFIGURED_ARCH "${CINUX_ARCHITECTURE}" CACHE INTERNAL "Toolchain selected for this build")

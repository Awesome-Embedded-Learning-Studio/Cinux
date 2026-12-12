# Both ports run Python tools on the build host, never on the target.
find_program(CINUX_PYTHON_EXECUTABLE NAMES python3 REQUIRED NO_CMAKE_FIND_ROOT_PATH)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(CMAKE_GENERATOR MATCHES "Ninja")
    set(CINUX_COMPILE_JOBS 2 CACHE STRING "Ninja compile pool size")
    set(CINUX_LINK_JOBS 1 CACHE STRING "Ninja link pool size")
    foreach(pool IN ITEMS COMPILE LINK)
        if(NOT "${CINUX_${pool}_JOBS}" MATCHES "^[1-9][0-9]*$")
            message(FATAL_ERROR "CINUX_${pool}_JOBS must be a positive integer")
        endif()
    endforeach()
    set_property(GLOBAL APPEND PROPERTY JOB_POOLS
        cinux_compile=${CINUX_COMPILE_JOBS} cinux_link=${CINUX_LINK_JOBS})
    set(CMAKE_JOB_POOL_COMPILE cinux_compile)
    set(CMAKE_JOB_POOL_LINK cinux_link)
endif()

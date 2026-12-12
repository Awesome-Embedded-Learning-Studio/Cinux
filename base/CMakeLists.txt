# Keep header-only consumers independent of the host format, parse and path objects.
add_library(cinux_base_include_only INTERFACE)
add_library(cinux_base STATIC src/format/entry.cpp src/format/entry_variadic.cpp src/format/radix.cpp
                              src/parse.cpp src/path.cpp)

target_include_directories(cinux_base_include_only INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(cinux_base PUBLIC cinux_base_include_only cinux_host_checks)
target_link_libraries(cinux_base PRIVATE cinux_warnings)
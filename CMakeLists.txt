cmake_minimum_required(VERSION 3.20) # C++23 and ctest --test-dir

include(cmake/arch/target.cmake)
project(Cinux VERSION 0.1.0 LANGUAGES C CXX ASM)

include(cmake/compilers/check.cmake)
include(cmake/build.cmake)
include(cmake/compilers/warning_standard.cmake)
include(cmake/checks/options.cmake)
include(cmake/arch/headers.cmake)
include(cmake/kernel/font.cmake)
include(cmake/kernel/runtime.cmake)

enable_testing()
cinux_arch_targets()

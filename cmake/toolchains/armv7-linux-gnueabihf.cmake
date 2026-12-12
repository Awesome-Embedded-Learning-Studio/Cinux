# The armv7 userland's cross toolchain: the Arm GNU Toolchain
# (arm-none-linux-gnueabihf, GCC 15.2) installed under
# /opt/arm-gnu-toolchain, found through PATH or CINUX_ARM_TOOLCHAIN.
# GCC 14 is the floor because the desktop sources use C++23 <print>;
# the programs this builds are the ones the port's loader can seat:
# EABI5, hard float, Cortex-A7, ARM state, static.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

# Resolve all tools and the sysroot relative to the same installation.
find_program(CMAKE_CXX_COMPILER arm-none-linux-gnueabihf-g++
    HINTS "${CINUX_ARM_TOOLCHAIN_BIN}" "$ENV{CINUX_ARM_TOOLCHAIN}/bin"
    PATHS /opt/arm-gnu-toolchain/bin REQUIRED)
get_filename_component(_arm_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
get_filename_component(_arm_home "${_arm_bin}" DIRECTORY)
find_program(CMAKE_C_COMPILER arm-none-linux-gnueabihf-gcc PATHS "${_arm_bin}" NO_DEFAULT_PATH REQUIRED)
find_program(CMAKE_AR arm-none-linux-gnueabihf-ar PATHS "${_arm_bin}" NO_DEFAULT_PATH REQUIRED)
find_program(CMAKE_RANLIB arm-none-linux-gnueabihf-ranlib PATHS "${_arm_bin}" NO_DEFAULT_PATH REQUIRED)

set(CMAKE_C_FLAGS_INIT "-mcpu=cortex-a7 -marm -mfpu=neon-vfpv4 -mfloat-abi=hard")
set(CMAKE_CXX_FLAGS_INIT "${CMAKE_C_FLAGS_INIT}")
set(CMAKE_FIND_ROOT_PATH "${_arm_home}/arm-none-linux-gnueabihf")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

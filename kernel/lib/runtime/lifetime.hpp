/**
 * @file    lifetime.hpp
 * @brief   Kernel C++ startup, independent of the userspace CRT.
 * @ingroup kernel_lib
 */
#pragma once

namespace cinux::runtime {

/**
 * @brief Run the image's ordered global initializers once on the boot CPU.
 * @note  The page-backed heap is ready, but scheduling and device I/O are not.
 *        Early boot and interrupt handlers must still rely on constant initialization.
 */
void RunConstructors();

}  // namespace cinux::runtime

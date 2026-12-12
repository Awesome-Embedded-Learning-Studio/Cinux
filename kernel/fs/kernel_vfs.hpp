/**
 * @file    kernel_vfs.hpp
 * @brief   The one way in for any kernel code asking the mounted world.
 *
 * Both ports mount through FileWorld. Consumers only need the Vfs,
 * not its boot-time wiring or the concrete device and proc backends.
 *
 * @author  Charliechen114514
 * @date    2026-11-13
 * @version 0.1.0
 * @since   0.1.0
 * @ingroup kernel_fs
 * @copyright Copyright (c) 2026
 */

#pragma once

#include "kernel/fs/vfs.hpp"

namespace cinux::fs {

/**
 * @brief   Returns the one mount table this kernel booted with.
 * @since   0.1.0
 * @ingroup kernel_fs
 */
[[nodiscard]] Vfs& kernel_vfs();

}  // namespace cinux::fs

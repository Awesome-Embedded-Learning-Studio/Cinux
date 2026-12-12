/** @file credentials.hpp
 * @brief Snapshot the calling task's real or effective filesystem identity.
 * @ingroup kernel_proc
 */
#pragma once
#include "kernel/fs/permissions.hpp"
namespace cinux::proc {
/// Taskless boot operations use the kernel's root identity.
[[nodiscard]] fs::Credentials CurrentCredentials(bool real = false);
}  // namespace cinux::proc

/** @file credentials.hpp
 * @brief Snapshot the calling task's real or effective filesystem identity.
 * @ingroup kernel_proc
 */
#pragma once
#include "kernel/fs/permissions.hpp"
#include "kernel/proc/scheduler.hpp"
namespace cinux::proc {
/// Taskless boot operations use the kernel's root identity.
inline fs::Credentials CurrentCredentials(bool real = false) {
    const Task* task = Scheduler::self().current();
    if (task == nullptr) {
        return {};
    }
    return {.uid         = real ? task->uid : task->euid,
            .gid         = real ? task->gid : task->egid,
            .groups      = task->supplementary_groups,
            .group_count = task->supplementary_group_count};
}
}

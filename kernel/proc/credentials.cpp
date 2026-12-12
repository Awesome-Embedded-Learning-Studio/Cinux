#include "kernel/proc/credentials.hpp"

#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/task.hpp"

namespace cinux::proc {

fs::Credentials CurrentCredentials(bool real) {
    const Task* task = Scheduler::self().current();
    if (task == nullptr) {
        return {};
    }
    return {.uid         = real ? task->uid : task->euid,
            .gid         = real ? task->gid : task->egid,
            .groups      = task->supplementary_groups,
            .group_count = task->supplementary_group_count};
}

}  // namespace cinux::proc

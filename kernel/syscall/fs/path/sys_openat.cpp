#include "kernel/syscall/fs/path/sys_openat.hpp"

#include "kernel/fs/fs_config.hpp"
#include "kernel/syscall/fs/path/sys_open.hpp"
#include "kernel/syscall/fs/stat/sys_stat.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/syscall_internal.hpp"

namespace cinux::syscall {

long long HandleOpenat(const SyscallFrame& frame) {
    char path[fs::kFsPathMax]{};
    if (const auto error = ResolveUserPathAt(frame.rdi, frame.rsi, path); error < 0) {
        return error;
    }
    return path[0] == '/' ? OpenPath(path, frame.rdx, frame.r10)
                          : OpenPathAt(frame.rdi, path, frame.rdx, frame.r10);
}

long long HandleNewfstatat(const SyscallFrame& frame) {
    char path[fs::kFsPathMax]{};
    if (const auto error = ResolveUserPathAt(frame.rdi, frame.rsi, path); error < 0) {
        return error;
    }
    constexpr Word kAtSymlinkNoFollow = 0x100;
    const bool     follow             = (frame.r10 & kAtSymlinkNoFollow) == 0;
    if (path[0] != '/') {
        return StatPathAt(frame.rdi, path, frame.rdx, follow);
    }
    return follow ? StatPath(path, frame.rdx) : StatPathNoFollow(path, frame.rdx);
}

}  // namespace cinux::syscall

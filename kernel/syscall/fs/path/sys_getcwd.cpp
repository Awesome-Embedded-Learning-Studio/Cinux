#include "kernel/syscall/fs/path/sys_getcwd.hpp"

#include <algorithm>

#include "kernel/fs/fs_config.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/syscall_internal.hpp"
#include "kernel/syscall/uaccess.hpp"

namespace cinux::syscall {

long long HandleGetcwd(const SyscallFrame& frame) {
    if (frame.rdi == 0) {
        return -kEfault;
    }
    const unsigned long kRoom = std::min<unsigned long long>(frame.rsi, fs::kFsPathMax);
    const char* const   kCwd  = CurrentTask()->fs_ctx->cwd;
    const auto* const   kEnd  = std::find(kCwd, kCwd + kRoom, '\0');
    const auto          kUsed = static_cast<unsigned long>(kEnd - kCwd);
    if (kUsed == kRoom) {
        return -kErange;
    }
    if (!uaccess::CopyToUser(frame.rdi, kCwd, kUsed + 1UL)) {
        return -kEfault;
    }
    return static_cast<long long>(kUsed);
}

}  // namespace cinux::syscall

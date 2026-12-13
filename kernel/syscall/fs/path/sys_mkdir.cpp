#include "kernel/syscall/fs/path/sys_mkdir.hpp"

#include <atomic>

#include "cinux/result.hpp"
#include "kernel/fs/fs_config.hpp"
#include "kernel/fs/kernel_vfs.hpp"
#include "kernel/fs/vfs.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/syscall_internal.hpp"

namespace cinux::syscall {

long long HandleMkdir(const SyscallFrame& frame) {
    char storage[fs::kFsPathMax] = {};
    if (const long long kBad = FoldUserPath(frame.rdi, storage, fs::kFsPathMax); kBad < 0) {
        return kBad;
    }
    const base::Result<fs::FsView> kView = fs::kernel_vfs().resolve(storage);
    if (!kView.ok()) {
        return -ErrnoFrom(kView.error());
    }
    const base::Result<fs::FsNode> kMade = kView.value().ops->create_directory(
        kView.value().self, kView.value().rest,
        static_cast<unsigned>(frame.rsi) & 07777U &
            ~CurrentTask()->fs_ctx->umask.load(std::memory_order_relaxed));
    return kMade.ok() ? 0 : -ErrnoFrom(kMade.error());
}

}  // namespace cinux::syscall

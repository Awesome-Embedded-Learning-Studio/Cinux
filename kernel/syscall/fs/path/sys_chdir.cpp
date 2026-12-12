#include "kernel/syscall/fs/path/sys_chdir.hpp"

#include "cinux/memory.hpp"
#include "cinux/result.hpp"
#include "kernel/fs/fs_config.hpp"
#include "kernel/fs/kernel_vfs.hpp"
#include "kernel/fs/vfs.hpp"
#include "kernel/proc/credentials.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/syscall_internal.hpp"

namespace cinux::syscall {

long long HandleChdir(const SyscallFrame& frame) {
    char            storage[fs::kFsPathMax] = {};
    const long long kLength                 = FoldUserPath(frame.rdi, storage, fs::kFsPathMax);
    if (kLength < 0) {
        return kLength;
    }
    const base::Result<fs::FsView> kView = fs::kernel_vfs().resolve(storage);
    if (!kView.ok()) {
        return -ErrnoFrom(kView.error());
    }
    const fs::FsView kFlat = kView.value();

    const auto kNode =
        kFlat.ops->lookup_access(kFlat.self, kFlat.rest, proc::CurrentCredentials(), 1, true);
    if (!kNode.ok()) {
        return -ErrnoFrom(kNode.error());
    }
    kFlat.ops->release(kFlat.self, kNode.value());
    if (kNode.value().type != fs::InodeType::kDirectory) {
        return -kEnotdir;
    }
    base::CopyBytes(CurrentTask()->fs_ctx->cwd, storage, static_cast<unsigned long>(kLength) + 1UL);
    return 0;
}

}  // namespace cinux::syscall

#include "kernel/syscall/fs/path/sys_access.hpp"

#include <atomic>
#include <cstdint>

#include "cinux/result.hpp"
#include "kernel/fs/fs_config.hpp"
#include "kernel/fs/kernel_vfs.hpp"
#include "kernel/fs/open_file.hpp"
#include "kernel/fs/vfs.hpp"
#include "kernel/proc/credentials.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/syscall_internal.hpp"

namespace cinux::syscall {

long long HandleUmask(const SyscallFrame& frame) {
    return CurrentTask()->fs_ctx->umask.exchange(static_cast<unsigned>(frame.rdi) & 0777U,
                                                 std::memory_order_relaxed);
}

long long HandleAccess(const SyscallFrame& frame) {
    char storage[fs::kFsPathMax] = {};
    if (const long long kBad = FoldUserPath(frame.rdi, storage, fs::kFsPathMax); kBad < 0) {
        return kBad;
    }
    const base::Result<fs::FsView> kView =
        fs::kernel_vfs().resolve_as(storage, proc::CurrentCredentials(true));
    if (!kView.ok()) {
        return -ErrnoFrom(kView.error());
    }
    if ((frame.rsi & ~7ULL) != 0) {
        return -kEinval;
    }
    const auto& flat = kView.value();
    const auto  node = flat.ops->lookup_access(flat.self, flat.rest, proc::CurrentCredentials(true),
                                               static_cast<unsigned>(frame.rsi), true);
    if (!node.ok()) {
        return -ErrnoFrom(node.error());
    }
    flat.ops->release(flat.self, node.value());
    return 0;
}

namespace {

long long access_at(const SyscallFrame& frame, Word flags) {
    if ((flags & ~0x300ULL) != 0 || (frame.rdx & ~7ULL) != 0) {
        return -kEinval;
    }
    char       path[fs::kFsPathMax]{};
    const auto copied = CopyUserPath(frame.rsi, path, sizeof(path));
    if (copied < 0) {
        return copied;
    }
    const auto credentials = proc::CurrentCredentials((flags & 0x200U) == 0);
    const bool follow      = (flags & 0x100U) == 0;
    if (path[0] == '/' || static_cast<std::int32_t>(frame.rdi) == kAtFdcwd) {
        char       absolute[fs::kFsPathMax]{};
        const auto folded = FoldUserPath(frame.rsi, absolute, sizeof(absolute));
        if (folded < 0) {
            return folded;
        }
        const auto view = fs::kernel_vfs().resolve_as(absolute, credentials);
        if (!view.ok()) {
            return -ErrnoFrom(view.error());
        }
        const auto& flat = view.value();
        const auto  node = flat.ops->lookup_access(flat.self, flat.rest, credentials,
                                                   static_cast<unsigned>(frame.rdx), follow);
        if (!node.ok()) {
            return -ErrnoFrom(node.error());
        }
        flat.ops->release(flat.self, node.value());
        return 0;
    }
    const auto descriptor = LiveSlot(frame.rdi);
    if (!descriptor.ok()) {
        return -kEbadf;
    }
    const auto& anchor = descriptor.value();
    if (anchor->node.type != fs::InodeType::kDirectory) {
        return -kEnotdir;
    }
    const auto node = anchor->ops->lookup_access_at(
        anchor->backend, anchor->node, path, credentials, static_cast<unsigned>(frame.rdx), follow);
    if (!node.ok()) {
        return -ErrnoFrom(node.error());
    }
    anchor->ops->release(anchor->backend, node.value());
    return 0;
}

}  // namespace

long long HandleFaccessat(const SyscallFrame& frame) {
    return access_at(frame, 0);
}

long long HandleFaccessat2(const SyscallFrame& frame) {
    return access_at(frame, frame.r10);
}

}  // namespace cinux::syscall

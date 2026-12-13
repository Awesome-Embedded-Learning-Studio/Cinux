#include "kernel/syscall/fs/path/sys_open.hpp"

#include <atomic>
#include <string_view>

#include "cinux/assert.hpp"
#include "cinux/path.hpp"
#include "cinux/result.hpp"
#include "cinux/shared.hpp"
#include "kernel/drivers/tty/tty_config.hpp"
#include "kernel/fs/file_table.hpp"
#include "kernel/fs/fs_config.hpp"
#include "kernel/fs/kernel_vfs.hpp"
#include "kernel/fs/open_file.hpp"
#include "kernel/fs/vfs.hpp"
#include "kernel/proc/credentials.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/syscall_internal.hpp"

namespace cinux::syscall {


long long HandleCreat(const SyscallFrame& frame) {
    SyscallFrame flat{};
    flat.rdi = frame.rdi;
    flat.rsi = kOpenCreat | kOpenWriteOnly | kOpenTrunc;
    flat.rdx = frame.rsi;
    return HandleOpen(flat);
}

long long HandleOpen(const SyscallFrame& frame) {
    char storage[fs::kFsPathMax] = {};
    if (const long long kBad = FoldUserPath(frame.rdi, storage, fs::kFsPathMax); kBad < 0) {
        return kBad;
    }
    return OpenPath(storage, frame.rsi, frame.rdx);
}

namespace {
unsigned creation_mode(Word mode) {
    return static_cast<unsigned>(mode) & 07777U &
           ~CurrentTask()->fs_ctx->umask.load(std::memory_order_relaxed);
}
long long check_open(const fs::FsOps* ops, void* backend, fs::FsNode node, Word flags) {
    if ((flags & kOpenAccMode) == 3) {
        return -kEinval;
    }
    fs::FsStat metadata{};
    const auto stat = ops->stat(backend, node, metadata);
    if (!stat.ok()) {
        return -ErrnoFrom(stat.error());
    }
    const unsigned mask = (flags & kOpenAccMode) == 0 ? 4 : (flags & kOpenAccMode) == 1 ? 2 : 6;
    if (node.type == fs::InodeType::kDirectory && (mask & 2) != 0) {
        return -kEisdir;
    }
    return fs::Allows(metadata.mode, metadata.uid, metadata.gid, proc::CurrentCredentials(), mask)
               ? 0
               : -kEacces;
}
}

long long OpenPath(const char* path, Word flags, Word mode) {
    if ((flags & kOpenAccMode) == 3) {
        return -kEinval;
    }
    const base::Result<fs::FsView> kView = fs::kernel_vfs().resolve(path);
    if (!kView.ok()) {
        return -ErrnoFrom(kView.error());
    }
    const fs::FsView& flat = kView.value();

    bool                     created = false;
    base::Result<fs::FsNode> node    = (flags & 0400000U) != 0
                                           ? flat.ops->lookup_nofollow(flat.self, flat.rest)
                                           : flat.ops->lookup_held(flat.self, flat.rest);
    if (!node.ok() && node.error() == base::KernelError::kNotFound && (flags & kOpenCreat) != 0) {
        if ((flags & kOpenTrunc) != 0 && (flags & kOpenAccMode) != 0 &&
            flat.ops->truncate == nullptr) {
            return -kEopnotsupp;
        }
        node    = flat.ops->create_file(flat.self, flat.rest, creation_mode(mode));
        created = node.ok();
    }
    if (!node.ok()) {
        return -ErrnoFrom(node.error());
    }
    if ((flags & 0400000U) != 0) {
        fs::FsStat metadata{};
        const auto result = flat.ops->stat(flat.self, node.value(), metadata);
        if (!result.ok() || (metadata.mode & 0170000U) == 0120000U) {
            flat.ops->release(flat.self, node.value());
            return result.ok() ? -kEloop : -ErrnoFrom(result.error());
        }
    }
    if (!created && (flags & (kOpenCreat | 0200U)) == (kOpenCreat | 0200U)) {
        flat.ops->release(flat.self, node.value());
        return -kEexist;
    }
    if (!created) {
        const auto allowed = check_open(flat.ops, flat.self, node.value(), flags);
        if (allowed < 0) {
            flat.ops->release(flat.self, node.value());
            return allowed;
        }
    }
    const auto kLookedUp = node.value();
    node                 = flat.ops->adopt_open(flat.self, kLookedUp, flat.rest);
    flat.ops->release(flat.self, kLookedUp);
    if (!node.ok()) {
        return -ErrnoFrom(node.error());
    }

    const proc::Task* const           kSelf = CurrentTask();
    const base::Result<unsigned long> kFd =
        kSelf->files->alloc(flat.ops, flat.self, node.value(),
                            {
                                .status   = static_cast<unsigned long>(flags & kOpenStatusMask),
                                .cloexec  = (flags & kOpenCloexec) != 0,
                                .lifetime = flat.lifetime,
                                .limit    = FileDescriptorLimit(),
                            });
    flat.ops->release(flat.self, node.value());
    if (!kFd.ok()) {
        return -ErrnoFrom(kFd.error());
    }
    if ((flags & kOpenTrunc) != 0 && (flags & kOpenAccMode) != 0 &&
        node.value().type == fs::InodeType::kFile) {
        const base::Result<void> kCut = flat.ops->truncate != nullptr
                                            ? flat.ops->truncate(flat.self, node.value())
                                            : base::KernelError::kNotSupported;
        if (!kCut.ok()) {
            cinux::base::safety::Check(kSelf->files->free(kFd.value()).ok(),
                                       "open lost its descriptor");
            return -ErrnoFrom(kCut.error());
        }
    }

    if (node.value().type == fs::InodeType::kCharDevice && (flags & kOpenNoctty) == 0 &&
        kSelf->controlling_tty == nullptr && kSelf->sid == kSelf->tgid &&
        flat.ops->ioctl != nullptr) {
        flat.ops->ioctl(flat.self, node.value(), driver::kTtyTiocsctty, 0);
    }
    return static_cast<long long>(kFd.value());
}

namespace {

/// Creates the leaf of one relative path under the held directory,
/// walking the anchor's own nodes for the parent stretch.
base::Result<fs::FsNode> create_under_anchor(const fs::OpenFile& anchor, std::string_view relative,
                                             Word mode) {
    std::string_view parent{};
    std::string_view leaf{};
    static_cast<void>(base::SplitLeaf(relative, parent, leaf));
    base::Result<fs::FsNode> base_node = anchor.node;
    if (!parent.empty()) {
        base_node = anchor.ops->lookup_at(anchor.backend, anchor.node, parent);
    }
    if (!base_node.ok()) {
        return base_node;
    }
    if (anchor.ops->create_file_at == nullptr) {
        if (!parent.empty()) {
            anchor.ops->release(anchor.backend, base_node.value());
        }
        return base::KernelError::kNotSupported;
    }
    base::Result<fs::FsNode> made =
        anchor.ops->create_file_at(anchor.backend, base_node.value(), leaf, creation_mode(mode));
    if (!parent.empty()) {
        anchor.ops->release(anchor.backend, base_node.value());
    }
    return made;
}

}  // namespace

long long OpenPathAt(Word descriptor, const char* relative, Word flags, Word mode) {
    if ((flags & kOpenAccMode) == 3) {
        return -kEinval;
    }
    const base::Result<base::Shared<fs::OpenFile>> kDir = LiveSlot(descriptor);
    if (!kDir.ok()) {
        return -kEbadf;
    }
    const base::Shared<fs::OpenFile>& anchor = kDir.value();
    if (anchor->node.type != fs::InodeType::kDirectory) {
        return -kEnotdir;
    }
    if ((flags & kOpenTrunc) != 0 && (flags & kOpenAccMode) != 0 &&
        anchor->ops->truncate == nullptr) {
        return -kEopnotsupp;
    }
    bool                     created = false;
    base::Result<fs::FsNode> node =
        (flags & 0400000U) != 0
            ? anchor->ops->lookup_at_nofollow(anchor->backend, anchor->node, relative)
            : anchor->ops->lookup_at(anchor->backend, anchor->node, relative);
    if (!node.ok() && node.error() == base::KernelError::kNotFound && (flags & kOpenCreat) != 0) {
        node = create_under_anchor(*anchor, relative, mode);
        created = node.ok();
    }
    if (!node.ok()) {
        return node.error() == base::KernelError::kNotSupported ? -kEopnotsupp
                                                                : -ErrnoFrom(node.error());
    }
    if ((flags & 0400000U) != 0) {
        fs::FsStat metadata{};
        const auto result = anchor->ops->stat(anchor->backend, node.value(), metadata);
        if (!result.ok() || (metadata.mode & 0170000U) == 0120000U) {
            anchor->ops->release(anchor->backend, node.value());
            return result.ok() ? -kEloop : -ErrnoFrom(result.error());
        }
    }
    if (!created && (flags & (kOpenCreat | 0200U)) == (kOpenCreat | 0200U)) {
        anchor->ops->release(anchor->backend, node.value());
        return -kEexist;
    }
    if (!created) {
        const auto allowed = check_open(anchor->ops, anchor->backend, node.value(), flags);
        if (allowed < 0) {
            anchor->ops->release(anchor->backend, node.value());
            return allowed;
        }
    }
    const auto kLookedUp = node.value();
    node                 = anchor->ops->adopt_open(anchor->backend, kLookedUp, relative);
    anchor->ops->release(anchor->backend, kLookedUp);
    if (!node.ok()) {
        return -ErrnoFrom(node.error());
    }

    const proc::Task* const           kSelf = CurrentTask();
    const base::Result<unsigned long> kFd =
        kSelf->files->alloc(anchor->ops, anchor->backend, node.value(),
                            {
                                .status   = static_cast<unsigned long>(flags & kOpenStatusMask),
                                .cloexec  = (flags & kOpenCloexec) != 0,
                                .lifetime = anchor->lifetime,
                                .limit    = FileDescriptorLimit(),
                            });
    anchor->ops->release(anchor->backend, node.value());
    if (!kFd.ok()) {
        return -ErrnoFrom(kFd.error());
    }
    if ((flags & kOpenTrunc) != 0 && (flags & kOpenAccMode) != 0 &&
        node.value().type == fs::InodeType::kFile) {
        const base::Result<void> kCut = anchor->ops->truncate(anchor->backend, node.value());
        if (!kCut.ok()) {
            cinux::base::safety::Check(kSelf->files->free(kFd.value()).ok(),
                                       "open lost its descriptor");
            return -ErrnoFrom(kCut.error());
        }
    }
    return static_cast<long long>(kFd.value());
}

}  // namespace cinux::syscall

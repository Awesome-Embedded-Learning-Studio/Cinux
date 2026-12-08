#include "kernel/syscall/sys_utimensat.hpp"

#include <cstdint>
#include <string_view>

#include "cinux/memory.hpp"
#include "kernel/arch/abi.hpp"
#include "kernel/fs/kernel_vfs.hpp"
#include "kernel/proc/credentials.hpp"
#include "kernel/syscall/sys_clock.hpp"
#include "kernel/syscall/syscall_internal.hpp"
#include "kernel/syscall/uaccess.hpp"

namespace cinux::syscall {
namespace {
constexpr std::int64_t kNow = 0x3FFFFFFF;
constexpr std::int64_t kOmit = 0x3FFFFFFE;

std::int64_t SignedWord(const unsigned char* bytes, unsigned long size) {
    std::uint64_t value = 0;
    for (unsigned long n = 0; n < size; ++n) {
        value |= static_cast<std::uint64_t>(bytes[n]) << (n * 8U);
    }
    return size == 4 ? static_cast<std::int32_t>(value) : static_cast<std::int64_t>(value);
}

/// Length of a pathname CopyUserPath already terminated inside the kernel's
/// own buffer, so no C library strlen is needed.
unsigned long PathLength(const char* text) {
    unsigned long length = 0;
    while (text[length] != '\0') {
        ++length;
    }
    return length;
}

long long Apply(const fs::FsOps* ops, void* backend, fs::FsNode node, const fs::FsTimes& times) {
    if (ops->set_times == nullptr) {
        return -kEopnotsupp;
    }
    const auto changed = ops->set_times(backend, node, times);
    return changed.ok() ? 0 : -ErrnoFrom(changed.error());
}

long long Utimensat(const SyscallFrame& frame, arch::abi::TimePairLayout layout) {
    const auto flags = static_cast<std::uint32_t>(frame.r10);
    fs::FsTimes times{};
    std::int64_t seconds[2]{};
    std::int64_t nanos[2]{kNow, kNow};
    if (frame.rdx != 0) {
        unsigned char bytes[32]{};
        if (!uaccess::CopyFromUser(bytes, frame.rdx, layout.bytes * 2)) {
            return -kEfault;
        }
        for (unsigned n = 0; n < 2; ++n) {
            const auto* pair = bytes + n * layout.bytes;
            seconds[n] = SignedWord(pair + layout.seconds_off, layout.seconds_size);
            nanos[n] = SignedWord(pair + layout.nanoseconds_off, layout.nanoseconds_size);
            if (nanos[n] != kNow && nanos[n] != kOmit &&
                (nanos[n] < 0 || nanos[n] >= 1000000000)) {
                return -kEinval;
            }
        }
    }
    // Linux returns without resolving the path or checking permissions.
    if (nanos[0] == kOmit && nanos[1] == kOmit) {
        return 0;
    }
    // Linux's both-OMIT fast path even precedes flag validation.
    // AT_EMPTY_PATH is supported, all unrelated flags are rejected.
    if ((flags & ~0x1100ULL) != 0) {
        return -kEinval;
    }
    const auto now = static_cast<std::int64_t>(RealtimeNanoseconds() / 1000000000ULL);
    times.atime = nanos[0] == kNow ? now : seconds[0];
    times.mtime = nanos[1] == kNow ? now : seconds[1];
    times.set_atime = nanos[0] != kOmit;
    times.set_mtime = nanos[1] != kOmit;
    times.now_only = nanos[0] == kNow && nanos[1] == kNow;

    char path[fs::kFsPathMax]{};
    if (frame.rsi != 0) {
        const auto copied = CopyUserPath(frame.rsi, path, sizeof(path));
        if (copied < 0 && !(copied == -kEinval && path[0] == '\0' &&
                           (flags & 0x1000U) != 0)) {
            if (copied == -kEinval) {
                return path[0] == '\0' ? -kEnoent : -kEnametoolong;
            }
            return copied;
        }
    }
    const bool follow = (flags & 0x100U) == 0;
    if (frame.rsi != 0 && path[0] == '\0' &&
        static_cast<std::int32_t>(frame.rdi) == kAtFdcwd) {
        path[0] = '.';
    }
    if (frame.rsi == 0 || path[0] == '\0') {
        if (frame.rsi == 0 && !follow) {
            return -kEinval;
        }
        const auto open = LiveSlot(frame.rdi);
        if (!open.ok()) {
            return -kEbadf;
        }
        return Apply(open.value()->ops, open.value()->backend, open.value()->node, times);
    }
    const auto credentials = proc::CurrentCredentials();
    if (path[0] != '/' && static_cast<std::int32_t>(frame.rdi) != kAtFdcwd) {
        const auto open = LiveSlot(frame.rdi);
        if (!open.ok()) {
            return -kEbadf;
        }
        const auto& anchor = open.value();
        if (anchor->node.type != fs::InodeType::kDirectory) {
            return -kEnotdir;
        }
        const auto node = anchor->ops->lookup_access_at(anchor->backend, anchor->node,
                                                        path, credentials, 0, follow);
        if (!node.ok()) {
            return -ErrnoFrom(node.error());
        }
        const auto result = Apply(anchor->ops, anchor->backend, node.value(), times);
        anchor->ops->release(anchor->backend, node.value());
        return result;
    }
    // Work exclusively on the copied pathname. A second user read could
    // switch an absolute pathname to a relative one after the dirfd decision.
    // The kernel links no C library: copy through the byte loop, never
    // memcpy, which a hardened toolchain turns into __memcpy_chk.
    const std::string_view kCwd{CurrentTask()->fs_ctx->cwd};
    const unsigned long  kPathLength = PathLength(path);
    char                 absolute[fs::kFsPathMax]{};
    if (path[0] == '/') {
        if (kPathLength >= sizeof(absolute)) {
            return -kEnametoolong;
        }
        base::CopyBytes(absolute, path, kPathLength + 1);
    } else {
        if (kCwd.size() + 1 + kPathLength >= sizeof(absolute)) {
            return -kEnametoolong;
        }
        base::CopyBytes(absolute, kCwd.data(), kCwd.size());
        absolute[kCwd.size()] = '/';
        base::CopyBytes(absolute + kCwd.size() + 1, path, kPathLength + 1);
    }
    const auto view = fs::kernel_vfs().resolve_as(absolute, credentials);
    if (!view.ok()) {
        return -ErrnoFrom(view.error());
    }
    const auto& flat = view.value();
    const auto node = flat.ops->lookup_access(flat.self, flat.rest, credentials, 0, follow);
    if (!node.ok()) {
        return -ErrnoFrom(node.error());
    }
    const auto result = Apply(flat.ops, flat.self, node.value(), times);
    flat.ops->release(flat.self, node.value());
    return result;
}
}

long long HandleUtimensat(const SyscallFrame& frame) {
    return Utimensat(frame, arch::abi::kTimespecLayout);
}
long long HandleUtimensatTime64(const SyscallFrame& frame) {
    return Utimensat(frame, {.bytes = 16, .seconds_off = 0, .seconds_size = 8,
                             .nanoseconds_off = 8, .nanoseconds_size = 8});
}
}

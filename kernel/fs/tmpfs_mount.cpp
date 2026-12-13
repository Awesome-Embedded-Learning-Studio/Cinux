/**
 * @file    tmpfs_mount.cpp
 * @brief   Mounting tmpfs: the volume seats behind the mount syscall.
 *
 * One seat table for the tmpfs volumes a process may ask for: each
 * seat owns a RamFs and its lease, and the mount table itself keeps
 * the prefix. Both ports reach this through the same syscall face;
 * the x86 singleton no longer owns the arrangement.
 *
 * @author  Charliechen114514
 * @date    2026-11-13
 * @version 0.1.0
 * @since   0.1.0
 * @ingroup kernel_fs
 * @copyright Copyright (c) 2026
 */

#include "kernel/fs/tmpfs_mount.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <new>
#include <string_view>
#include <utility>

#include "cinux/result.hpp"
#include "cinux/shared.hpp"
#include "kernel/fs/fs_config.hpp"
#include "kernel/fs/kernel_vfs.hpp"
#include "kernel/fs/mount_lease.hpp"
#include "kernel/fs/ramfs/ramfs.hpp"
#include "kernel/fs/vfs.hpp"
#include "kernel/proc/sync.hpp"

namespace cinux::fs {

namespace {

constexpr unsigned long kTmpFsSeatMax = 4;

// The mount table borrows the lease. Resolved views and open files retain
// it independently, so a lazy detach can immediately reuse this slot.
struct TmpFsSeat {
    base::Shared<MountLease>     lifetime;
    std::array<char, kFsPathMax> prefix{};
    std::size_t                  length{};
};

constinit std::array<TmpFsSeat, kTmpFsSeatMax> g_seats{};
constinit proc::Mutex                          g_gate{};

}  // namespace

base::Result<void> mount_tmpfs(std::string_view target) {
    const auto           kGuard = g_gate.guard();
    const auto           kView  = kernel_vfs().resolve(target);
    if (!kView.ok()) {
        return kView.error();
    }
    const auto kNode = kView.value().ops->lookup(kView.value().self, kView.value().rest);
    if (!kNode.ok()) {
        return kNode.error();
    }
    if (kNode.value().type != InodeType::kDirectory) {
        return base::KernelError::kNotADirectory;
    }
    auto* const kSeat =
        std::ranges::find_if(g_seats, [](const TmpFsSeat& seat) { return !seat.lifetime.holds(); });
    if (kSeat == g_seats.end()) {
        return base::KernelError::kOutOfMemory;
    }
    base::Shared<MountLease> lease{new (std::nothrow) MountLease{}};
    std::unique_ptr<RamFs>   volume{new (std::nothrow) RamFs{}};
    if (!lease.holds() || !volume) {
        return base::KernelError::kOutOfMemory;
    }
    auto& backend       = *volume;
    lease->backend      = volume.release();
    lease->destroy      = [](void* owner) { delete static_cast<RamFs*>(owner); };
    const auto kMounted = kernel_vfs().mount(target, backend, "tmpfs", lease.get());
    if (!kMounted.ok()) {
        return kMounted.error();
    }
    kSeat->length   = target.copy(kSeat->prefix.data(), kSeat->prefix.size());
    kSeat->lifetime = std::move(lease);
    return {};
}

base::Result<void> umount_tmpfs(std::string_view target, bool lazy) {
    const auto           kGuard = g_gate.guard();
    auto* const          kSeat  = std::ranges::find_if(g_seats, [target](const TmpFsSeat& seat) {
        return seat.lifetime.holds() && target == std::string_view(seat.prefix.data(), seat.length);
    });
    if (kSeat == g_seats.end()) {
        return base::KernelError::kNotFound;
    }
    if (!lazy && kSeat->lifetime->use_count() > 1) {
        return base::KernelError::kWouldBlock;
    }
    const auto kGone = kernel_vfs().unmount(target);
    if (kGone.ok()) {
        kSeat->lifetime.reset();
    }
    return kGone;
}

}  // namespace cinux::fs

/**
 * @file    vfs.cpp
 * @brief   The mount table walk: longest covering prefix wins.
 *
 * resolve() scans every live slot, keeps the deepest prefix that really
 * ends on a component boundary, and strips exactly one slash after it —
 * the empty rest means the mount point itself.
 *
 * @author  Charliechen114514
 * @date    2026-10-07
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_fs
 * @copyright Copyright (c) 2026
 */

#include "kernel/fs/vfs.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <new>
#include <string_view>
#include <utility>

#include "cinux/result.hpp"
#include "cinux/shared.hpp"
#include "kernel/arch/irq_guard.hpp"
#include "kernel/fs/mount_lease.hpp"
#include "kernel/fs/permissions.hpp"
#include "kernel/proc/credentials.hpp"

namespace cinux::fs {

base::Result<FsView> Vfs::resolve(std::string_view path) const {
    return resolve_as(path, proc::CurrentCredentials());
}

base::Result<FsView> Vfs::resolve_as(std::string_view path, const Credentials& credentials) const {
    auto result = route(path);
    if (!result.ok() || credentials.uid == 0) {
        return result;
    }
    // A deeper mount must not bypass search permission on namespace ancestors.
    // Each route snapshots its lease; backend calls happen outside the table lock.
    for (std::size_t end = 1; end < path.size(); ++end) {
        if (end != 1 && path[end] != '/') {
            continue;
        }
        const auto ancestor = route(path.substr(0, end));
        if (!ancestor.ok()) {
            return ancestor.error();
        }
        const auto& view = ancestor.value();
        const auto  node = view.ops->lookup_access(view.self, view.rest, credentials, 1, true);
        if (!node.ok()) {
            return node.error();
        }
        const bool directory = node.value().type == InodeType::kDirectory;
        view.ops->release(view.self, node.value());
        if (!directory) {
            return base::KernelError::kNotADirectory;
        }
    }
    return result;
}

base::Result<FsView> Vfs::route(std::string_view path) const {
    const arch::IrqGuard kIrq;
    const auto           kGuard = gate_.guard();
    if (path.empty() || path.front() != '/') {
        return base::KernelError::kInvalidArgument;
    }

    const Slot* best = nullptr;
    slots_.for_each([&best, path]([[maybe_unused]] unsigned long index, const Slot& slot) {
        const std::string_view kPrefix(slot.prefix, slot.prefix_len);
        if (!path.starts_with(kPrefix)) {
            return;
        }
        if (kPrefix.size() > 1 && path.size() > kPrefix.size() && path[kPrefix.size()] != '/') {
            return;
        }
        if (best == nullptr || slot.prefix_len > best->prefix_len) {
            best = &slot;
        }
    });
    if (best == nullptr) {
        return base::KernelError::kNotFound;
    }

    unsigned long rest_start = best->prefix_len;
    if (rest_start < path.size() && path[rest_start] == '/') {
        ++rest_start;
    }
    base::Shared<MountLease> lifetime;
    if (best->lifetime != nullptr) {
        lifetime = base::AdoptShared(*best->lifetime);
    }
    return FsView{
        .ops      = best->ops,
        .self     = best->self,
        .rest     = path.substr(rest_start),
        .lifetime = std::move(lifetime),
    };
}


unsigned long Vfs::mounts_text(char* out, unsigned long capacity) const {
    const arch::IrqGuard kIrq;
    const auto           kGuard = gate_.guard();
    unsigned long        used   = 0;
    slots_.for_each([&]([[maybe_unused]] unsigned long index, const Slot& slot) {
        if (capacity <= used + 1) {
            return;
        }
        // The mount table is IRQ-locked. Concatenate literal fields without
        // entering a formatter that might acquire a locale or allocate.
        const std::string_view kFields[]{
            "none ", {slot.prefix, slot.prefix_len}, " ", slot.type_name, " rw 0 0\n",
        };
        for (const auto kField : kFields) {
            used += kField.copy(out + used, capacity - used - 1);
        }
        out[used] = '\0';
    });
    return used;
}

base::Result<void> ReadWholeFile(const FsView& view, std::unique_ptr<unsigned char[]>& out,
                                 unsigned long& out_bytes) {
    return ReadFilePrefix(view, ~0UL, out, out_bytes);
}

base::Result<void> ReadFilePrefix(const FsView& view, unsigned long limit,
                                  std::unique_ptr<unsigned char[]>& out, unsigned long& out_bytes) {
    const base::Result<FsNode> kNode = view.ops->lookup(view.self, view.rest);
    if (!kNode.ok()) {
        return kNode.error();
    }
    FsStat                   probe{};
    const base::Result<void> kProbed = view.ops->stat(view.self, kNode.value(), probe);
    if (!kProbed.ok()) {
        return kProbed.error();
    }
    const auto                       kBytes = std::min(probe.size, limit);
    std::unique_ptr<unsigned char[]> buffer(new (std::nothrow) unsigned char[kBytes]);
    if (!buffer) {
        return base::KernelError::kOutOfMemory;
    }
    const base::Result<unsigned long> kGot =
        view.ops->read(view.self, kNode.value(), 0, buffer.get(), kBytes);
    if (!kGot.ok()) {
        return kGot.error();
    }
    if (kGot.value() != kBytes) {
        return base::KernelError::kIOError;
    }
    out       = std::move(buffer);
    out_bytes = kBytes;
    return {};
}

}  // namespace cinux::fs

/**
 * @file    ramfs.cpp
 * @brief   The ramfs payload: heap-grown file bytes on a named tree.
 *
 * The climb lives in dir_tree.hpp — this file only owns what makes
 * ramfs ramfs: the byte buffer of each file, its growth, its zeroed
 * gaps, and the one spinlock held across every operation. File bytes
 * are owned through unique_ptr, so buffer and node end together; the
 * each parent-child edge owns one node reference, as does each open
 * descriptor. Removing a name drops the tree owner; the last owner
 * destroys the node. The chain is tended by the tree.
 *
 * @author  Charliechen114514
 * @date    2026-10-07
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_fs
 * @copyright Copyright (c) 2026
 */

#include "kernel/fs/ramfs/ramfs.hpp"

#include <stdint.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <string_view>
#include <utility>

#include "cinux/math.hpp"
#include "cinux/memory.hpp"
#include "cinux/path.hpp"
#include "cinux/ref_count.hpp"
#include "cinux/result.hpp"
#include "kernel/fs/dir_tree.hpp"
#include "kernel/fs/fs_config.hpp"
#include "kernel/fs/permissions.hpp"
#include "kernel/fs/ramfs/ramfs_config.hpp"
#include "kernel/fs/vfs.hpp"
#include "kernel/proc/credentials.hpp"
#include "kernel/proc/spinlock.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/time/clock.hpp"

namespace cinux::fs {

/**
 * @brief   One ramfs node: the tree half plus the byte-buffer half.
 * @note    File-private on purpose; handles going out carry FsNode.
 * @since   0.1.0
 * @ingroup kernel_fs
 */
struct RamNode : DirNode<RamNode> {
    std::unique_ptr<unsigned char[]> data;
    unsigned long                    capacity = 0;
    unsigned long                    size     = 0;
    base::RefCount<>                 references;
    bool                             linked = true;
    std::uint32_t                    mode = kFsFileMode, uid = 0, gid = 0;
    unsigned long long               atime = time::RealtimeNanoseconds() / 1000000000ULL;
    unsigned long long               mtime = atime;
    unsigned long long               ctime = atime;

    void release_ref() {
        if (references.release()) {
            delete this;
        }
    }
};

namespace {

// File sizes come from callers. Check before both alignment and allocation,
// and publish a replacement only after copying existing bytes. A vector's
// growth cannot report a recoverable allocation failure without exceptions.
bool reserve_bytes(RamNode& node, unsigned long needed) {
    if (needed <= node.capacity) {
        return true;
    }
    constexpr auto kMax = static_cast<unsigned long>(std::numeric_limits<std::ptrdiff_t>::max());
    if (needed > kMax - (kRamfsGrowthAlign - 1)) {
        return false;
    }
    const auto                       kCapacity = base::math::AlignUp(needed, kRamfsGrowthAlign);
    std::unique_ptr<unsigned char[]> grown{new (std::nothrow) unsigned char[kCapacity]};
    if (!grown) {
        return false;
    }
    if (node.size != 0) {
        std::copy_n(node.data.get(), node.size, grown.get());
    }
    node.data     = std::move(grown);
    node.capacity = kCapacity;
    return true;
}

void changed(RamNode& node) {
    node.mtime = node.ctime = time::RealtimeNanoseconds() / 1000000000ULL;
}

bool name_is_new(std::string_view name) {
    return !name.empty() && name.size() + 1 <= kFsNameMax && !name.contains('/');
}

base::Result<RamNode*> walk_checked(RamNode& root, std::string_view path,
                                    const Credentials* subject = nullptr) {
    const auto       credentials = subject != nullptr ? *subject : proc::CurrentCredentials();
    RamNode*         current     = &root;
    base::PathCursor walk{path};
    std::string_view part;
    while (base::NextComponent(walk, part)) {
        if (current->type != InodeType::kDirectory) {
            return base::KernelError::kNotADirectory;
        }
        if (!Allows(current->mode, current->uid, current->gid, credentials, 1)) {
            return base::KernelError::kPermissionDenied;
        }
        if (part == ".") {
            continue;
        }
        if (part == "..") {
            return base::KernelError::kNotSupported;
        }
        current = current->find(part);
        if (current == nullptr) {
            return base::KernelError::kNotFound;
        }
    }
    return current;
}

void initialize_owner(RamNode& node, const RamNode& parent, unsigned mode, InodeType type) {
    const auto credentials = proc::CurrentCredentials();
    node.mode = (type == InodeType::kDirectory ? 0040000U : 0100000U) | (mode & 07777U);
    node.uid  = credentials.uid;
    node.gid  = (parent.mode & 02000U) != 0 ? parent.gid : credentials.gid;
    if (type == InodeType::kDirectory) {
        node.mode |= parent.mode & 02000U;
    }
}

base::Result<RamNode*> open_dir(RamNode& root, std::string_view dir_path) {
    const base::Result<RamNode*> kFound = walk_checked(root, dir_path);
    if (!kFound.ok()) {
        return kFound.error();
    }
    RamNode* const kDir = kFound.value();
    if (kDir->type != InodeType::kDirectory) {
        return base::KernelError::kNotADirectory;
    }
    return kDir;
}

base::Result<RamNode*> make_node(RamNode& root, unsigned long& next_ino, std::string_view path,
                                 InodeType type, unsigned mode) {
    std::string_view            parent_path;
    std::string_view            leaf;
    [[maybe_unused]] const bool kHadSlash = base::SplitLeaf(path, parent_path, leaf);
    if (!name_is_new(leaf)) {
        return base::KernelError::kInvalidArgument;
    }
    const base::Result<RamNode*> kDir = open_dir(root, parent_path);
    if (!kDir.ok()) {
        return kDir.error();
    }
    const auto credentials = proc::CurrentCredentials();
    if (!Allows(kDir.value()->mode, kDir.value()->uid, kDir.value()->gid, credentials, 3)) {
        return base::KernelError::kPermissionDenied;
    }
    if (kDir.value()->find(leaf) != nullptr) {
        return base::KernelError::kAlreadyExists;
    }

    auto* const kNode = new (std::nothrow) RamNode{};
    if (kNode == nullptr) {
        return base::KernelError::kOutOfMemory;
    }
    base::CopyBytes(kNode->name, leaf.data(), leaf.size());
    kNode->type = type;
    kNode->ino  = next_ino++;
    initialize_owner(*kNode, *kDir.value(), mode, type);
    kDir.value()->adopt(*kNode);
    changed(*kDir.value());
    return kNode;
}

void destroy_tree(RamNode* node) {
    while (node->first_child != nullptr) {
        RamNode* const kChild = node->first_child;
        node->first_child     = kChild->next_sibling;
        destroy_tree(kChild);
    }
    node->release_ref();
}

FsNode node_handle(RamNode& node) {
    return FsNode{.opaque = &node, .type = node.type, .ino = node.ino, .size = node.size};
}

}  // namespace

RamFs::RamFs() : root_(new RamNode{}) {
    lock_.set_name("ramfs volume");
    root_->type = InodeType::kDirectory;
    root_->ino  = 1;
    root_->mode = kFsDirMode;
}

RamFs::~RamFs() {
    lock_.retire();
    destroy_tree(root_);
}

base::Result<FsNode> RamFs::lookup(std::string_view path) {
    const proc::SpinGuard        kGuard(lock_);
    const base::Result<RamNode*> kFound = walk_checked(*root_, path);
    if (!kFound.ok()) {
        return kFound.error();
    }
    return node_handle(*kFound.value());
}

base::Result<FsNode> RamFs::lookup_access_at(FsNode base, std::string_view path,
                                             const Credentials& credentials, unsigned mask,
                                             bool /*follow*/) {
    const proc::SpinGuard guard(lock_);
    auto*                 anchor = static_cast<RamNode*>(base.opaque);
    if (anchor == nullptr || anchor->type != InodeType::kDirectory) {
        return base::KernelError::kNotADirectory;
    }
    if (path.empty() || path.front() == '/') {
        return base::KernelError::kInvalidArgument;
    }
    const auto found = walk_checked(*anchor, path, &credentials);
    if (!found.ok()) {
        return found.error();
    }
    auto* node = found.value();
    if (!Allows(node->mode, node->uid, node->gid, credentials, mask)) {
        return base::KernelError::kPermissionDenied;
    }
    node->references.retain();
    return node_handle(*node);
}
base::Result<FsNode> RamFs::lookup_access(std::string_view path, const Credentials& credentials,
                                          unsigned mask, bool /*follow*/) {
    const proc::SpinGuard guard(lock_);
    const auto            found = walk_checked(*root_, path, &credentials);
    if (!found.ok()) {
        return found.error();
    }
    auto* node = found.value();
    if (!Allows(node->mode, node->uid, node->gid, credentials, mask)) {
        return base::KernelError::kPermissionDenied;
    }
    node->references.retain();
    return node_handle(*node);
}
base::Result<void> RamFs::chmod(FsNode handle, unsigned mode) {
    const proc::SpinGuard guard(lock_);
    auto*                 node        = static_cast<RamNode*>(handle.opaque);
    const auto            credentials = proc::CurrentCredentials();
    if (credentials.uid != 0 && credentials.uid != node->uid) {
        return base::KernelError::kOperationNotPermitted;
    }
    if (credentials.uid != 0 && !credentials.in_group(node->gid)) {
        mode &= ~02000U;
    }
    node->mode  = (node->mode & 0170000U) | (mode & 07777U);
    node->ctime = time::RealtimeNanoseconds() / 1000000000ULL;
    return {};
}
base::Result<void> RamFs::set_times(FsNode handle, const fs::FsTimes& times) {
    const proc::SpinGuard guard(lock_);
    auto*                 node  = static_cast<RamNode*>(handle.opaque);
    if (!times.set_atime && !times.set_mtime) {
        return {};
    }
    const auto credentials = proc::CurrentCredentials();
    if (credentials.uid != 0 && credentials.uid != node->uid) {
        if (!times.now_only) {
            return base::KernelError::kOperationNotPermitted;
        }
        if (!Allows(node->mode, node->uid, node->gid, credentials, 2)) {
            return base::KernelError::kPermissionDenied;
        }
    }
    const auto now = time::RealtimeNanoseconds() / 1000000000ULL;
    if (times.set_atime) {
        node->atime = static_cast<unsigned long long>(times.atime);
    }
    if (times.set_mtime) {
        node->mtime = static_cast<unsigned long long>(times.mtime);
    }
    node->ctime = now;
    return {};
}
base::Result<FsNode> RamFs::lookup_held(std::string_view path) {
    const proc::SpinGuard kGuard(lock_);
    const auto            kFound = walk_checked(*root_, path);
    if (!kFound.ok()) {
        return kFound.error();
    }
    kFound.value()->references.retain();
    return node_handle(*kFound.value());
}
base::Result<FsNode> RamFs::make_file_held(std::string_view path, unsigned mode) {
    const proc::SpinGuard kGuard(lock_);
    const auto            kMade = make_node(*root_, next_ino_, path, InodeType::kFile, mode);
    if (!kMade.ok()) {
        return kMade.error();
    }
    kMade.value()->references.retain();
    return node_handle(*kMade.value());
}
base::Result<FsNode> RamFs::lookup_at(FsNode base, std::string_view rest) {
    const proc::SpinGuard kGuard(lock_);
    auto* const           kAnchor = static_cast<RamNode*>(base.opaque);
    if (kAnchor == nullptr || kAnchor->type != InodeType::kDirectory ||
        (!rest.empty() && rest.front() == '/')) {
        return base::KernelError::kInvalidArgument;
    }
    const base::Result<RamNode*> kFound = walk_checked(*kAnchor, rest);
    if (!kFound.ok()) {
        return kFound.error();
    }
    kFound.value()->references.retain();
    return node_handle(*kFound.value());
}

base::Result<FsNode> RamFs::make_file_at(FsNode base, std::string_view name, unsigned mode) {
    const proc::SpinGuard kGuard(lock_);
    auto* const           kAnchor = static_cast<RamNode*>(base.opaque);
    if (kAnchor == nullptr || kAnchor->type != InodeType::kDirectory) {
        return base::KernelError::kNotADirectory;
    }
    if (!kAnchor->linked) {
        return base::KernelError::kNotFound;
    }
    if (!name_is_new(name)) {
        return base::KernelError::kInvalidArgument;
    }
    const auto credentials = proc::CurrentCredentials();
    if (!Allows(kAnchor->mode, kAnchor->uid, kAnchor->gid, credentials, 3)) {
        return base::KernelError::kPermissionDenied;
    }
    if (kAnchor->find(name) != nullptr) {
        return base::KernelError::kAlreadyExists;
    }
    auto* const kNode = new (std::nothrow) RamNode{};
    if (kNode == nullptr) {
        return base::KernelError::kOutOfMemory;
    }
    base::CopyBytes(kNode->name, name.data(), name.size());
    kNode->type = InodeType::kFile;
    kNode->ino  = next_ino_++;
    initialize_owner(*kNode, *kAnchor, mode, InodeType::kFile);
    kAnchor->adopt(*kNode);
    changed(*kAnchor);
    kNode->references.retain();
    return node_handle(*kNode);
}

base::Result<FsNode> RamFs::make_file(std::string_view path, unsigned mode) {
    const proc::SpinGuard        kGuard(lock_);
    const base::Result<RamNode*> kMade = make_node(*root_, next_ino_, path, InodeType::kFile, mode);
    if (!kMade.ok()) {
        return kMade.error();
    }
    return node_handle(*kMade.value());
}

base::Result<FsNode> RamFs::make_dir(std::string_view path, unsigned mode) {
    const proc::SpinGuard        kGuard(lock_);
    const base::Result<RamNode*> kMade =
        make_node(*root_, next_ino_, path, InodeType::kDirectory, mode);
    if (!kMade.ok()) {
        return kMade.error();
    }
    return node_handle(*kMade.value());
}

base::Result<void> RamFs::unlink(std::string_view path) {
    const proc::SpinGuard kGuard(lock_);

    std::string_view            parent_path;
    std::string_view            leaf;
    [[maybe_unused]] const bool kHadSlash = base::SplitLeaf(path, parent_path, leaf);
    if (leaf.empty()) {
        return base::KernelError::kInvalidArgument;
    }

    const base::Result<RamNode*> kDirResult = walk_checked(*root_, parent_path);
    if (!kDirResult.ok()) {
        return kDirResult.error();
    }
    RamNode* const kDir = kDirResult.value();
    if (kDir->type != InodeType::kDirectory) {
        return base::KernelError::kNotADirectory;
    }

    const auto credentials = proc::CurrentCredentials();
    if (!Allows(kDir->mode, kDir->uid, kDir->gid, credentials, 3)) {
        return base::KernelError::kPermissionDenied;
    }
    const auto* candidate = kDir->find(leaf);
    if (candidate != nullptr && !MayRemove(kDir->mode, kDir->uid, candidate->uid, credentials)) {
        return base::KernelError::kOperationNotPermitted;
    }
    RamNode* const kVictim = kDir->disown(leaf);
    if (kVictim == nullptr) {
        return base::KernelError::kNotFound;
    }
    if (kVictim->type == InodeType::kDirectory && kVictim->first_child != nullptr) {
        kDir->adopt(*kVictim);
        return base::KernelError::kDirectoryNotEmpty;
    }
    changed(*kDir);
    kVictim->ctime  = time::RealtimeNanoseconds() / 1000000000ULL;
    kVictim->linked = false;
    kVictim->release_ref();
    return {};
}

void RamFs::retain(FsNode node) {
    const proc::SpinGuard kGuard(lock_);
    auto* const           kNode = static_cast<RamNode*>(node.opaque);
    kNode->references.retain();
}

void RamFs::release(FsNode node) {
    const proc::SpinGuard kGuard(lock_);
    auto* const           kNode = static_cast<RamNode*>(node.opaque);
    kNode->release_ref();
}

bool RamFs::readable(FsNode /*node*/) {
    return true;
}

long long RamFs::ioctl(FsNode /*node*/, unsigned long long /*word*/,
                       unsigned long long /*argument*/) {
    return -syscall::kEnotty;
}

base::Result<FsNode> RamFs::adopt_open(FsNode node, std::string_view /*path*/) {
    retain(node);
    return node;
}

base::Result<void> RamFs::stat(FsNode node, FsStat& probed) {
    const proc::SpinGuard kGuard(lock_);
    const auto* const     kNode = static_cast<const RamNode*>(node.opaque);
    probed.ino                  = kNode->ino;
    probed.mode                 = kNode->mode;
    probed.uid                  = kNode->uid;
    probed.gid                  = kNode->gid;
    probed.links                = kNode->linked ? 1UL : 0UL;
    if (kNode->linked && kNode->type == InodeType::kDirectory) {
        probed.links = 2;
        for (auto* child = kNode->first_child; child != nullptr; child = child->next_sibling) {
            if (child->type == InodeType::kDirectory) {
                ++probed.links;
            }
        }
    }
    probed.size                 = kNode->type == InodeType::kDirectory ? 0UL : kNode->size;
    probed.mtime                = kNode->mtime;
    probed.atime                = kNode->atime;
    probed.ctime                = kNode->ctime;
    return {};
}

base::Result<unsigned long> RamFs::read(FsNode node, unsigned long offset, void* sink,
                                        unsigned long count) {
    const proc::SpinGuard kGuard(lock_);
    auto* const           kFile = static_cast<RamNode*>(node.opaque);
    if (kFile->type != InodeType::kFile) {
        return base::KernelError::kIsADirectory;
    }
    if (offset >= kFile->size) {
        return 0UL;
    }
    const unsigned long kBytes = std::min(count, kFile->size - offset);
    std::copy_n(kFile->data.get() + offset, kBytes, static_cast<unsigned char*>(sink));
    const auto now = time::RealtimeNanoseconds() / 1000000000ULL;
    if (kBytes != 0 && (kFile->atime <= kFile->mtime || kFile->atime <= kFile->ctime ||
                        (now >= kFile->atime && now - kFile->atime >= 86400))) {
        kFile->atime = now;
    }
    return kBytes;
}

base::Result<unsigned long> RamFs::write(FsNode node, unsigned long offset, const void* source,
                                         unsigned long count) {
    const proc::SpinGuard kGuard(lock_);
    return write_locked(node, offset, source, count);
}

base::Result<unsigned long> RamFs::append(FsNode node, unsigned long& offset, const void* source,
                                          unsigned long count) {
    const proc::SpinGuard kGuard(lock_);
    const auto* const     kFile = static_cast<const RamNode*>(node.opaque);
    const unsigned long   kEnd  = kFile->size;
    const auto            kPut  = write_locked(node, kEnd, source, count);
    if (kPut.ok()) {
        offset = kEnd + kPut.value();
    }
    return kPut;
}

base::Result<void> RamFs::truncate(FsNode node, unsigned long length) {
    const proc::SpinGuard kGuard(lock_);
    auto* const           kFile = static_cast<RamNode*>(node.opaque);
    if (kFile->type != InodeType::kFile) {
        return base::KernelError::kIsADirectory;
    }
    if (!reserve_bytes(*kFile, length)) {
        return base::KernelError::kOutOfMemory;
    }
    if (length > kFile->size) {
        std::fill_n(kFile->data.get() + kFile->size, length - kFile->size, 0);
    }
    kFile->size = length;
    changed(*kFile);
    return {};
}

base::Result<unsigned long> RamFs::write_locked(FsNode node, unsigned long offset,
                                                const void* source, unsigned long count) {
    auto* const kFile = static_cast<RamNode*>(node.opaque);
    if (kFile->type != InodeType::kFile) {
        return base::KernelError::kIsADirectory;
    }
    if (count == 0) {
        return 0UL;
    }

    if (count > std::numeric_limits<unsigned long>::max() - offset) {
        return base::KernelError::kInvalidArgument;
    }
    const unsigned long kNeeded = offset + count;
    if (!reserve_bytes(*kFile, kNeeded)) {
        return base::KernelError::kOutOfMemory;
    }
    if (offset > kFile->size) {
        std::fill_n(kFile->data.get() + kFile->size, offset - kFile->size, 0);
    }
    std::copy_n(static_cast<const unsigned char*>(source), count, kFile->data.get() + offset);
    kFile->size = std::max(kFile->size, kNeeded);
    changed(*kFile);
    return count;
}

base::Result<bool> RamFs::read_dir(FsNode node, unsigned long index, FsDirent& entry) {
    const proc::SpinGuard kGuard(lock_);
    auto* const           kDir = static_cast<RamNode*>(node.opaque);
    if (kDir->type != InodeType::kDirectory) {
        return base::KernelError::kNotADirectory;
    }

    RamNode* const kChild = kDir->child_at(index);
    if (kChild == nullptr) {
        return false;
    }
    base::CopyBytes(entry.name, kChild->name, kFsNameMax);
    entry.type = kChild->type;
    entry.ino  = kChild->ino;
    return true;
}

}  // namespace cinux::fs

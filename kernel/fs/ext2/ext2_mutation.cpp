#include "kernel/fs/ext2/ext2_mutation.hpp"

#include <memory>

#include "cinux/assert.hpp"
#include "kernel/arch/irq_guard.hpp"
#include "kernel/drivers/block/block_device_concept.hpp"
#include "kernel/fs/ext2/ext2.hpp"
#include "kernel/fs/vfs.hpp"
#include "kernel/proc/spinlock.hpp"

namespace cinux::fs::ext2 {

Ext2::Mutation::Mutation(Ext2& volume)
    : volume_(volume),
      batch_(volume.cache_),
      before_(std::make_unique<State>(volume.sb_, volume.groups_)) {
    base::safety::Check(volume.mutation_ == nullptr, "nested volume mutation");
    volume.mutation_ = this;
}
Ext2::Mutation::~Mutation() {
    if (!committed_) {
        volume_.sb_ = before_->superblock;
        volume_.groups_ = before_->groups;
    }
    volume_.mutation_ = nullptr;
}
bool Ext2::Mutation::commit() {
    committed_ = !failed_ && batch_.commit();
    return committed_;
}
bool Ext2::read_storage(driver::Lba first, void* sink, unsigned long bytes) {
    return mutation_ == nullptr ? cache_.read(first, sink, bytes)
                                : mutation_->read(first, sink, bytes);
}
bool Ext2::patch_storage(driver::Lba first, unsigned long offset, unsigned long bytes,
                         const void* source) {
    return mutation_ == nullptr ? cache_.patch(first, offset, bytes, source)
                                : mutation_->patch(first, offset, bytes, source);
}
bool Ext2::has_hold(unsigned long ino) {
    const arch::IrqGuard kIrq;
    const auto           kGuard = hold_gate_.guard();
    return held_.contains(ino);
}

void Ext2::retain_locked(FsNode node) {
    // Only the writer can insert/erase, so a missing key stays missing
    // while allocating a node outside the IRQ-masked section.
    if (const auto kHeld = held_.find(node.ino); kHeld != held_.end()) {
        const arch::IrqGuard kIrq;
        const auto           kGuard = hold_gate_.guard();
        ++kHeld->second;
        return;
    }
    decltype(held_) pending;
    pending.emplace(node.ino, 1UL);
    const arch::IrqGuard kIrq;
    const auto           kGuard = hold_gate_.guard();
    held_.merge(pending);
}
void Ext2::retain(FsNode node) {
    const proc::MutexGuard kGate(write_gate_);
    retain_locked(node);
}
bool Ext2::reap_inode(unsigned long ino) {
    const auto kInode = read_inode(ino);
    if (!kInode.ok()) {
        return false;
    }
    if (kInode.value().i_links_count != 0) {
        return true;
    }
    Mutation mutation(*this);
    Inode    dead = kInode.value();
    dead.i_dtime  = clock_ == nullptr ? sb_.s_mkfs_time : now_stamp();
    free_data_blocks(dead);
    if (!write_inode(ino, dead)) {
        return false;
    }
    free_inode(ino);
    return mutation.commit();
}
void Ext2::release(FsNode node) {
    const arch::IrqGuard kIrq;
    const auto           kGuard = hold_gate_.guard();
    const auto           kHeld  = held_.find(node.ino);
    base::safety::Check(kHeld != held_.end() && kHeld->second != 0, "unowned ext2 inode release");
    --kHeld->second;
}

bool Ext2::reap_pending() {
    // The writer gate prevents resurrection while the disk operation sleeps.
    // Leave a failed key at zero so the next sync can retry it.
    for (auto next = held_.begin(); next != held_.end();) {
        const auto kCurrent = next++;
        {
            const arch::IrqGuard kIrq;
            const auto           kGuard = hold_gate_.guard();
            if (kCurrent->second != 0) {
                continue;
            }
        }
        if (!reap_inode(kCurrent->first)) {
            return false;
        }
        decltype(held_)::node_type retired;
        const arch::IrqGuard       kIrq;
        const auto                 kGuard = hold_gate_.guard();
        retired                           = held_.extract(kCurrent);
        // retired releases the node after both guards leave scope.
    }
    return true;
}
}  // namespace cinux::fs::ext2

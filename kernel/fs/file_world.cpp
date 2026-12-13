/**
 * @file    file_world.cpp
 * @brief   Wiring the world: one queue, one volume, one root mount.
 *
 * @author  Charliechen114514
 * @date    2026-10-11
 * @version 0.3
 * @since   0.1.0
 * @ingroup kernel_fs
 * @copyright Copyright (c) 2026
 */

#include "kernel/fs/file_world.hpp"

#include <optional>

#include "cinux/assert.hpp"
#include "kernel/arch/console_world.hpp"
#include "kernel/fs/block_volume.hpp"
#include "kernel/fs/device_tree.hpp"
#include "kernel/fs/kernel_vfs.hpp"
#include "kernel/fs/procfs/procfs_init.hpp"

namespace cinux::fs {

fs::DevFs& FileWorld::devices() {
    return devfs_;
}

void FileWorld::init(driver::BlockPort& root_port, unsigned long long (*wall_clock)()) {
    if (seated_) {
        return;
    }
    // Only the empty owner is initialized under a static guard. Constructing
    // the cache can grow the heap and mounting sleeps on the block queue.
    static constinit std::optional<BlockVolume> root;
    auto&                                       volume = root.emplace(root_port, wall_clock);
    base::safety::Check(volume.mount(vfs_, "/"), "ext2 root mount failed");

    // The console world -- key taps, input event seats, the disk model
    // rows -- is the port's own word and grows through the arch hook
    // right after the mounts; the tree itself is shared.
    arch::SeatConsoleWorld(devfs_);
    const base::Result<void> kDevices = vfs_.mount("/dev", devfs_, "devtmpfs");
    base::safety::Check(kDevices.ok(), "devfs mount failed");

    WireKernelProcSource(procfs_);
    const base::Result<void> kFacts = vfs_.mount("/proc", procfs_, "proc");
    base::safety::Check(kFacts.ok(), "procfs mount failed");
    seated_ = true;
}

Vfs& FileWorld::vfs() {
    return vfs_;
}

Vfs& kernel_vfs() {
    return FileWorld::self().vfs();
}

base::Result<void> FileWorld::seat_console_streams(FileTable& table) {
    return SeatConsoleStreams(vfs_, table);
}

}  // namespace cinux::fs

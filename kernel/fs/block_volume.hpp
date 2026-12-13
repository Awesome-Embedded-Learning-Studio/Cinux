/**
 * @file    block_volume.hpp
 * @brief   Owning block queue, page cache and ext2 filesystem for a single mount.
 * @ingroup kernel_fs
 */
#pragma once

#include <string_view>

#include "kernel/drivers/block/block_cache.hpp"
#include "kernel/drivers/block/block_queue.hpp"
#include "kernel/fs/ext2/ext2.hpp"

namespace cinux::driver {
class BlockPort;
}

namespace cinux::fs {

class Vfs;

/**
 * @brief Own the nonmovable backend chain in dependency order.
 * @note  The supplied port must outlive this object. A successful mount
 *        borrows the filesystem, so the owner must outlive all VFS users.
 */
class BlockVolume {
public:
    /// Bind the port and choose a cache budget from available physical memory.
    explicit BlockVolume(driver::BlockPort& port, ext2::Ext2::ClockFn clock = nullptr);

    /// Read the on-disk metadata and publish the backend from a schedulable task.
    [[nodiscard]] bool mount(Vfs& vfs, std::string_view path);

private:
    driver::BlockQueue queue_;
    driver::BlockCache cache_;
    ext2::Ext2         volume_;
};

}  // namespace cinux::fs

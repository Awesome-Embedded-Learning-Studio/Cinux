/**
 * @file    block_volume.cpp
 * @brief   The block-volume ladder, in one place.
 *
 * @author  Charliechen114514
 * @date    2026-11-15
 * @version 0.1.0
 * @since   0.1.0
 * @ingroup kernel_fs
 * @copyright Copyright (c) 2026
 */

#include "kernel/fs/block_volume.hpp"

#include <algorithm>
#include <string_view>

#include "kernel/arch/page.hpp"
#include "kernel/drivers/block/block_cache.hpp"
#include "kernel/drivers/block/block_config.hpp"
#include "kernel/drivers/block/block_device_concept.hpp"
#include "kernel/drivers/block/block_queue.hpp"
#include "kernel/fs/ext2/ext2.hpp"
#include "kernel/fs/vfs.hpp"
#include "kernel/mm/pmm.hpp"

namespace cinux::fs {

namespace {

unsigned long cache_slots() {
    const auto kAvailable = mm::Pmm::self().free_page_count() * arch::page::kSize;
    const auto kBudget =
        std::min(kAvailable / driver::kBlockCacheMemoryDivisor, driver::kBlockCacheMaxBytes);
    return kBudget / (driver::kCachePageSectors * driver::kSectorBytes);
}

}  // namespace

BlockVolume::BlockVolume(driver::BlockPort& port, ext2::Ext2::ClockFn clock)
    : queue_(port), cache_(queue_, cache_slots()), volume_(cache_, clock) {}

bool BlockVolume::mount(Vfs& vfs, std::string_view path) {
    return volume_.mount().ok() && vfs.mount(path, volume_, "ext2").ok();
}

}  // namespace cinux::fs

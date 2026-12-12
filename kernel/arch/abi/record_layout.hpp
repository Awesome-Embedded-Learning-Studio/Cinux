/**
 * @file    record_layout.hpp
 * @brief   Field descriptions shared by ports with different record padding.
 * @author  Charliechen114514
 * @date    2026-12-12
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace cinux::arch::abi {

/// Byte offsets and widths used by the stat and stat64 encoders.
struct StatLayout {
    unsigned long bytes;
    unsigned long dev_off, dev_size;
    unsigned long ino_off, ino_size;
    unsigned long ino_low_off, ino_low_size;  ///< legacy 32-bit ino, zero when absent
    unsigned long mode_off, mode_size;
    unsigned long links_off, links_size;
    unsigned long uid_off, uid_size;
    unsigned long gid_off, gid_size;
    unsigned long rdev_off, rdev_size;
    unsigned long size_off, size_size;
    unsigned long blksize_off, blksize_size;
    unsigned long blocks_off, blocks_size;
    unsigned long atime_off, atime_nsec_off;
    unsigned long mtime_off, mtime_nsec_off;
    unsigned long ctime_off, ctime_nsec_off;
    unsigned long time_size;
};

/// Byte offsets and widths used by the fb_fix_screeninfo encoder.
struct FbFixLayout {
    unsigned long bytes;
    unsigned long smem_start_off, smem_start_size;
    unsigned long smem_len_off;
    unsigned long line_length_off;
    unsigned long mmio_start_off, mmio_start_size;
    unsigned long mmio_len_off;
    unsigned long capabilities_off;
};

}  // namespace cinux::arch::abi

/**
 * @file    abi.hpp
 * @brief   The armv7 user-ABI facts a loader or a syscall bridge must
 *          know: which ELF images may run, and how wide one ABI word is.
 *
 * These are not kernel build properties. An armv7 kernel may be compiled
 * with any word width the toolchain picks and still run only 32-bit
 * images; the word width of the initial stack, the ELF class it accepts,
 * and the machine number stamped in the header all come from the target
 * ABI, so they live with the ISA and not with the loader.
 *
 * @author  Charliechen114514
 * @date    2026-11-13
 * @version 0.1.0
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

#include <cstdint>

#include "kernel/arch/abi/record_layout.hpp"

namespace cinux::arch::abi {

/// ELF class this ABI runs: 1 is ELFCLASS32.
inline constexpr std::uint8_t kElfClass = 1;

/// ELF machine number this ABI runs: 0x28 is EM_ARM.
inline constexpr std::uint16_t kElfMachine = 0x28;

/// One word of the exec initial-stack ABI: the armv7 startup frame
/// speaks 4-byte words whatever the kernel build's own word width is.
using AbiWord = unsigned long;
using TimeWord = std::int32_t;
static_assert(sizeof(AbiWord) == 4);

/// The EABI record: mixed widths, 96 bytes, the shape the ABI defines.
inline constexpr StatLayout kStatLayout = {
    .bytes           = 96,
    .dev_off         = 0,
    .dev_size        = 8,
    .ino_off         = 88,
    .ino_size        = 8,
    .ino_low_off     = 12,
    .ino_low_size    = 4,
    .mode_off        = 16,
    .mode_size       = 4,
    .links_off       = 20,
    .links_size      = 4,
    .uid_off         = 24,
    .uid_size        = 4,
    .gid_off         = 28,
    .gid_size        = 4,
    .rdev_off        = 32,
    .rdev_size       = 8,
    .size_off        = 44,
    .size_size       = 8,
    .blksize_off     = 52,
    .blksize_size    = 4,
    .blocks_off      = 56,
    .blocks_size     = 8,
    .atime_off       = 64,
    .atime_nsec_off  = 68,
    .mtime_off       = 72,
    .mtime_nsec_off  = 76,
    .ctime_off       = 80,
    .ctime_nsec_off  = 84,
    .time_size       = 4,
};

/**
 * @brief The EABI stat64 record, the shape _FILE_OFFSET_BITS=64 callers
 *        read: 104 bytes, size at 48, ino at 96.
 * @note  A caller that asks for stat64 while the kernel writes the
 *        32-bit stat record reads its size from inside the block count
 *        and its inode from past the end -- which is how a tool like
 *        cat ends up writing through a null pointer.
 */
inline constexpr StatLayout kStat64Layout = {
    .bytes           = 104,
    .dev_off         = 0,
    .dev_size        = 8,
    .ino_off         = 96,
    .ino_size        = 8,
    .ino_low_off     = 12,
    .ino_low_size    = 4,
    .mode_off        = 16,
    .mode_size       = 4,
    .links_off       = 20,
    .links_size      = 4,
    .uid_off         = 24,
    .uid_size        = 4,
    .gid_off         = 28,
    .gid_size        = 4,
    .rdev_off        = 32,
    .rdev_size       = 8,
    .size_off        = 48,
    .size_size       = 8,
    .blksize_off     = 56,
    .blksize_size    = 4,
    .blocks_off      = 64,
    .blocks_size     = 8,
    .atime_off       = 72,
    .atime_nsec_off  = 76,
    .mtime_off       = 80,
    .mtime_nsec_off  = 84,
    .ctime_off       = 88,
    .ctime_nsec_off  = 92,
    .time_size       = 4,
};

inline constexpr FbFixLayout kFbFixLayout = {
    .bytes            = 64,
    .smem_start_off   = 16,
    .smem_start_size  = 4,
    .smem_len_off     = 20,
    .line_length_off  = 44,
    .mmio_start_off   = 48,
    .mmio_start_size  = 4,
    .mmio_len_off     = 52,
    .capabilities_off = 60,
};

}  // namespace cinux::arch::abi

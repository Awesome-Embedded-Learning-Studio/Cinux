/**
 * @file    abi.hpp
 * @brief   The x86-64 user-ABI facts a loader or a syscall bridge must
 *          know: which ELF images may run, and how wide one ABI word is.
 *
 * These are not kernel build properties. An x86-64 kernel may be compiled
 * by a 64-bit host and still run only 64-bit images; the word width of the
 * initial stack, the ELF class it accepts, and the machine number stamped
 * in the header all come from the target ABI, so they live with the ISA
 * and not with the loader.
 *
 * @author  Charliechen114514
 * @date    2026-11-12
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

#include <cstdint>

#include "kernel/arch/abi/record_layout.hpp"

namespace cinux::arch::abi {

/// ELF class this ABI runs: 2 is ELFCLASS64.
inline constexpr std::uint8_t kElfClass = 2;

/// ELF machine number this ABI runs: 0x3E is EM_X86_64.
inline constexpr std::uint16_t kElfMachine = 0x3E;

/// One word of the exec initial-stack ABI: the System V startup frame
/// speaks 8-byte words whatever the kernel build's own word width is.
using AbiWord = unsigned long long;
using TimeWord = std::int64_t;
static_assert(sizeof(AbiWord) == 8);

/// The x86-64 record: eight-byte fields, the shape Linux documents.
inline constexpr StatLayout kStatLayout = {
    .bytes           = 144,
    .dev_off         = 0,
    .dev_size        = 8,
    .ino_off         = 8,
    .ino_size        = 8,
    .ino_low_off     = 0,
    .ino_low_size    = 0,
    .mode_off        = 24,
    .mode_size       = 4,
    .links_off       = 16,
    .links_size      = 8,
    .uid_off         = 28,
    .uid_size        = 4,
    .gid_off         = 32,
    .gid_size        = 4,
    .rdev_off        = 40,
    .rdev_size       = 8,
    .size_off        = 48,
    .size_size       = 8,
    .blksize_off     = 56,
    .blksize_size    = 8,
    .blocks_off      = 64,
    .blocks_size     = 8,
    .atime_off       = 72,
    .atime_nsec_off  = 80,
    .mtime_off       = 88,
    .mtime_nsec_off  = 96,
    .ctime_off       = 104,
    .ctime_nsec_off  = 112,
    .time_size       = 8,
};

/**
 * @brief The 64-bit stat record: the shape EABI's stat64 spells.
 * @note  A 64-bit port has one stat record, so this names the same
 *        layout there. EABI's stat64 is not its stat: every field is
 *        wider, so size and ino sit four and eight bytes later.
 */
inline constexpr StatLayout kStat64Layout = kStatLayout;

/// x86-64: eight-byte `unsigned long`s, 80 bytes with alignment holes.
inline constexpr FbFixLayout kFbFixLayout = {
    .bytes            = 80,
    .smem_start_off   = 16,
    .smem_start_size  = 8,
    .smem_len_off     = 24,
    .line_length_off  = 48,
    .mmio_start_off   = 56,
    .mmio_start_size  = 8,
    .mmio_len_off     = 64,
    .capabilities_off = 72,
};

}  // namespace cinux::arch::abi

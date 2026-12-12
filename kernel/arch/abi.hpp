/**
 * @file    abi.hpp
 * @brief   The user-ABI facts of the architecture this tree is built for.
 *
 * The port supplies the machine tags, word types and padded records.
 * The native Linux records below have the same field order on both ports.
 *
 * @author  Charliechen114514
 * @date    2026-11-12
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

#include "cinux/port/abi.hpp"

namespace cinux::arch::abi {

constexpr unsigned long kAbiWordBytes         = sizeof(AbiWord);
constexpr unsigned long kSiginfoPayloadOffset = kAbiWordBytes == 8 ? 16 : 12;

/// Both supported native ABIs encode iovec as two consecutive unsigned words.
struct IoVector {
    AbiWord base;
    AbiWord bytes;
};
static_assert(sizeof(IoVector) == 2 * kAbiWordBytes);

/// Native rt_sigaction: three words followed by a 64-bit signal set.
struct SigActionLayout {
    unsigned long bytes;
    unsigned long handler_off, handler_size;
    unsigned long flags_off, flags_size;
    unsigned long restorer_off, restorer_size;
    unsigned long mask_off, mask_size;
};

constexpr SigActionLayout kSigActionLayout = {
    .bytes         = 3 * kAbiWordBytes + 8,
    .handler_off   = 0,
    .handler_size  = kAbiWordBytes,
    .flags_off     = kAbiWordBytes,
    .flags_size    = kAbiWordBytes,
    .restorer_off  = 2 * kAbiWordBytes,
    .restorer_size = kAbiWordBytes,
    .mask_off      = 3 * kAbiWordBytes,
    .mask_size     = 8,
};

/// These are the native time records, not the separate time64 syscalls.
struct Timeval {
    TimeWord seconds;
    TimeWord microseconds;
};

struct Itimerval {
    Timeval interval;
    Timeval value;
};

static_assert(sizeof(Timeval) == 2 * sizeof(TimeWord));
static_assert(sizeof(Itimerval) == 2 * sizeof(Timeval));

struct TimePairLayout {
    unsigned long bytes;
    unsigned long seconds_off, seconds_size;
    unsigned long nanoseconds_off, nanoseconds_size;
};

constexpr TimePairLayout kTimespecLayout = {
    .bytes            = sizeof(Timeval),
    .seconds_off      = 0,
    .seconds_size     = sizeof(TimeWord),
    .nanoseconds_off  = sizeof(TimeWord),
    .nanoseconds_size = sizeof(TimeWord),
};
constexpr TimePairLayout kTimevalLayout = kTimespecLayout;
constexpr TimePairLayout kTime64Layout  = {
    .bytes            = 16,
    .seconds_off      = 0,
    .seconds_size     = 8,
    .nanoseconds_off  = 8,
    .nanoseconds_size = 8,
};

/// Linux input_event: native timeval, u16 type, u16 code, s32 value.
struct InputEventLayout {
    unsigned long bytes;
    unsigned long seconds_off, seconds_size;
    unsigned long micros_off, micros_size;
    unsigned long type_off, type_size;
    unsigned long code_off, code_size;
    unsigned long value_off, value_size;
};

constexpr InputEventLayout kInputEventLayout = {
    .bytes        = sizeof(Timeval) + 8,
    .seconds_off  = 0,
    .seconds_size = sizeof(TimeWord),
    .micros_off   = sizeof(TimeWord),
    .micros_size  = sizeof(TimeWord),
    .type_off     = sizeof(Timeval),
    .type_size    = 2,
    .code_off     = sizeof(Timeval) + 2,
    .code_size    = 2,
    .value_off    = sizeof(Timeval) + 4,
    .value_size   = 4,
};

}  // namespace cinux::arch::abi

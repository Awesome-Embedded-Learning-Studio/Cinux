/** @file sys_eventfd.hpp
 * @brief Event counters used to wake native process event loops.
 */
#pragma once
#include "kernel/syscall/syscall.hpp"
namespace cinux::fs {
struct OpenFile;
}
namespace cinux::syscall {
/**
 * @brief Create an event counter with descriptor and semaphore flags.
 * @return The result or a negative Linux errno.
 */
long long HandleEventfd2(const SyscallFrame& frame);
/**
 * @brief Answer readiness when the open belongs to an event counter.
 * @param[in] file The eventfd open description being polled.
 * @param[in] events Poll event bits the caller cares about.
 * @param[out] ready Receives the bits that are ready now.
 * @param[out] write_sequence Optional successful-write sequence for edge notifications.
 * @param[out] read_sequence Optional successful-read sequence for writable notifications.
 * @return true for an event counter, false for another open description.
 */
bool      PollEventCounter(const fs::OpenFile* file, unsigned int events, unsigned short& ready,
                           unsigned long long* write_sequence = nullptr,
                           unsigned long long* read_sequence  = nullptr);
}

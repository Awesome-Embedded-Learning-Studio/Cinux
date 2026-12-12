/**
 * @file    syscall_internal.hpp
 * @brief   Internal helpers shared across syscall families.
 *
 * @author  Charliechen114514
 * @date    2026-10-07
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_syscall
 * @copyright Copyright (c) 2026
 */

#pragma once

#include "cinux/result.hpp"
#include "kernel/fs/open_file.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/user_range.hpp"

namespace cinux::syscall {

/**
 * @brief         Translates a KernelError into its Linux errno value.
 * @param[in]     error   The error the kernel side produced.
 * @return        The errno ring 3 expects, negated by the caller.
 * @since         0.1.0
 * @ingroup       kernel_syscall
 */
int ErrnoFrom(base::KernelError error);

/**
 * @brief         Tears one span of a task's world down to unmapped.
 * @param[in]     self    The task whose range register and space change.
 * @param[in]     start   First byte of the span, page-aligned.
 * @param[in]     bytes   Length of the span, page-multiple.
 * @return        The range register's own verdict; the page sweep runs
 *                only when it succeeds.
 * @note          The corridor munmap walks and a fixed mmap borrows:
 *                overlapping ranges leave the register, and pages still
 *                standing in the tables come out frame by frame. A task
 *                without a live space keeps the bookkeeping alone.
 * @since         0.4.0
 * @ingroup       kernel_syscall
 */
base::Result<void> ReclaimUserSpan(const proc::Task& self, unsigned long start,
                                   unsigned long bytes);

/**
 * @brief         Copies a path from ring 3 into kernel storage.
 * @param[in]     source   The user address of the path.
 * @param[out]    out      Kernel storage, at least cap bytes.
 * @param[in]     cap      How many bytes out holds.
 * @return        The path length, or a negative errno (-kEfault,
 *                -kEinval for empty or over-long).
 * @since         0.1.0
 * @ingroup       kernel_syscall
 */
long long CopyUserPath(Word source, char* out, unsigned long cap);

/**
 * @brief         Copies a ring-3 path and lays it on the caller's cwd.
 * @param[in]     source   The user address of the path, relative or
 *                         absolute.
 * @param[out]    out      Kernel storage for the absolute result.
 * @param[in]     cap      How many bytes out holds.
 * @return        The folded path length, or a negative errno
 *                (-kEfault, -kEinval, -kEnametoolong when folding
 *                overflows).
 * @note          The corridor every path syscall walks: dots fold away,
 *                dot-dot pops, and a relative path lands under the
 *                calling task's working directory.
 * @since         0.3.0
 * @ingroup       kernel_syscall
 */
long long FoldUserPath(Word source, char* out, unsigned long cap);

/**
 * @brief         Resolve one snapshot of a user path for a directory-relative call.
 * @return        Path length, or a negative errno.
 * @note          Output holds at least fs::kFsPathMax bytes. Absolute and
 *                AT_FDCWD paths become absolute. A name under a live
 *                directory remains relative for the backend to walk.
 * @since         0.3.0
 * @ingroup       kernel_syscall
 */
long long ResolveUserPathAt(Word descriptor, Word address, char* output);

/**
 * @brief         The task currently holding the CPU.
 * @return        The task whose syscall this is.
 * @since         0.1.0
 * @ingroup       kernel_syscall
 */
proc::Task* CurrentTask();

/**
 * @brief Current RLIMIT_NOFILE soft limit, bounded by the nr_open ceiling.
 * @return Exclusive descriptor ceiling for new allocations.
 */
unsigned long FileDescriptorLimit();

/**
 * @brief         Range-checks a descriptor and hands back its live open.
 * @param[in]     descriptor   The number ring 3 offered.
 * @return        The open, or kInvalidArgument (out of range),
 *                kNotFound (no open file there).
 * @since         0.1.0
 * @ingroup       kernel_syscall
 */
base::Result<base::Shared<fs::OpenFile>> LiveSlot(Word descriptor);

}  // namespace cinux::syscall

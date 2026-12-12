#include "kernel/syscall/io/sys_write.hpp"

#include "cinux/bit_ops/bitmask.hpp"
#include "cinux/result.hpp"
#include "cinux/shared.hpp"
#include "kernel/fs/file_table.hpp"
#include "kernel/fs/open_file.hpp"
#include "kernel/fs/pipe.hpp"
#include "kernel/fs/vfs.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/signals.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/syscall_internal.hpp"
#include "kernel/syscall/uaccess.hpp"

namespace cinux::syscall {

namespace {
constexpr base::bit::BitRange kModeTypeSegment{.low = 12, .width = 4};
constexpr unsigned long       kModeRegular = 8;
bool                          regular_file(unsigned long mode) {
    return base::bit::BitMask{mode}.extract(kModeTypeSegment) == kModeRegular;
}


/// The write staging buffer: the accessor carries the caller's bytes
/// across the user line first, then one backend write consumes them,
/// so no backend ever sees a ring-3 address.
constexpr unsigned long long kWriteStageBytes = 1024;

/// Retries a busy backend without parking inside it, so a pending signal
/// breaks the wait and the backend can report when the last reader leaves.
long long put_until_settled(const fs::OpenFile& file, const auto& attempt) {
    for (;;) {
        const auto kPut = attempt();
        if (kPut.ok()) {
            return static_cast<long long>(kPut.value());
        }
        if (kPut.error() == base::KernelError::kBrokenPipe) {
            proc::SendSignal(*CurrentTask(), kSigPipe);
        }
        if (kPut.error() != base::KernelError::kWouldBlock ||
            (file.status_flags & kOpenNonblock) != 0) {
            return -ErrnoFrom(kPut.error());
        }
        if (proc::HasPendingSignal(*CurrentTask())) {
            return -kEintr;
        }
        proc::Scheduler::self().yield();
    }
}

long long write_atomic_pipe(fs::OpenFile& file, unsigned long long source, unsigned long count) {
    unsigned char stage[fs::kPipeBuf];
    if (!uaccess::CopyFromUser(stage, source, count)) {
        return -kEfault;
    }
    auto* const kPipe = static_cast<fs::Pipe*>(file.backend);
    return put_until_settled(file, [&] { return kPipe->try_push_atomic(stage, count); });
}

long long write_run(unsigned long long descriptor, unsigned long long source,
                    unsigned long long count, bool atomic_small_pipe) {
    if (descriptor >= fs::kFileTableMax) {
        return -kEbadf;
    }
    if (source >= kUserAddressLimit) {
        return -kEfault;
    }
    const base::Result<base::Shared<fs::OpenFile>> kSlot = LiveSlot(descriptor);
    if (!kSlot.ok()) {
        return -kEbadf;
    }
    // NOLINTNEXTLINE(misc-const-correctness) the settle loop advances this open's cursor
    auto* const   kFile = kSlot.value().get();
    // The access mode is part of the open, not the file: a descriptor
    // born O_RDONLY answers writes with EBADF whatever it points at.
    if ((kFile->status_flags & kOpenAccMode) == 0) {
        return -kEbadf;
    }
    if (atomic_small_pipe && count <= fs::kPipeBuf && kFile->ops == fs::PipeOps()) {
        return write_atomic_pipe(*kFile, source, static_cast<unsigned long>(count));
    }
    unsigned char stage[kWriteStageBytes];
    const auto    kChunk =
        static_cast<unsigned long>(count < kWriteStageBytes ? count : kWriteStageBytes);
    if (!uaccess::CopyFromUser(stage, source, kChunk)) {
        return -kEfault;
    }
    bool append = false;
    if ((kFile->status_flags & kOpenAppend) != 0 && kFile->ops->stat != nullptr) {
        fs::FsStat probed{};
        const auto kStat = kFile->ops->stat(kFile->backend, kFile->node, probed);
        if (!kStat.ok()) {
            return -ErrnoFrom(kStat.error());
        }
        append = regular_file(probed.mode);
    }
    const bool kTryWrite = kFile->ops->try_write != nullptr;
    const auto kWrite = kTryWrite ? kFile->ops->try_write : kFile->ops->write;
    if (append && kFile->ops->append == nullptr) {
        return -kEopnotsupp;
    }
    return put_until_settled(*kFile, [&] {
        if (append) {
            return kFile->ops->append(kFile->backend, kFile->node, kFile->offset, stage, kChunk);
        }
        const auto kPut = kWrite(kFile->backend, kFile->node, kFile->offset, stage, kChunk);
        if (kPut.ok()) {
            kFile->offset += kPut.value();
        }
        return kPut;
    });
}

}  // namespace

long long WriteRun(unsigned long long descriptor, unsigned long long source,
                   unsigned long long count) {
    // writev supplies one segment at a time, not one whole request.
    return write_run(descriptor, source, count, false);
}

long long HandleWrite(const SyscallFrame& frame) {
    return write_run(frame.rdi, frame.rsi, frame.rdx, true);
}

}  // namespace cinux::syscall

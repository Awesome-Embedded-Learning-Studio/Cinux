#include "kernel/syscall/sys_positioned.hpp"

#include "kernel/arch/abi.hpp"
#include "kernel/fs/kernel_vfs.hpp"
#include "kernel/fs/open_file.hpp"
#include "kernel/proc/credentials.hpp"
#include "kernel/syscall/syscall_internal.hpp"
#include "kernel/syscall/uaccess.hpp"

namespace cinux::syscall {
namespace {
long long resize(const fs::FsOps* ops, void* backend, fs::FsNode node, Word length) {
    if (static_cast<long long>(length) < 0) {
        return -kEinval;
    }
    if (length > 0xFFFFFFFFULL) {
        return -27;
    }  // EFBIG: current backends use 32-bit sizes.
    if (node.type == fs::InodeType::kDirectory) {
        return -kEisdir;
    }
    if (ops->resize == nullptr) {
        return -kEinval;
    }
    const auto result = ops->resize(backend, node, static_cast<unsigned long>(length));
    return result.ok() ? 0 : -ErrnoFrom(result.error());
}

long long positioned_write(fs::OpenFile& file, Word source, Word count, Word offset) {
    if ((file.status_flags & kOpenAccMode) == 0) {
        return -kEbadf;
    }
    fs::FsStat stat{};
    const auto result = file.ops->stat(file.backend, file.node, stat);
    if (!result.ok()) {
        return -ErrnoFrom(result.error());
    }
    if ((stat.mode & 0170000U) != 0100000U) {
        return -kEspipe;
    }
    if (static_cast<long long>(offset) < 0) {
        return -kEinval;
    }
    if (offset > 0xFFFFFFFFULL || count > 0xFFFFFFFFULL - offset) {
        return -27;
    }
    unsigned char stage[1024];
    Word          done = 0;
    while (done < count) {
        const auto chunk =
            static_cast<unsigned long>(count - done < sizeof(stage) ? count - done : sizeof(stage));
        if (source + done < source || !uaccess::CopyFromUser(stage, source + done, chunk)) {
            return done != 0 ? static_cast<long long>(done) : -kEfault;
        }
        // Linux pwrite honors O_APPEND but still leaves the open cursor intact.
        unsigned long append_offset = 0;
        const auto    put =
            (file.status_flags & kOpenAppend) != 0 && file.ops->append != nullptr
                ? file.ops->append(file.backend, file.node, append_offset, stage, chunk)
                : file.ops->write(file.backend, file.node, offset + done, stage, chunk);
        if (!put.ok()) {
            return done != 0 ? static_cast<long long>(done) : -ErrnoFrom(put.error());
        }
        done += put.value();
        if (put.value() < chunk) {
            break;
        }
    }
    return static_cast<long long>(done);
}
}

long long HandlePwrite(const SyscallFrame& frame) {
    const auto slot = LiveSlot(frame.rdi);
    if (!slot.ok()) {
        return -kEbadf;
    }
    return positioned_write(*slot.value(), frame.rsi, frame.rdx, frame.r10);
}

long long HandlePwritev(const SyscallFrame& frame) {
    if (frame.rdx > 1024) {
        return -kEinval;
    }
    const auto slot = LiveSlot(frame.rdi);
    if (!slot.ok()) {
        return -kEbadf;
    }
    if ((slot.value()->status_flags & kOpenAccMode) == 0) {
        return -kEbadf;
    }
    const Word offset = (frame.r10 & 0xFFFFFFFFULL) | (frame.r8 << 32U);
    if (static_cast<long long>(offset) < 0) {
        return -kEinval;
    }
    Word total = 0;
    for (Word index = 0; index < frame.rdx; ++index) {
        unsigned char raw[arch::abi::kIovecBytes]{};
        if (!uaccess::CopyFromUser(raw, frame.rsi + index * sizeof(raw), sizeof(raw))) {
            return total != 0 ? static_cast<long long>(total) : -kEfault;
        }
        Word source = 0, count = 0;
        for (unsigned n = 0; n < arch::abi::kIovecBaseBytes; ++n) {
            source |= Word(raw[arch::abi::kIovecBaseOffset + n]) << (8 * n);
        }
        for (unsigned n = 0; n < arch::abi::kIovecLengthBytes; ++n) {
            count |= Word(raw[arch::abi::kIovecLengthOffset + n]) << (8 * n);
        }
        const auto put = positioned_write(*slot.value(), source, count, offset + total);
        if (put < 0) {
            return total != 0 ? static_cast<long long>(total) : put;
        }
        total += static_cast<Word>(put);
        if (static_cast<Word>(put) < count) {
            break;
        }
    }
    return static_cast<long long>(total);
}

long long HandleFtruncate(const SyscallFrame& frame) {
    const auto slot = LiveSlot(frame.rdi);
    if (!slot.ok()) {
        return -kEbadf;
    }
    const auto& file = *slot.value();
    if ((file.status_flags & kOpenAccMode) == 0) {
        return -kEinval;
    }
    return resize(file.ops, file.backend, file.node, frame.rsi);
}

long long HandleTruncate(const SyscallFrame& frame) {
    char       path[fs::kFsPathMax]{};
    const auto error = FoldUserPath(frame.rdi, path, sizeof(path));
    if (error < 0) {
        return error;
    }
    const auto view = fs::kernel_vfs().resolve(path);
    if (!view.ok()) {
        return -ErrnoFrom(view.error());
    }
    const auto& flat = view.value();
    const auto node = flat.ops->lookup_access(flat.self, flat.rest, proc::CurrentCredentials(), 2, true);
    if (!node.ok()) {
        return -ErrnoFrom(node.error());
    }
    const auto result = resize(flat.ops, flat.self, node.value(), frame.rsi);
    flat.ops->release(flat.self, node.value());
    return result;
}
}

#include <algorithm>
#include <cstdint>
#include <memory>
#include <new>

#include "cinux/path.hpp"
#include "kernel/arch/page.hpp"
#include "kernel/fs/fs_config.hpp"
#include "kernel/fs/kernel_vfs.hpp"
#include "kernel/fs/open_file.hpp"
#include "kernel/fs/vfs.hpp"
#include "kernel/proc/credentials.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/syscall/syscall.hpp"
#include "kernel/syscall/syscall_internal.hpp"
#include "kernel/syscall/uaccess.hpp"

namespace cinux::syscall {

long long CopyUserPath(unsigned long long source, char* out, unsigned long cap) {
    if (source == 0 || source >= kUserAddressLimit) {
        return -kEfault;
    }
    constexpr unsigned long kChunkBytes = 64;
    unsigned long           done        = 0;
    while (done < cap) {
        const unsigned long kInPage =
            cinux::arch::page::kSize - ((source + done) % cinux::arch::page::kSize);
        const unsigned long kChunk = std::min({kChunkBytes, cap - done, kInPage});
        if (!uaccess::CopyFromUser(out + done, source + done, kChunk)) {
            return -kEfault;
        }
        const auto* const kNul = std::find(out + done, out + done + kChunk, '\0');
        if (kNul != out + done + kChunk) {
            return kNul == out ? -kEinval : static_cast<long long>(kNul - out);
        }
        done += kChunk;
    }
    return -kEinval;
}

namespace {
// Fold exactly the bytes already checked. Re-reading the user pointer could
// select a different path after deciding whether the directory fd matters.
long long fold_path(const char* path, char* out, unsigned long cap) {
    const char* const kBase       = path[0] == '/' ? "/" : CurrentTask()->fs_ctx->cwd;
    // Lexical folding must not erase a directory whose search permission
    // was required to reach a dot or parent component.
    const auto        credentials = proc::CurrentCredentials();
    if (credentials.uid != 0) {
        char       prefix[fs::kFsPathMax]{};
        char       next[fs::kFsPathMax]{};
        const auto initial = base::FoldOntoPath("/", kBase, prefix, sizeof(prefix));
        if (!initial.ok) {
            return -kEnametoolong;
        }
        base::PathCursor walk{path};
        std::string_view component;
        while (base::NextComponent(walk, component)) {
            if (component == "." || component == "..") {
                const auto view = fs::kernel_vfs().resolve_as(prefix, credentials);
                if (!view.ok()) {
                    return -ErrnoFrom(view.error());
                }
                const auto& flat = view.value();
                const auto  node =
                    flat.ops->lookup_access(flat.self, flat.rest, credentials, 1, true);
                if (!node.ok()) {
                    return -ErrnoFrom(node.error());
                }
                const bool directory = node.value().type == fs::InodeType::kDirectory;
                flat.ops->release(flat.self, node.value());
                if (!directory) {
                    return -kEnotdir;
                }
            }
            const auto folded = base::FoldOntoPath(prefix, component, next, sizeof(next));
            if (!folded.ok) {
                return -kEnametoolong;
            }
            std::copy_n(next, folded.length + 1, prefix);
        }
    }
    const base::Folded kFold = base::FoldOntoPath(kBase, path, out, cap);
    if (!kFold.ok) {
        return -kEnametoolong;
    }
    return static_cast<long long>(kFold.length);
}

}  // namespace

long long FoldUserPath(unsigned long long source, char* out, unsigned long cap) {
    const std::unique_ptr<char[]> kRawPath(new (std::nothrow) char[fs::kUserPathMax]);
    if (!kRawPath) {
        return -kEnomem;
    }
    const long long kRaw = CopyUserPath(source, kRawPath.get(), fs::kUserPathMax);
    if (kRaw < 0) {
        return kRaw;
    }
    return fold_path(kRawPath.get(), out, cap);
}

long long ResolveUserPathAt(Word descriptor, Word address, char* output) {
    char       path[fs::kFsPathMax]{};
    const auto length = CopyUserPath(address, path, sizeof(path));
    if (length < 0) {
        return length;
    }
    if (path[0] == '/' || static_cast<std::int32_t>(descriptor) == kAtFdcwd) {
        return fold_path(path, output, fs::kFsPathMax);
    }
    const auto kSlot = LiveSlot(descriptor);
    if (!kSlot.ok()) {
        return -kEbadf;
    }
    if (kSlot.value()->node.type != fs::InodeType::kDirectory) {
        return -kEnotdir;
    }
    if (kSlot.value()->ops->lookup_at == nullptr) {
        return -kEopnotsupp;
    }
    std::copy_n(path, length + 1, output);
    return length;
}

}  // namespace cinux::syscall

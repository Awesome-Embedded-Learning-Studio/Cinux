#include "kernel/fs/fs_context.hpp"

#include <atomic>

#include "cinux/memory.hpp"

namespace cinux::fs {

cinux::base::Shared<FsContext> CloneFsContext(const FsContext& source) {
    cinux::base::Shared<FsContext> copy = cinux::base::MakeShared<FsContext>();
    if (!copy.holds()) {
        return copy;
    }
    cinux::base::CopyBytes(copy->cwd, source.cwd, kFsPathMax);
    cinux::base::CopyBytes(copy->root, source.root, kFsPathMax);
    copy->umask.store(source.umask.load(std::memory_order_relaxed), std::memory_order_relaxed);
    return copy;
}

}  // namespace cinux::fs

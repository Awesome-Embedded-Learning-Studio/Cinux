#include "kernel/fs/fs_context.hpp"

#include "cinux/memory.hpp"

namespace cinux::fs {

cinux::base::Shared<FsContext> CloneFsContext(const FsContext& source) {
    cinux::base::Shared<FsContext> copy = cinux::base::MakeShared<FsContext>();
    if (!copy.holds()) {
        return copy;
    }
    cinux::base::CopyBytes(copy->cwd, source.cwd, kFsPathMax);
    cinux::base::CopyBytes(copy->root, source.root, kFsPathMax);
    copy->umask = __atomic_load_n(&source.umask, __ATOMIC_RELAXED);
    return copy;
}

}  // namespace cinux::fs

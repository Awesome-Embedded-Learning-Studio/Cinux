// libstdc++ basic_filebuf supplies buffering, codecvt and stream state. Its
// low-level __basic_file owns a retained kernel VFS open, not a libc FILE or
// a descriptor in the caller's user table. Only trusted kernel tasks and
// absolute paths are accepted. User syscalls keep their credential checks.
#include <algorithm>
#include <bits/basic_file.h>
#include <bits/c++io.h>
#include <cerrno>
#include <ios>
#include <limits>
#include <memory>
#include <new>
#include <utility>

#include "cinux/assert.hpp"
#include "cinux/result.hpp"
#include "kernel/fs/kernel_vfs.hpp"
#include "kernel/fs/open_file.hpp"
#include "kernel/fs/vfs.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/task.hpp"

namespace {
using namespace cinux;
using Mode = std::ios_base;

struct File {
    fs::OpenFile   open{nullptr, nullptr, {}};
    Mode::openmode mode;
    explicit File(Mode::openmode flags) : mode(flags) {}
    bool failed{};

    bool stat(fs::FsStat& metadata) const {
        return open.ops->stat(open.backend, open.node, metadata).ok();
    }
};

// Only this translation unit casts the opaque handle back. Never call libc
// on this value or expose it to a task's file descriptor table.
File& get_file(std::__c_file* handle) {
    return *reinterpret_cast<File*>(handle);
}

bool bind_file(File& file, const fs::FsView& view) {
    const auto kMode = file.mode;
    using enum base::KernelError;
    const bool kRead      = (kMode & Mode::in) != 0;
    const bool kAppend    = (kMode & Mode::app) != 0;
    const bool kWrite     = (kMode & Mode::out) != 0 || kAppend;
    const bool kTruncate  = (kMode & Mode::trunc) != 0 || (kWrite && !kRead && !kAppend);
    const bool kExclusive = (kMode & Mode::noreplace) != 0;
    if ((!kRead && !kWrite) || (kTruncate && (!kWrite || kAppend)) || (kExclusive && !kTruncate) ||
        (kAppend && view.ops->append == nullptr) || (kTruncate && view.ops->truncate == nullptr)) {
        return false;
    }
    // Both operations take the node reference atomically with lookup/create.
    // Never resolve a borrowed inode and attempt to pin it after an unlink.
    auto node = kExclusive ? view.ops->make_file_held(view.self, view.rest)
                           : view.ops->lookup_held(view.self, view.rest);
    if (!kExclusive && !node.ok() && node.error() == kNotFound && (kTruncate || kAppend)) {
        node = view.ops->make_file_held(view.self, view.rest);
        if (!node.ok() && node.error() == kAlreadyExists) {
            node = view.ops->lookup_held(view.self, view.rest);
        }
    }
    if (!node.ok()) {
        return false;
    }
    file.open.ops      = view.ops;
    file.open.backend  = view.self;
    file.open.node     = node.value();
    file.open.lifetime = view.lifetime;
    return node.value().type == fs::InodeType::kFile &&
           (!kTruncate || kExclusive || view.ops->truncate(view.self, node.value()).ok());
}

// filebuf references errno even though its negative-read throw path cannot
// be used without exceptions. Preserve errors until close so short reads
// report fail/eof and explicit close also distinguishes an I/O error.
int* file_errno() noexcept {
    auto* const kTask = proc::Scheduler::self().current();
    base::safety::Check(kTask != nullptr, "file errno outside a task");
    return &kTask->library_errno;
}
}  // namespace

#ifdef __NEWLIB__
extern "C" int* __errno() {
    return file_errno();
}
#else
extern "C" int* __errno_location() noexcept {
    return file_errno();
}
#endif

// NOLINTBEGIN(bugprone-std-namespace-modification) libstdc++ target file ABI
namespace std {
__basic_file<char>::__basic_file(__c_lock* /*lock*/) noexcept : _M_cfile{}, _M_cfile_created{} {}
__basic_file<char>::~__basic_file() {
    if (is_open()) {
        close();
    }
}
bool __basic_file<char>::is_open() const noexcept {
    return _M_cfile != nullptr;
}

__basic_file<char>* __basic_file<char>::open(const char* name, ios_base::openmode mode,
                                             int /*permissions*/) {
    const auto* const kTask = cinux::proc::Scheduler::self().current();
    if (is_open() || !kTask || kTask->user_root != 0 || !name || *name != '/') {
        return nullptr;
    }
    const auto kView = cinux::fs::kernel_vfs().resolve(name);
    if (!kView.ok()) {
        return nullptr;
    }
    unique_ptr<File> file{new (nothrow) File(mode)};
    if (!file || !bind_file(*file, kView.value())) {
        return nullptr;
    }
    _M_cfile         = reinterpret_cast<__c_file*>(file.release());
    _M_cfile_created = true;
    return this;
}

__basic_file<char>* __basic_file<char>::close() {
    if (!is_open()) {
        return nullptr;
    }
    unique_ptr<File> file{&get_file(exchange(_M_cfile, nullptr))};
    _M_cfile_created = false;
    return file->failed ? nullptr : this;
}

// NOLINTNEXTLINE(readability-identifier-length) names match the target basic_file ABI
streamsize __basic_file<char>::xsgetn(char* s, streamsize n) {
    auto& file = get_file(_M_cfile);
    auto& open = file.open;
    if (n <= 0 || (file.mode & Mode::in) == 0 || file.failed) {
        return 0;
    }
    const auto kResult = open.ops->read(open.backend, open.node, open.offset, s, n);
    if (!kResult.ok() || kResult.value() > numeric_limits<unsigned long>::max() - open.offset) {
        file.failed = true;
        errno       = EIO;
        return 0;
    }
    open.offset += kResult.value();
    return static_cast<streamsize>(kResult.value());
}

// NOLINTNEXTLINE(readability-identifier-length) names match the target basic_file ABI
streamsize __basic_file<char>::xsputn(const char* s, streamsize n) {
    auto& file = get_file(_M_cfile);
    auto& open = file.open;
    if (n <= 0 || (file.mode & (Mode::out | Mode::app)) == 0 || file.failed) {
        return 0;
    }
    const bool kAppend = (file.mode & Mode::app) != 0;
    if (!kAppend &&
        static_cast<unsigned long>(n) > numeric_limits<unsigned long>::max() - open.offset) {
        file.failed = true;
        errno       = EFBIG;
        return 0;
    }
    const auto kResult  = kAppend ? open.ops->append(open.backend, open.node, open.offset, s, n)
                                  : open.ops->write(open.backend, open.node, open.offset, s, n);
    const auto kWritten = kResult.ok() ? kResult.value() : 0UL;
    if (!kAppend) {
        open.offset += kWritten;
    }
    if (cmp_not_equal(kWritten, n)) {
        file.failed = true;
        errno       = EIO;
    }
    return static_cast<streamsize>(kWritten);
}

// NOLINTBEGIN(readability-identifier-length) names match the target basic_file ABI
streamsize __basic_file<char>::xsputn_2(const char* s1, streamsize n1, const char* s2,
                                        streamsize n2) {
    // NOLINTEND(readability-identifier-length)
    const auto kHead = xsputn(s1, n1);
    return kHead == n1 ? kHead + xsputn(s2, n2) : kHead;
}

streamoff __basic_file<char>::seekoff(streamoff off, ios_base::seekdir way) noexcept {
    auto&         file = get_file(_M_cfile);
    unsigned long base = 0;
    if (way == Mode::cur) {
        base = file.open.offset;
    } else if (way == Mode::end) {
        cinux::fs::FsStat metadata{};
        if (!file.stat(metadata)) {
            return -1;
        }
        base = metadata.size;
    } else if (way != Mode::beg) {
        return -1;
    }
    // Mixed signed/unsigned addition must also fit ARM's 32-bit VFS cursor.
    unsigned long next{};
    if (__builtin_add_overflow(base, off, &next) || !in_range<streamoff>(next)) {
        return -1;
    }
    file.open.offset = next;
    return static_cast<streamoff>(next);
}

streamsize __basic_file<char>::showmanyc() {
    const auto&       file = get_file(_M_cfile);
    cinux::fs::FsStat metadata{};
    if (!file.stat(metadata) || metadata.size <= file.open.offset) {
        return 0;
    }
    return static_cast<streamsize>(
        min<unsigned long>(metadata.size - file.open.offset, numeric_limits<streamsize>::max()));
}

int __basic_file<char>::sync() {
    const auto& open = get_file(_M_cfile).open;
    return !open.ops->sync || open.ops->sync(open.backend) ? 0 : -1;
}
}  // namespace std
// NOLINTEND(bugprone-std-namespace-modification)

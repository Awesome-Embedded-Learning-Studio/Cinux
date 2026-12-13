/**
 * @file file_table.cpp
 * @brief Dynamically grown descriptor chunks with shared open ownership.
 * @author Charliechen114514
 * @date 2026-10-26
 * @version 0.2
 * @since 0.8.0
 * @ingroup kernel_fs
 * @copyright Copyright (c) 2026
 */
#include "kernel/fs/file_table.hpp"

#include <algorithm>
#include <bit>
#include <memory>
#include <utility>
#include <vector>

#include "cinux/assert.hpp"
#include "cinux/bit_ops/bitmap.hpp"
#include "cinux/container/slot_table.hpp"
#include "cinux/math.hpp"
#include "cinux/result.hpp"
#include "cinux/shared.hpp"
#include "kernel/arch/irq_guard.hpp"
#include "kernel/fs/open_file.hpp"
#include "kernel/fs/vfs.hpp"

namespace cinux::fs {
namespace {
constexpr unsigned long kChunkSlots = base::bit::kWordBits;
}

// The bitmap points into its own chunk. Growing the vector moves only the owners.
struct FileTable::Chunk {
    Chunk() { cloexec.init(&word, kChunkSlots); }
    base::container::SlotTable<base::Shared<OpenFile>, kChunkSlots> slots;
    base::bit::WordMask                                             word;
    base::bit::Bitmap                                               cloexec;
};

void FileTable::TablePolicy::enter(State& state) {
    state.irq = arch::SaveAndDisableIrq();
    state.table.gate_.lock();
}

void FileTable::TablePolicy::exit(State& state) {
    state.table.gate_.unlock();
    arch::RestoreIrq(state.irq);
}

FileTable::FileTable() = default;
FileTable::~FileTable() {
    close_all();
}

FileTable::Chunk* FileTable::chunk_locked(unsigned long descriptor) const {
    const auto kIndex = descriptor / kChunkSlots;
    return kIndex < chunks_.size() ? chunks_[kIndex].get() : nullptr;
}

FileTable::Chunk* FileTable::ensure_chunk_locked(unsigned long descriptor) {
    if (descriptor >= kFileTableMax) {
        return nullptr;
    }
    const auto kIndex = descriptor / kChunkSlots;
    if (kIndex >= chunks_.size()) {
        chunks_.resize(kIndex + 1);
    }
    auto& chunk = chunks_[kIndex];
    if (!chunk) {
        chunk = std::make_unique<Chunk>();
    }
    return chunk.get();
}

base::Result<unsigned long> FileTable::vacant_locked(unsigned long floor,
                                                     unsigned long limit) const {
    const auto kLimit = std::min(limit, kFileTableMax);
    for (unsigned long descriptor = std::max(floor, next_fd_); descriptor < kLimit;) {
        const auto* const kChunk = chunk_locked(descriptor);
        if (kChunk == nullptr) {
            return descriptor;
        }
        const auto kLocal = kChunk->slots.vacant(descriptor % kChunkSlots);
        const auto kBase  = base::math::AlignDown(descriptor, kChunkSlots);
        if (kLocal < kChunkSlots) {
            return kBase + kLocal < kLimit
                       ? base::Result<unsigned long>{kBase + kLocal}
                       : base::Result<unsigned long>{base::KernelError::kTooManyOpenFiles};
        }
        descriptor = kBase + kChunkSlots;
    }
    return base::KernelError::kTooManyOpenFiles;
}

base::Result<unsigned long> FileTable::alloc(const FsOps* ops, void* backend, FsNode node,
                                             OpenOptions options) {
    {
        const TableGuard kGuard(*this);
        const auto       kFree = vacant_locked(0, options.limit);
        if (!kFree.ok()) {
            return kFree.error();
        }
    }
    const auto kFresh = base::MakeShared<OpenFile>(ops, backend, node);
    kFresh->lifetime = std::move(options.lifetime);
    if (ops != nullptr) {
        ops->retain(backend, node);
    }
    kFresh->status_flags = options.status;
    return adopt_from(kFresh, 0, options.cloexec, options.limit);
}

base::Result<unsigned long> FileTable::adopt(const base::Shared<OpenFile>& file,
                                             unsigned long                 limit) {
    return adopt_from(file, 0, false, limit);
}

base::Result<unsigned long> FileTable::adopt_at(const base::Shared<OpenFile>& file,
                                                unsigned long                 descriptor) {
    const TableGuard kGuard(*this);
    if (!file.holds() || descriptor >= kFileTableMax) {
        return base::KernelError::kInvalidArgument;
    }
    auto* const kChunk = ensure_chunk_locked(descriptor);
    const auto  kLocal = descriptor % kChunkSlots;
    if (!kChunk->slots.place(kLocal, file)) {
        return base::KernelError::kAlreadyExists;
    }
    kChunk->cloexec.clear(kLocal);
    return descriptor;
}

base::Result<unsigned long> FileTable::adopt_from(const base::Shared<OpenFile>& file,
                                                  unsigned long floor, bool cloexec,
                                                  unsigned long limit) {
    const TableGuard kGuard(*this);
    if (!file.holds()) {
        return base::KernelError::kInvalidArgument;
    }
    const auto kFree = vacant_locked(floor, limit);
    if (!kFree.ok()) {
        return kFree.error();
    }
    const auto  kFd    = kFree.value();
    auto* const kChunk = ensure_chunk_locked(kFd);
    const auto  kLocal = kFd % kChunkSlots;
    base::safety::Check(kChunk->slots.place(kLocal, file), "free descriptor became occupied");
    if (cloexec) {
        kChunk->cloexec.set(kLocal);
    } else {
        kChunk->cloexec.clear(kLocal);
    }
    if (floor <= next_fd_) {
        next_fd_ = kFd + 1;
    }
    return kFd;
}

base::Result<base::Shared<OpenFile>> FileTable::shared_locked(unsigned long descriptor) {
    if (descriptor >= kFileTableMax) {
        return base::KernelError::kInvalidArgument;
    }
    auto* const       kChunk = chunk_locked(descriptor);
    const auto* const kSlot =
        kChunk != nullptr ? kChunk->slots.get(descriptor % kChunkSlots) : nullptr;
    return kSlot != nullptr ? base::Result<base::Shared<OpenFile>>{*kSlot}
                            : base::Result<base::Shared<OpenFile>>{base::KernelError::kNotFound};
}

base::Result<base::Shared<OpenFile>> FileTable::get(unsigned long descriptor) {
    return shared(descriptor);
}

base::Result<base::Shared<OpenFile>> FileTable::shared(unsigned long descriptor) {
    const TableGuard kGuard(*this);
    return shared_locked(descriptor);
}

base::Shared<OpenFile> FileTable::detach_locked(unsigned long descriptor) {
    base::Shared<OpenFile> held;
    auto* const            kChunk = chunk_locked(descriptor);
    if (kChunk == nullptr) {
        return held;
    }
    const auto kLocal = descriptor % kChunkSlots;
    if (auto* slot = kChunk->slots.get(kLocal); slot != nullptr) {
        held = std::move(*slot);
        base::safety::Check(kChunk->slots.erase(kLocal), "live descriptor lost its slot");
        next_fd_ = std::min(next_fd_, descriptor);
    }
    kChunk->cloexec.clear(kLocal);
    return held;
}

base::Result<void> FileTable::free(unsigned long descriptor) {
    base::Shared<OpenFile> held;
    {
        const TableGuard kGuard(*this);
        const auto       kSlot = shared_locked(descriptor);
        if (!kSlot.ok()) {
            return kSlot.error();
        }
        held = detach_locked(descriptor);
    }
    return {};
}

void FileTable::close_all() {
    // A backend can reenter this table when the last open is destroyed.
    decltype(chunks_) held;
    {
        const TableGuard kGuard(*this);
        held.swap(chunks_);
        next_fd_ = 0;
    }
}

base::Result<void> FileTable::set_cloexec(unsigned long descriptor, bool armed) {
    const TableGuard kGuard(*this);
    const auto       kSlot = shared_locked(descriptor);
    if (!kSlot.ok()) {
        return kSlot.error();
    }
    auto* const kChunk = chunk_locked(descriptor);
    if (armed) {
        kChunk->cloexec.set(descriptor % kChunkSlots);
    } else {
        kChunk->cloexec.clear(descriptor % kChunkSlots);
    }
    return {};
}

bool FileTable::cloexec(unsigned long descriptor) const {
    const TableGuard  kGuard(*this);
    const auto* const kChunk = chunk_locked(descriptor);
    return kChunk != nullptr && kChunk->cloexec.test(descriptor % kChunkSlots);
}

unsigned long FileTable::capacity() const {
    const TableGuard kGuard(*this);
    return chunks_.size() * kChunkSlots;
}

void FileTable::close_on_exec() {
    std::vector<base::Shared<OpenFile>> held;
    {
        const TableGuard kGuard(*this);
        // A single high descriptor must not allocate a hold for every gap below it.
        unsigned long    armed = 0;
        for (const auto& chunk : chunks_) {
            if (chunk) {
                armed += chunk->cloexec.set_count();
            }
        }
        if (armed == 0) {
            return;
        }
        held.reserve(armed);
        for (unsigned long index = 0; index < chunks_.size(); ++index) {
            const auto* const kChunk = chunks_[index].get();
            if (kChunk == nullptr) {
                continue;
            }
            // detach_locked clears the selected bit before the next iteration.
            while (kChunk->word.raw != 0) {
                const auto kLocal = static_cast<unsigned long>(std::countr_zero(kChunk->word.raw));
                held.push_back(detach_locked((index * kChunkSlots) + kLocal));
            }
        }
    }
}

base::Shared<FileTable> FileTable::clone() {
    const auto       kCopy = base::MakeShared<FileTable>();
    const TableGuard kGuard(*this);
    kCopy->chunks_.resize(chunks_.size());
    for (unsigned long index = 0; index < chunks_.size(); ++index) {
        const auto* const kChunk = chunks_[index].get();
        if (kChunk == nullptr) {
            continue;
        }
        auto* const kBorn = kCopy->ensure_chunk_locked(index * kChunkSlots);
        kChunk->slots.for_each([&](unsigned long local, const base::Shared<OpenFile>& file) {
            base::safety::Check(kBorn->slots.place(local, file), "fresh snapshot occupied");
            if (kChunk->cloexec.test(local)) {
                kBorn->cloexec.set(local);
            }
        });
    }
    kCopy->next_fd_ = next_fd_;
    return kCopy;
}

base::Result<unsigned long> FileTable::duplicate_at(unsigned long source, unsigned long destination,
                                                    unsigned long limit) {
    base::Shared<OpenFile> replaced;
    {
        const TableGuard kGuard(*this);
        const auto       kSource = shared_locked(source);
        if (!kSource.ok()) {
            return kSource.error();
        }
        if (source == destination) {
            return destination;
        }
        if (destination >= limit || destination >= kFileTableMax) {
            return base::KernelError::kInvalidArgument;
        }
        auto* const kChunk = ensure_chunk_locked(destination);
        replaced           = detach_locked(destination);
        base::safety::Check(kChunk->slots.place(destination % kChunkSlots, kSource.value()),
                            "duplicate destination remained occupied");
    }
    return destination;
}

}

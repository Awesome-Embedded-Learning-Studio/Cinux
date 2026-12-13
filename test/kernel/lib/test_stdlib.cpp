#include <chrono>
#include <condition_variable>
#include <fstream>
#include <mutex>
#include <semaphore>
#include <thread>

#include "cinux/result.hpp"
#include "framework_kernel.hpp"
#include "kernel/boot/print.hpp"
#include "kernel/fs/kernel_vfs.hpp"
#include "kernel/fs/ramfs/ramfs.hpp"
#include "kernel/fs/tmpfs_mount.hpp"
#include "kernel/fs/vfs.hpp"
#include "kernel/mm/heap.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/task.hpp"
#include "test/kernel/lib/stdlib_cases.hpp"
#include "test_assert.hpp"
#include "test_case.hpp"  // NOLINT(misc-include-cleaner) used by TEST

namespace {

TEST("stdlib: use real containers and recover every allocation after destruction") {
    const auto kFree = cinux::mm::Heap::self().free_bytes();
    for (const auto& check : cinux::test::stdlib::kCases) {
        cinux::print::Println("[stdlib] %s", check.name);
        ASSERT_TRUE(check.run());
        ASSERT_EQ(cinux::mm::Heap::self().free_bytes(), kFree);
    }
}

using std::chrono::milliseconds;
bool g_thread_ok = false;
bool g_finished  = false;

// The x86 production mount syscall and fstream must agree on lease ownership.
bool detached_mount() {
    namespace fs = cinux::fs;
    fs::RamFs      root;
    auto&          mounts = fs::kernel_vfs();
    constexpr auto kMount = "/stream-root/tmp";
    constexpr auto kFile  = "/stream-root/tmp/item";
    if (!root.make_dir("tmp").ok() || !mounts.mount("/stream-root", root).ok()) {
        return false;
    }
    bool passed = false;
    if (fs::mount_tmpfs(kMount).ok()) {
        std::ofstream(kFile) << 73;
        std::ifstream held(kFile);
        const auto    kBusy = fs::umount_tmpfs(kMount, false);
        if (held && !kBusy.ok() && kBusy.error() == cinux::base::KernelError::kWouldBlock &&
            fs::umount_tmpfs(kMount, true).ok() && fs::mount_tmpfs(kMount).ok()) {
            int value = 0;
            held >> value;
            passed = !held.fail() && value == 73 && !std::ifstream(kFile);
        }
        passed = fs::umount_tmpfs(kMount, true).ok() && passed;
    }
    return mounts.unmount("/stream-root").ok() && passed;
}

bool timed_notification() {
    std::condition_variable ready;
    std::mutex              gate;
    bool                    published = false;
    std::unique_lock        lock(gate);
    std::thread             sender([&] {
        const std::scoped_lock kGuard(gate);
        published = true;
        ready.notify_one();
    });
    const bool kReceived = ready.wait_for(lock, milliseconds{500}, [&] { return published; });
    lock.unlock();
    sender.join();
    return kReceived;
}

void thread_probe() {
    using Clock       = std::chrono::steady_clock;
    const auto kStart = Clock::now();
    std::this_thread::sleep_for(milliseconds{1});
    std::mutex              gate;
    std::condition_variable changed;
    std::unique_lock        lock(gate);
    const auto              kStatus = changed.wait_for(lock, milliseconds{1});
    lock.unlock();
    std::binary_semaphore empty(0);
    const bool            kTimedOut = !empty.try_acquire_for(milliseconds{1});
    g_thread_ok = kStatus == std::cv_status::timeout && kTimedOut &&
                  Clock::now() - kStart >= milliseconds{3} && cinux::test::stdlib::ThreadCases() &&
                  timed_notification() && cinux::test::stdlib::FileCases() && detached_mount();
    g_finished  = true;
}

TEST("stdlib: real threads, timers, cancellation and wakeups reclaim every task") {
    // The large buffered transfer can grow the backing heap. All additional
    // pages must come back as free bytes, not as live task or file storage.
    const auto& heap      = cinux::mm::Heap::self();
    const auto  kFree     = heap.free_bytes();
    const auto  kTop      = heap.top();
    auto&       scheduler = cinux::proc::Scheduler::self();
    ASSERT_TRUE(scheduler.launch(cinux::proc::TaskBuilder{}.set_entry(thread_probe).build()).ok());
    const auto kLimit = std::chrono::steady_clock::now() + std::chrono::seconds{2};
    do {
        scheduler.run_until_done();
    } while (!g_finished && std::chrono::steady_clock::now() < kLimit);
    ASSERT_TRUE(g_finished && g_thread_ok);
    cinux::print::Println("[streams] VFS data and seek ok, heap growth %lu, free %lu -> %lu",
                          heap.top() - kTop, kFree, heap.free_bytes());
    ASSERT_EQ(heap.free_bytes(), kFree + (heap.top() - kTop));
}

}  // namespace

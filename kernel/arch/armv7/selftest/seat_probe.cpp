/**
 * @file    seat_probe.cpp
 * @brief   The self-check image's seated probe and the launcher for it.
 *
 * This world exists only in arm_selftest, the image the arm_boot lane
 * boots. The production kernel keeps the seat machinery in user_seat.cpp
 * and never carries this program or its bytes.
 *
 * A seated process is a real proc::Task whose body drops to user mode
 * on its own stack. The probe proves the scheduler can seat a user task,
 * let it speak through the console face, and retire it through the
 * normal exit service.
 *
 * @author  Charliechen114514
 * @date    2026-11-17
 * @version 0.1.0
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#include <algorithm>
#include <memory>
#include <new>
#include <span>

#include "cinux/addr.hpp"
#include "cinux/ptr.hpp"
#include "cinux/shared.hpp"
#include "kernel/arch/armv7/context.hpp"
#include "kernel/arch/armv7/per_cpu.hpp"
#include "kernel/arch/armv7/seat_run.hpp"
#include "kernel/arch/armv7/selftest/selfcheck.hpp"
#include "kernel/arch/armv7/user_entry.hpp"
#include "kernel/arch/armv7/user_fs.hpp"
#include "kernel/arch/page.hpp"
#include "kernel/arch/page_entry.hpp"
#include "kernel/arch/space_control.hpp"
#include "kernel/fs/file_world.hpp"
#include "kernel/mm/address_space.hpp"
#include "kernel/mm/pmm.hpp"
#include "kernel/mm/vma.hpp"
#include "kernel/mm/vmm.hpp"
#include "kernel/proc/fault_resolve.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/task.hpp"

/// The vector stub's seated door: raised while seated episodes run, so
/// their IRQ frames take the task-owned homing path.
extern "C" unsigned long c_seat_irq_door;

extern "C" char SeatProgStart[];
extern "C" char SeatProgEnd[];

namespace cinux::armv7 {
namespace {

constexpr unsigned long kEntry    = 0x40000000UL;
constexpr unsigned long kStack    = 0x40010000UL;
constexpr unsigned long kStackTop = kStack + arch::page::kSize;

void seat_process_body() {
    auto&            scheduler = proc::Scheduler::self();
    auto* const      kSelf     = scheduler.current();
    auto&            run       = *static_cast<SeatRun*>(kSelf->arch_seat);
    arch::CpuContext body{};
    run.body = &body;
    // exit_current does not unwind this stack. Borrow the task's table.
    if (fs::FileWorld::self().seat_console_streams(*kSelf->files).ok()) {
        arch::per_cpu::self().slice_ticks = 1000;
        arch::space::SwitchRoot(kSelf->user_root);
        arch::EnterUserModeWithReturn(kEntry, kStackTop, &body);
        arch::space::SwitchRoot(mm::KernelPageRoot());
        run.spoke = true;
    }
    kSelf->arch_seat = nullptr;
    scheduler.exit_current(static_cast<long long>(run.exit_status));
}

// Transfer each frame independently: the address space tears down every
// successful mapping, even if the next allocation or task launch fails.
bool map_probe_page(mm::AddressSpace& space, unsigned long address, std::span<const char> image) {
    if (image.size() > arch::page::kSize) {
        return false;
    }
    const auto kFrame = mm::Pmm::self().allocate_page();
    if (kFrame == base::PhysAddr{}) {
        return false;
    }
    const std::span page{base::PtrAt<char>(mm::DirectMapVirt(kFrame.raw)), arch::page::kSize};
    std::ranges::copy(image, page.begin());
    std::ranges::fill(page.subspan(image.size()), '\0');
    const auto kTerms = arch::page::UserLeafTerms(address == kStack, address == kEntry);
    if (!space.map_user(address, kFrame.raw, kTerms)) {
        mm::Pmm::self().free_page(kFrame);
        return false;
    }
    return true;
}

bool run_probe_world() {
    std::unique_ptr<mm::AddressSpace> space{new (std::nothrow) mm::AddressSpace{}};
    std::unique_ptr<mm::VmaStore>     ranges{new (std::nothrow) mm::VmaStore{}};
    if (!space || !ranges || !space->init() ||
        !map_probe_page(*space, kEntry, {SeatProgStart, SeatProgEnd}) ||
        !map_probe_page(*space, kStack, {})) {
        return false;
    }
    mm::VmaRegion code{};
    code.start      = kEntry;
    code.end        = kEntry + arch::page::kSize;
    code.kind       = mm::VmaKind::kAnonymous;
    code.readable   = true;
    code.executable = true;
    mm::VmaRegion stack{};
    stack.start       = kStack;
    stack.end         = kStackTop;
    stack.kind        = mm::VmaKind::kStack;
    stack.readable    = true;
    stack.writable    = true;
    stack.stack_floor = kStack;
    if (!ranges->register_range(code).ok() || !ranges->register_range(stack).ok()) {
        return false;
    }
    auto* const kTask =
        proc::TaskBuilder{}.set_entry(seat_process_body).set_name("seatprog").build();
    if (kTask == nullptr) {
        return false;
    }
    SeatRun run{.space = space.get(), .ranges = ranges.get()};
    kTask->space      = base::Shared<mm::AddressSpace>(space.release());
    kTask->vmas       = base::Shared<mm::VmaStore>(ranges.release());
    kTask->user_root  = kTask->space->root();
    kTask->arch_seat  = &run;
    // Use task-owned IRQ frames while the probe runs in user mode.
    auto& scheduler   = proc::Scheduler::self();
    ::c_seat_irq_door = 1;
    scheduler.set_preemption(true);
    if (scheduler.launch(kTask).ok()) {
        scheduler.run_until_done();
    }
    scheduler.set_preemption(false);
    ::c_seat_irq_door = 0;
    return run.spoke && !run.exited;
}

}  // namespace

bool RunSchedulerUserSelfCheck() {
    // The seated world owns the user file system now: the card's volume
    // and the devfs tree come up with it.
    userfs::init();
    auto& scheduler = proc::Scheduler::self();
    auto* probe     = proc::TaskBuilder{}.set_entry(CheckFileWorld).set_name("file-probe").build();
    if (!scheduler.launch(probe).ok()) {
        return false;
    }
    scheduler.run_until_done();
    // The neutral resolver: CoW first, then the register's promises. It
    // is the same door the x86 lane seats, and the death a fatal fault
    // means stays here — SeatFaultDeath retires the episode, which is
    // what this world's protocol expects.
    proc::InstallFaultResolver();
    return run_probe_world();
}

}  // namespace cinux::armv7

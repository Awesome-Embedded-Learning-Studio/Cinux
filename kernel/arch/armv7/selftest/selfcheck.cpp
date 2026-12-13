#include "kernel/arch/armv7/selftest/selfcheck.hpp"

#include <cxxabi.h>

#include <atomic>
#include <memory>
#include <new>

#include "kernel/arch/armv7/signal_frame.hpp"
#include "kernel/arch/context.hpp"
#include "kernel/arch/irq_guard.hpp"
#include "kernel/arch/kernel_stack.hpp"
#include "kernel/arch/per_cpu.hpp"
#include "kernel/arch/space_control.hpp"
#include "kernel/arch/task_context.hpp"
#include "kernel/boot/print.hpp"
#include "kernel/mm/address_space.hpp"
#include "kernel/mm/cow.hpp"
#include "kernel/mm/heap.hpp"
#include "kernel/mm/page_walk.hpp"
#include "kernel/mm/pmm.hpp"
#include "kernel/mm/vmm.hpp"
#include "kernel/proc/sched_class.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/syscall/syscall.hpp"
#include "test/kernel/lib/stdlib_cases.hpp"

namespace cinux::armv7 {

namespace {

/**
 * @brief         Maps a frame into a space read-only and records one owner.
 * @param[in,out] space    The space receiving the mapping.
 * @param[in]     virtual_address   Where the frame appears.
 * @param[in]     physical          The shared frame.
 * @return        true when the ledger and the walk both accepted it.
 * @note          Both sides are mapped read-only; the first write takes a
 *                copy-on-write fault and gets a private writable frame.
 * @since         0.1.0
 * @ingroup       kernel_arch
 */
bool MapSharedFrame(cinux::mm::AddressSpace& space, unsigned long virtual_address,
                    unsigned long physical) {
    if (!cinux::mm::cow::RetainFrame(physical)) {
        return false;
    }
    if (!space.map_user(virtual_address, physical,
                        cinux::arch::page::kUser | cinux::arch::page::kReadOnly)) {
        cinux::mm::cow::ReleaseFrame(physical);
        return false;
    }
    return true;
}

}  // namespace

bool RunPmmSelfCheck() {
    auto& pmm = cinux::mm::Pmm::self();
    const unsigned long before = pmm.free_page_count();

    const cinux::base::PhysAddr first = pmm.allocate_page();
    if (first.raw == 0) {
        return false;
    }
    const cinux::base::PhysAddr second = pmm.allocate_page();
    if (second.raw == 0 || second.raw == first.raw) {
        pmm.free_page(first);
        return false;
    }

    // Identity-mapped: the physical address is its own virtual address.
    auto* const page = reinterpret_cast<volatile unsigned long*>(first.raw);
    *page            = 0x5A5A5A5AUL;
    if (*page != 0x5A5A5A5AUL) {
        pmm.free_page(first);
        pmm.free_page(second);
        return false;
    }

    pmm.free_page(first);
    pmm.free_page(second);
    if (pmm.free_page_count() != before) {
        return false;
    }

    // An order above kMaxOrder must be refused, not served.
    return pmm.allocate_pages(20).raw == 0;
}

bool RunStdlibSelfCheck() {
    const auto kFree = mm::Heap::self().free_bytes();
    for (const auto& check : test::stdlib::kCases) {
        if (!check.run() || mm::Heap::self().free_bytes() != kFree) {
            print::Println("[armv7] standard library failure: %s", check.name);
            return false;
        }
    }
    return true;
}

bool RunStaticInitSelfCheck() {
    // Exercise the compiler's fast path as well as a cancelled initialization.
    static std::atomic<unsigned> calls{0};
    const auto                   once = [] {
        static const auto kValue = calls.fetch_add(1, std::memory_order_relaxed) + 1;
        return kValue;
    };
    if (once() != 1 || once() != 1 || calls.load(std::memory_order_relaxed) != 1) {
        return false;
    }
    const arch::IrqGuard kIrq;
    __cxxabiv1::__guard  guard{};  // NOLINT(misc-include-cleaner) ABI type from cxxabi.h
    if (!__cxxabiv1::__cxa_guard_acquire(&guard)) {
        return false;
    }
    __cxxabiv1::__cxa_guard_abort(&guard);
    if (!__cxxabiv1::__cxa_guard_acquire(&guard)) {
        return false;
    }
    __cxxabiv1::__cxa_guard_release(&guard);
    return guard == 1 && !arch::IrqWasEnabled(arch::SaveAndDisableIrq()) &&
           !__cxxabiv1::__cxa_guard_acquire(&guard);
}

namespace {
alignas(16) unsigned char g_heap_arena[64 * 1024];
}  // namespace

bool RunHeapSelfCheck() {
    auto& heap = cinux::mm::Heap::self();
    if (!heap.init(reinterpret_cast<unsigned long>(g_heap_arena), sizeof(g_heap_arena))) {
        return false;
    }
    const unsigned long free_at_start = heap.free_bytes();

    auto* const first  = static_cast<unsigned char*>(heap.allocate(128));
    auto* const second = static_cast<unsigned char*>(heap.allocate(256));
    if (first == nullptr || second == nullptr || first == second) {
        return false;
    }
    if ((reinterpret_cast<unsigned long>(first) % 16U) != 0) {
        return false;
    }
    first[0]   = 0x11;
    second[0]  = 0x22;
    if (first[0] != 0x11 || second[0] != 0x22) {
        return false;
    }
    if (!heap.free(first) || !heap.free(second)) {
        return false;
    }
    if (heap.free_bytes() != free_at_start) {
        return false;
    }
    // Double free must be refused rather than corrupting the list.
    return !heap.free(first);
}

bool RunMapSelfCheck() {
    cinux::mm::KernelTables tables;
    const unsigned long      root = cinux::arch::space::ActiveRoot();
    const auto               frame = cinux::mm::Pmm::self().allocate_page();
    if (frame.raw == 0) {
        return false;
    }
    constexpr unsigned long kSpot = 0x50000000UL;
    if (!cinux::mm::walk::MapPage(tables, root, kSpot, frame.raw)) {
        mm::Pmm::self().free_page(frame);
        return false;
    }
    auto* const window = reinterpret_cast<volatile unsigned long*>(kSpot);
    *window            = 0xA5A5A5A5UL;
    return *window == 0xA5A5A5A5UL;
}

namespace {

constinit cinux::arch::CpuContext g_ctx_main{};
constinit cinux::arch::CpuContext g_ctx_other{};
cinux::arch::CpuContext* g_main_pointer = nullptr;
alignas(8) unsigned char  g_other_stack[4096];
volatile bool             g_other_ran = false;

/// The other world: note that it ran, then hand the CPU back.
extern "C" void context_other_entry() {
    unsigned low  = 0;
    unsigned high = 0;
    asm volatile("vmov %0, %1, d15" : "=r"(low), "=r"(high));
    g_other_ran = low == 0x76543210U && high == 0xfedcba98U;
    asm volatile("vmov d8, %0, %1" : : "r"(high), "r"(low) : "d8");
    cinux::arch::ContextSwitch(&g_ctx_other, g_main_pointer);
    // Prevent a sibling call from restoring d8 before the probe switches.
    asm volatile("" : : : "memory");
}

}  // namespace

bool RunSignalFrameSelfCheck() {
    arch::ArmSignalFrame input{};
    for (unsigned i = 0; i < 16; ++i) {
        input.regs[i] = 0x1000U + 4U * i;
    }
    input.regs[16] = 0x30U;  // Thumb state, user mode.
    syscall::SyscallFrame frame{};
    arch::RestoreSignalRegisters(input, frame);
    if (frame.rax != input.regs[0] || frame.rcx != input.regs[15] ||
        frame.user_rsp != input.regs[13] || frame.r11 != input.regs[16]) {
        return false;
    }
    arch::ArmSignalFrame output{};
    arch::SaveSignalRegisters(frame, output);
    for (unsigned i = 0; i <= 16; ++i) {
        if (output.regs[i] != input.regs[i]) {
            return false;
        }
    }
    return true;
}

bool RunContextSelfCheck() {
    g_other_ran    = false;
    g_ctx_other    = cinux::arch::CpuContext{};
    g_ctx_other.sp = reinterpret_cast<unsigned long>(g_other_stack) + sizeof(g_other_stack);
    g_ctx_other.sp &= ~7UL;
    g_ctx_other.lr = reinterpret_cast<unsigned long>(&context_other_entry);
    g_ctx_other.vfp_preserved[7] = 0xfedcba9876543210ULL;
    g_main_pointer = &g_ctx_main;

    cinux::arch::ContextSwitch(&g_ctx_main, &g_ctx_other);
    return g_other_ran && g_ctx_other.vfp_preserved[0] == 0x76543210fedcba98ULL;
}

bool RunPerCpuSelfCheck() {
    static cinux::arch::per_cpu::PerCpu block{};
    block.cpu_id           = 0x5A5AUL;
    block.kernel_stack_top = 0x80001000UL;
    cinux::arch::per_cpu::Install(&block);
    const auto& read_back = cinux::arch::per_cpu::self();
    if (read_back.cpu_id != 0x5A5AUL || read_back.kernel_stack_top != 0x80001000UL) {
        return false;
    }
    cinux::arch::SetKernelStackTop(0x80002000UL);
    if (cinux::arch::per_cpu::self().kernel_stack_top != 0x80002000UL) {
        return false;
    }
    if (cinux::arch::CurrentKernelStack() == 0) {
        return false;
    }
    // The block stays installed; leave it speaking for the real core.
    // A stale probe number here would index the spin ledger past its
    // four slots and corrupt memory on the first locked call.
    block.cpu_id = 0;
    return true;
}

bool RunCowSelfCheck() {
    const unsigned long kBefore = cinux::mm::Pmm::self().free_page_count();
    const auto          kFrame  = cinux::mm::Pmm::self().allocate_page();
    if (kFrame.raw == 0) {
        return false;
    }
    if (!cinux::mm::cow::RetainFrame(kFrame.raw)) {
        cinux::mm::Pmm::self().free_page(kFrame);
        return false;
    }
    cinux::mm::cow::ReleaseFrame(kFrame.raw);
    if (cinux::mm::Pmm::self().free_page_count() != kBefore - 1) {
        return false;  // the first release must not return the frame
    }
    cinux::mm::cow::ReleaseFrame(kFrame.raw);
    return cinux::mm::Pmm::self().free_page_count() == kBefore;
}

bool RunSharedSpaceSelfCheck() {
    const unsigned long kBefore = cinux::mm::Pmm::self().free_page_count();
    std::unique_ptr<mm::AddressSpace> first{new (std::nothrow) mm::AddressSpace{}};
    std::unique_ptr<mm::AddressSpace> second{new (std::nothrow) mm::AddressSpace{}};
    if (first == nullptr || second == nullptr || !first->init() || !second->init()) {
        return false;
    }
    const auto kFrame = cinux::mm::Pmm::self().allocate_page();
    if (kFrame.raw == 0) {
        return false;
    }
    if (!MapSharedFrame(*first, 0x40001000UL, kFrame.raw) ||
        !MapSharedFrame(*second, 0x40001000UL, kFrame.raw)) {
        return false;
    }
    if (first->translate(0x40001000UL) != kFrame.raw ||
        second->translate(0x40001000UL) != kFrame.raw) {
        return false;
    }
    first.reset();
    if (cinux::mm::cow::FrameShares(kFrame.raw) != 2) {
        return false;
    }
    if (second->translate(0x40001000UL) != kFrame.raw) {
        return false;  // the surviving space still owns the frame
    }
    second.reset();
    // The test itself still owns the frame; the two spaces are gone.
    if (cinux::mm::cow::FrameShares(kFrame.raw) != 1) {
        return false;
    }
    if (cinux::mm::Pmm::self().free_page_count() != kBefore - 1) {
        return false;
    }
    cinux::mm::cow::ReleaseFrame(kFrame.raw);
    return cinux::mm::Pmm::self().free_page_count() == kBefore;
}

bool RunForkSelfCheck() {
    const unsigned long kBefore = cinux::mm::Pmm::self().free_page_count();
    std::unique_ptr<mm::AddressSpace> parent{new (std::nothrow) mm::AddressSpace{}};
    std::unique_ptr<mm::AddressSpace> child{new (std::nothrow) mm::AddressSpace{}};
    if (parent == nullptr || child == nullptr || !parent->init() || !child->init()) {
        return false;
    }
    const auto kFrame = cinux::mm::Pmm::self().allocate_page();
    if (kFrame.raw == 0) {
        return false;
    }
    if (!parent->map_user(0x40008000UL, kFrame.raw)) {
        mm::Pmm::self().free_page(kFrame);
        return false;
    }
    if (!cinux::mm::cow::CloneInto(*parent, *child)) {
        return false;
    }
    if (parent->translate(0x40008000UL) != kFrame.raw ||
        child->translate(0x40008000UL) != kFrame.raw) {
        return false;
    }
    if (cinux::mm::cow::FrameShares(kFrame.raw) != 2) {
        return false;
    }
    child.reset();
    if (parent->translate(0x40008000UL) != kFrame.raw) {
        return false;  // the parent still owns the shared frame
    }
    if (cinux::mm::cow::FrameShares(kFrame.raw) != 1) {
        return false;
    }
    parent.reset();
    return cinux::mm::Pmm::self().free_page_count() == kBefore;
}

bool RunSpaceSelfCheck() {
    const unsigned long kBefore = cinux::mm::Pmm::self().free_page_count();
    std::unique_ptr<mm::AddressSpace> space{new (std::nothrow) mm::AddressSpace{}};
    if (space == nullptr || !space->init()) {
        return false;
    }
    const auto kFrame = cinux::mm::Pmm::self().allocate_page();
    if (kFrame.raw == 0) {
        return false;
    }
    if (!space->map_user(0x40001000UL, kFrame.raw)) {
        mm::Pmm::self().free_page(kFrame);
        return false;
    }
    space.reset();
    const unsigned long kAfter = cinux::mm::Pmm::self().free_page_count();
    return kAfter == kBefore;
}

namespace {

bool g_scheduler_probe_ran = false;

/// The probe task's body: records its visit and retires through the
/// shared exit path, which hands control back to main.
void SchedulerProbeBody() {
    g_scheduler_probe_ran = test::stdlib::ThreadCases();
    print::Println(g_scheduler_probe_ran ? "[armv7] selfcheck standard threads ok"
                                         : "[armv7] selfcheck standard threads FAILED");
    const bool kFiles = test::stdlib::FileCases();
    print::Println(kFiles ? "[armv7] selfcheck fstream ok" : "[armv7] selfcheck fstream FAILED");
    g_scheduler_probe_ran = g_scheduler_probe_ran && kFiles;
    cinux::proc::Scheduler::self().exit_current(0);
}

}  // namespace

bool RunSchedulerSelfCheck() {
    cinux::proc::Scheduler::self().install_class(cinux::proc::DefaultFifoClass());
    cinux::proc::InstallKernelSwitchSink();
    cinux::proc::Task* const kProbe =
        cinux::proc::TaskBuilder().set_entry(SchedulerProbeBody).set_name("schedprobe").build();
    if (!cinux::proc::Scheduler::self().launch(kProbe).ok()) {
        return false;
    }
    // Preemption stays off: the probe retires itself before this call
    // answers, and the timer never needs to move it.
    cinux::proc::Scheduler::self().run_until_done();
    return g_scheduler_probe_ran;
}

}  // namespace cinux::armv7

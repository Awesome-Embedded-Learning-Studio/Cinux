#include <atomic>
#include <memory>
#include <new>

#include "cinux/memory.hpp"
#include "cinux/text.hpp"
#include "kernel/arch/context.hpp"
#include "kernel/arch/halt.hpp"
#include "kernel/arch/instructions.hpp"
#include "kernel/arch/per_cpu.hpp"
#include "kernel/arch/per_cpu_config.hpp"
#include "kernel/arch/space_control.hpp"
#include "kernel/arch/task_switch.hpp"
#include "kernel/mm/layout.hpp"
#include "kernel/mm/pmm.hpp"
#include "kernel/mm/vmm.hpp"
#include "kernel/proc/proc_config.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/task.hpp"

namespace cinux::proc {

namespace {

static_assert((1U << static_cast<unsigned>(kStackOrder)) == kStackPages,
              "order matches the stack size");

[[noreturn]] void task_exit_hook() {
    Scheduler::self().exit_current(0);
    cinux::arch::Halt();
}

void arm_task_entry(const Task& task) {
    unsigned long long const kStackTop = task.stack_base + kStackBytes;
    cinux::arch::ArmTaskStack(kStackTop);
    unsigned long long const kRoot =
        (task.user_root != 0) ? task.user_root : cinux::mm::KernelPageRoot();
    if (cinux::arch::space::ActiveRoot() != kRoot) {
        cinux::arch::space::SwitchRoot(kRoot);
    }
}

void swap_address_regs(Task* outgoing, const Task* incoming) {
    if (outgoing != nullptr) {
        cinux::arch::StoreTaskAddressRegs(outgoing->ctx.fs_base, outgoing->ctx.gs_base);
    }
    if (incoming != nullptr) {
        cinux::arch::LoadTaskAddressRegs(incoming->ctx.fs_base, incoming->ctx.gs_base);
    }
}

class KernelSwitchSink {
public:
    void switch_tasks(Task& outgoing, Task& incoming) {
        arm_task_entry(incoming);
        swap_address_regs(&outgoing, &incoming);
        const auto kCpu = arch::per_cpu::PerCpu::self().cpu_id;
        std::atomic_ref(incoming.on_cpu).store(static_cast<int>(kCpu), std::memory_order_release);
        cinux::arch::SwitchTaskContext(outgoing.ctx, incoming.ctx, &outgoing.on_cpu);
    }

    void enter_from_main(Task& incoming) {
        arm_task_entry(incoming);
        swap_address_regs(nullptr, &incoming);
        const auto kCpu = arch::per_cpu::PerCpu::self().cpu_id;
        std::atomic_ref(incoming.on_cpu).store(static_cast<int>(kCpu), std::memory_order_release);
        cinux::arch::SwitchTaskContext(main_ctx_[kCpu], incoming.ctx, nullptr);
    }

    void return_to_main(Task& outgoing) {
        if (cinux::arch::space::ActiveRoot() != cinux::mm::KernelPageRoot()) {
            cinux::arch::space::SwitchRoot(cinux::mm::KernelPageRoot());
        }
        swap_address_regs(&outgoing, nullptr);
        cinux::arch::SwitchTaskContext(outgoing.ctx,
                                       main_ctx_[arch::per_cpu::PerCpu::self().cpu_id],
                                       &outgoing.on_cpu);
    }

    void reclaim(Task& dead) {
        while (std::atomic_ref(dead.on_cpu).load(std::memory_order_acquire) != -1) {
            arch::CpuRelax();
        }
        const auto kStackPhys = cinux::mm::DirectMapPhys(dead.stack_base);
        cinux::mm::Pmm::self().free_pages(cinux::base::PhysAddr{kStackPhys}, kStackOrder);
        delete &dead;
    }

private:
    cinux::arch::CpuContext main_ctx_[arch::per_cpu::kMaxCpus]{};
};

KernelSwitchSink g_kernel_sink;

}  // namespace

void InstallKernelSwitchSink() {
    Scheduler::self().init(g_kernel_sink);
}

TaskBuilder& TaskBuilder::set_entry(void (*entry)()) {
    entry_ = entry;
    return *this;
}

TaskBuilder& TaskBuilder::set_name(const char* name) {
    name_ = name;
    return *this;
}

TaskBuilder& TaskBuilder::set_parent(Task& parent) {
    parent_ = &parent;
    return *this;
}

TaskBuilder& TaskBuilder::set_priority(unsigned char priority) {
    priority_ = priority;
    return *this;
}

TaskBuilder& TaskBuilder::set_class(SchedulingClass& cls) {
    class_ = &cls;
    return *this;
}

Task* TaskBuilder::build() {
    if (entry_ == nullptr) {
        return nullptr;
    }
    const cinux::base::PhysAddr kBase = cinux::mm::Pmm::self().allocate_pages(kStackOrder);
    if (kBase == cinux::base::PhysAddr{}) {
        return nullptr;
    }
    std::unique_ptr<Task> task{new (std::nothrow) Task};
    if (!task || !task->resources_ready()) {
        cinux::mm::Pmm::self().free_pages(kBase, kStackOrder);
        return nullptr;
    }
    Task* const         kBorn      = task.get();
    const unsigned long kStackVirt = cinux::mm::DirectMapVirt(kBase.raw);
    const StartPlan     kPlan{
        .trampoline   = reinterpret_cast<unsigned long long>(&TaskTrampoline),
        .entry        = reinterpret_cast<unsigned long long>(entry_),
        .exit_hook    = reinterpret_cast<unsigned long long>(&task_exit_hook),
        .stack_bottom = kStackVirt,
        .stack_top    = kStackVirt + kStackBytes,
    };
    PrepareTaskContext(kBorn->ctx, kPlan);
    kBorn->state = TaskState::kReady;
    kBorn->name  = name_;
    if (name_ != nullptr) {
        base::CopyText(kBorn->comm, name_);
    }
    kBorn->stack_base  = kStackVirt;
    kBorn->parent      = parent_;
    kBorn->priority    = priority_;
    kBorn->sched_class = class_;
    cinux::base::CopyBytes(kBorn->limits, kDefaultResourceLimits, sizeof(kDefaultResourceLimits));
    return task.release();
}

}  // namespace cinux::proc

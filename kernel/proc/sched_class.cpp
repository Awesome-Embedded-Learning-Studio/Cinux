#include "kernel/proc/sched_class.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <ranges>
#include <span>
#include <utility>

#include "kernel/arch/per_cpu.hpp"
#include "kernel/proc/proc_config.hpp"
#include "kernel/proc/task.hpp"

namespace cinux::proc {

namespace {

// A fixed row never allocates in the IRQ path. Only the active prefix
// participates in searches and a task owned by another CPU stays queued.
class ClassQueue {
    using Row = std::span<Task*>;

public:
    bool push(Task& task) {
        if (count_ == slots_.size()) {
            return false;
        }
        slots_[count_++] = &task;
        return true;
    }

    Task* take_front() { return take(std::ranges::find_if(active(), available)); }

    bool remove(Task& task) { return take(std::ranges::find(active(), &task)) != nullptr; }

    Task* take_best_priority() {
        // min_element returns the first minimum, keeping FIFO order on ties.
        auto candidates = active() | std::views::filter(available);
        return take(std::ranges::min_element(candidates, {}, &Task::priority).base());
    }

private:
    Row active() { return Row{slots_}.first(count_); }

    Task* take(Row::iterator pos) {
        const auto kEnd = active().end();
        if (pos == kEnd) {
            return nullptr;
        }
        auto* const kChosen = *pos;
        std::move(pos + 1, kEnd, pos);
        --count_;
        return kChosen;
    }

    static bool available(const Task* task) {
        const int kOwner = std::atomic_ref(task->on_cpu).load(std::memory_order_acquire);
        return kOwner == -1 || std::cmp_equal(kOwner, arch::per_cpu::PerCpu::self().cpu_id);
    }

    std::array<Task*, kReadyQueueCapacity> slots_{};
    std::size_t                            count_{};
};

class FifoClass final : public SchedulingClass {
public:
    [[nodiscard]] const char* name() const override { return "fifo"; }

    bool enqueue(Task& task) override { return row_.push(task); }

    [[nodiscard]] Task* pick() override { return row_.take_front(); }

    bool remove(Task& task) override { return row_.remove(task); }

    [[nodiscard]] bool wants_rotate(unsigned int slice_ticks) const override {
        return slice_ticks >= kTimeSliceTicks;
    }

private:
    ClassQueue row_{};
};

class PriorityClassImpl final : public SchedulingClass {
public:
    [[nodiscard]] const char* name() const override { return "priority"; }

    bool enqueue(Task& task) override { return row_.push(task); }

    [[nodiscard]] Task* pick() override { return row_.take_best_priority(); }

    bool remove(Task& task) override { return row_.remove(task); }

    [[nodiscard]] bool wants_rotate(unsigned int slice_ticks) const override {
        return slice_ticks >= kTimeSliceTicks;
    }

private:
    ClassQueue row_{};
};

}  // namespace

SchedulingClass& DefaultFifoClass() {
    static constinit FifoClass instance{};
    return instance;
}

SchedulingClass& PriorityClass() {
    static constinit PriorityClassImpl instance{};
    return instance;
}

}  // namespace cinux::proc

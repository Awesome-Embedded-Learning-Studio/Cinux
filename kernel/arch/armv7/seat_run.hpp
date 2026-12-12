/**
 * @file    seat_run.hpp
 * @brief   The per-task seat state both seat halves share.
 *
 * A seated user process carries one SeatRun through its task. The
 * production seat machinery and the self-check probe share this record.
 *
 * @author  Charliechen114514
 * @date    2026-11-17
 * @version 0.1.0
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace cinux::arch {
struct CpuContext;
}  // namespace cinux::arch

namespace cinux::mm {
class AddressSpace;
class VmaStore;
}  // namespace cinux::mm

namespace cinux::armv7 {

/// The per-task state a running user world lives in. The words sit on
/// the launcher's stack and outlive the body; the task's arch_seat
/// points here so every episode side finds the current process's own
/// world without a side registry.
struct SeatRun {
    mm::AddressSpace*        space = nullptr;
    mm::VmaStore*            ranges = nullptr;
    cinux::arch::CpuContext* body = nullptr;  // where the parked kernel half waits
    unsigned long            exit_status = 0;
    bool                     exited      = false;
    bool                     spoke       = false;
};

}  // namespace cinux::armv7

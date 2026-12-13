/**
 * @file    selfcheck.hpp
 * @brief   In-image capability checks for the armv7 lane.
 *
 * These are small, load-bearing assertions about kernel services, run
 * inside the image itself: no host framework, no x86 boot chain. The
 * first one covers the physical page manager.
 *
 * @author  Charliechen114514
 * @date    2026-11-12
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace cinux::armv7 {

/// Allocates, touches, frees, and refuses an impossible order.
[[nodiscard]] bool RunPmmSelfCheck();

/// Validate the ARM EABI local-static guard and its retry path.
[[nodiscard]] bool RunStaticInitSelfCheck();

/// Exercises the heap allocator over a static arena.
[[nodiscard]] bool RunHeapSelfCheck();

/// Run the same standard library checks as x86 after the paged heap is live.
[[nodiscard]] bool RunStdlibSelfCheck();

/// Maps one fresh page through the shared walk and writes through it.
[[nodiscard]] bool RunMapSelfCheck();

/// Check the integer and banked registers across signal save/restore.
[[nodiscard]] bool RunSignalFrameSelfCheck();

/// Switches into a hand-built context and checks it switched back.
[[nodiscard]] bool RunContextSelfCheck();

/// Installs a per-CPU block and reads it back through TPIDRPRW.
[[nodiscard]] bool RunPerCpuSelfCheck();

/// Shares one frame, releases one owner, and checks it stays allocated.
[[nodiscard]] bool RunCowSelfCheck();

/// Shares one frame between two spaces; tearing one down must leave the
/// other translating it, and tearing both must return every page.
[[nodiscard]] bool RunSharedSpaceSelfCheck();

/// Clones a user subtree, checks both sides share it, then tears both down.
[[nodiscard]] bool RunForkSelfCheck();

/// Builds an address space, maps one frame, tears it down, and checks that
/// the allocator got the frame and the tables back.
[[nodiscard]] bool RunSpaceSelfCheck();

/// Runs two tasks that yield to each other and checks the step counts.
[[nodiscard]] bool RunTaskSelfCheck();

/// Verify the disposable card through both the device and partition ports.
void CheckStorage();

/// Read back the mounted file world and inject a test input report.
void CheckFileWorld();

/// Check the self-test page under the boot root.
[[nodiscard]] bool TwoLevelDemo();

/// A kernel task built, seated, and retired through the shared
/// scheduler: one round trip from main into a real Task and back.
[[nodiscard]] bool RunSchedulerSelfCheck();

/// A user process on a real scheduler Task: drops to user mode on its
/// own stack, writes through the seated file table, returns, retires.
[[nodiscard]] bool RunSchedulerUserSelfCheck();

}  // namespace cinux::armv7

/** @file poll_state.hpp
 * @brief Readiness and durable notification generations for edge consumers.
 * @ingroup kernel_fs
 */
#pragma once
namespace cinux::fs {
/// Generations are captured before readiness, or together under the backend lock.
/// Each interested direction advances when it would wake a poll waiter. Reading
/// data never erases a generation, so drain/refill between scans remains visible.
struct PollState {
    unsigned short     ready   = 0;
    unsigned long long input   = 0;
    unsigned long long output  = 0;
    unsigned long long closure = 0;
};
}

/**
 * @file spin_mutex.hpp
 * @brief OS-independent atomic exclusion for short non-sleeping sections.
 * @author Charliechen114514
 * @date 2026-10-20
 * @version 0.1
 * @since 0.3.0
 * @ingroup base_utility
 * @copyright Copyright (c) 2026
 */
#pragma once

#include <atomic>
#include <mutex>

namespace cinux::base {

/**
 * @brief Acquire/release exclusion with interrupt policy left to its caller.
 * @since 0.3.0
 * @ingroup base_utility
 */
class SpinMutex {
public:
    /**
     * @brief Hold one mutex for the enclosing scope.
     * @since 0.3.0
     * @ingroup base_utility
     */
    using Guard = std::scoped_lock<SpinMutex>;

    /**
     * @brief Wait until exclusive ownership is acquired.
     * @since 0.3.0
     * @ingroup base_utility
     */
    void lock() {
        while (held_.test_and_set(std::memory_order_acquire)) {
            while (held_.test(std::memory_order_relaxed)) {
                std::atomic_signal_fence(std::memory_order_seq_cst);
            }
        }
    }

    /**
     * @brief Publish changes and release exclusive ownership.
     * @since 0.3.0
     * @ingroup base_utility
     */
    void unlock() { held_.clear(std::memory_order_release); }

    /**
     * @brief Acquire for the returned guard's lifetime.
     * @return An owning scope guard.
     * @since 0.3.0
     * @ingroup base_utility
     */
    [[nodiscard]] Guard guard() { return Guard(*this); }

private:
    std::atomic_flag held_;
};

}

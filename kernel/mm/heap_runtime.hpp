/**
 * @file    heap_runtime.hpp
 * @brief   The kernel side of the heap: pages in, allocations out.
 *
 * The Heap class knows arithmetic; this face knows pages. BringUpHeap
 * maps the initial span in the heap window and hands it to the
 * allocator. The allocation path grows that span through the shared walk when
 * a request does not fit. Ordinary and aligned new stop on exhaustion.
 * Their <new> nothrow overloads return nullptr instead. Delete expressions
 * select the matching alignment automatically. Callers of the raw aligned
 * operators must pass the same alignment on release. Hosted builds use
 * their own C++ runtime.
 *
 * @author  Charliechen114514
 * @date    2026-10-05
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_mm
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace cinux::mm {

/**
 * @brief         Maps the initial heap span and starts the allocator.
 *
 * @return        true when Heap::self() is ready to serve.
 * @note          Runs after BringUpAddressSpace: the walk needs the
 *                formal layout, and the ledger must be up to feed it.
 * @warning       None
 * @throws        None
 * @since         0.1.0
 * @ingroup       kernel_mm
 */
bool BringUpHeap();

}  // namespace cinux::mm

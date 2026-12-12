/**
 * @file    cow_repair.hpp
 * @brief    Control tracing of ARM write-fault repairs.
 *
 * @author  Charliechen114514
 * @date    2026-11-13
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace cinux::mm::cow {

/**
 * @brief         Opens or closes the repair trace.
 * @param[in]     on  True prints each repair's page; false stays
 *                    silent. The init lane disables self-test diagnostics.
 * @since         0.1.0
 * @ingroup       kernel_arch
 */
void SetTraceRepairs(bool on);

}  // namespace cinux::mm::cow

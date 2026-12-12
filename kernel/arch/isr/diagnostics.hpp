/**
 * @file    diagnostics.hpp
 * @brief   Optional page-fault diagnostics for ports with a fault reporter.
 * @author  Charliechen114514
 * @date    2026-12-12
 * @version 0.1
 * @since   0.3.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace cinux::arch::isr {

/// Observe a fault after repair has failed, without changing its outcome.
using PageFaultDiagnoser = void (*)(unsigned long long address, unsigned long long error_code);

/**
 * @brief         Register a diagnostic callback with the exception reporter.
 * @param[in]     diagnoser   Callback, or nullptr to uninstall.
 * @since         0.3.0
 * @ingroup       kernel_arch
 */
void InstallPageFaultDiagnoser(PageFaultDiagnoser diagnoser);

}  // namespace cinux::arch::isr

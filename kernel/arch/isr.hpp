/**
 * @file    isr.hpp
 * @brief   Page-fault information shared by the ports and the memory subsystem.
 *
 * The bit assignments match the low bits of the x86 page-fault error code.
 * Other ports translate their hardware status before calling the resolver.
 * Hardware vectors, saved frames and status registers stay in the port.
 *
 * @author  Charliechen114514
 * @date    2026-11-12
 * @version 0.2
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace cinux::arch::isr {

constexpr unsigned long long kFaultProtection  = 1ULL << 0U;  ///< Permission violation.
constexpr unsigned long long kFaultWasWrite    = 1ULL << 1U;  ///< Write access.
constexpr unsigned long long kFaultFromUser    = 1ULL << 2U;  ///< User-mode access.
constexpr unsigned long long kFaultReserved    = 1ULL << 3U;  ///< Reserved descriptor bit.
constexpr unsigned long long kFaultInstruction = 1ULL << 4U;  ///< Instruction fetch.

/// Return true when the faulting instruction can be retried.
using PageFaultResolver = bool (*)(unsigned long long address, unsigned long long error_code);

/**
 * @brief         Register the page-fault repair callback.
 * @param[in]     resolver   Callback, or nullptr to uninstall.
 * @since         0.2.0
 * @ingroup       kernel_arch
 */
void InstallPageFaultResolver(PageFaultResolver resolver);

}  // namespace cinux::arch::isr

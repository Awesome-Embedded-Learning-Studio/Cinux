/**
 * @file    input.hpp
 * @brief   Input polling required by a port before a scheduler wait.
 * @author  Charliechen114514
 * @date    2026-12-12
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_platform
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace cinux::platform {

/** @brief Drain pending input on ports where the console needs assistance. */
void PumpInput();

}  // namespace cinux::platform

/**
 * @file    uart.hpp
 * @brief   i.MX6ULL UART1 as a polling console, 115200 8N1.
 *
 * The i.MX UART lives at a fixed MMIO window and carries one quirk worth
 * knowing: its baud clock is not a register value but a chain. UART1's
 * root clock comes out of PLL3 at 80 MHz on reset; UFCR divides it by two
 * to 40 MHz; the bit clock is ref * (UBIR + 1) / (16 * (UBMR + 1)). With
 * UBIR = 15 and UBMR = 346 that is 115273 baud, 0.06% above 115200. QEMU
 * does not model the baud rate, so this is written for silicon.
 *
 * @author  Charliechen114514
 * @date    2026-11-12
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#pragma once

#include <cstdint>

namespace cinux::armv7 {

/// UART1's line at the GIC: SPI 26, so GIC id 58. The device tree names
/// the raw SPI number; the GIC counts sixteen software interrupts and
/// sixteen per-processor ones ahead of the shared bank.
inline constexpr std::uint32_t kUart1InterruptId = 58;

/// Programs UART1 for 115200 8N1 with the transmitter and receiver on.
void UartInit();

/// Sends one byte, waiting for the transmitter to be ready.
void UartPutChar(char character);

/// Waits until the transmitter has fully emptied, transmit FIFO and
/// shift register both, so the last byte has left the machine.
void UartDrain();

/// Sends a NUL-terminated string.
void UartWrite(const char* text);

/// Reports whether a received byte is waiting in URXD.
[[nodiscard]] bool UartReceiveReady();

/// Takes the waiting byte; only call after UartReceiveReady.
[[nodiscard]] char UartReadChar();

/// Raises UART1's receive line at the GIC. From here every byte that
/// lands raises the interrupt, so a paste cannot outwait the poll.
void UartEnableRxInterrupt();

}  // namespace cinux::armv7

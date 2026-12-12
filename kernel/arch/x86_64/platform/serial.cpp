/**
 * @file    serial.cpp
 * @brief   The serial port behind the neutral Serial face, x86-64.
 *
 * Here that port is COM1, an 8250-UART on the legacy I/O ports,
 * programmed for polling: 115200 8N1, FIFOs on, interrupts off. The
 * bytes leave through the same OutB every other driver uses.
 *
 * @author  Charliechen114514
 * @date    2026-11-13
 * @version 0.1.0
 * @since   0.1.0
 * @ingroup kernel_platform
 * @copyright Copyright (c) 2026
 */

#include "kernel/drivers/serial/serial.hpp"

#include <stdint.h>

#include "kernel/arch/x86_64/platform/io.hpp"
#include "kernel/platform/input.hpp"

namespace cinux::driver {

namespace {

constexpr uint16_t kCom1Base = 0x3F8;

constexpr uint8_t kRegData = 0x0;
constexpr uint8_t kRegIer  = 0x1;
constexpr uint8_t kRegFcr  = 0x2;
constexpr uint8_t kRegLcr  = 0x3;
constexpr uint8_t kRegMcr  = 0x4;
constexpr uint8_t kRegLsr  = 0x5;

constexpr uint8_t kLsrThre = 0x20;
constexpr uint8_t kLsrTemt = 0x40;
constexpr uint8_t kLsrDr   = 0x01;

/// The 8250 comes up speaking whatever the bootloader left; this
/// sequence retires that state: interrupts off, DLAB-latched divisor
/// for 115200, eight data bits, one stop, no parity, FIFOs on and
/// cleared, and DTR+RTS+OUT2 so the line is driven.
constexpr PortWrite kInitSequence[] = {
    {.port = kCom1Base + kRegIer, .value = 0x00},  {.port = kCom1Base + kRegLcr, .value = 0x80},
    {.port = kCom1Base + kRegData, .value = 0x01}, {.port = kCom1Base + kRegIer, .value = 0x00},
    {.port = kCom1Base + kRegLcr, .value = 0x03},  {.port = kCom1Base + kRegFcr, .value = 0xC7},
    {.port = kCom1Base + kRegMcr, .value = 0x0B},
};

}  // namespace

/// Idempotent bring-up of the polling port.
void SerialInit() {
    for (const PortWrite& write : kInitSequence) {
        OutB(write);
    }
}

/// One byte out, waiting until the line can take it.
void SerialPutChar(char character) {
    WaitBitsSet(kCom1Base + kRegLsr, kLsrThre);
    OutB({.port = kCom1Base + kRegData, .value = static_cast<uint8_t>(character)});
}

/// Waits until the transmitter has fully emptied.
void SerialDrain() {
    WaitBitsSet(kCom1Base + kRegLsr, kLsrTemt);
}

/// Polls one byte in, false when the line is quiet.
bool SerialTryGetChar(char* out) {
    const auto kStatus = InB(kCom1Base + kRegLsr);
    if ((kStatus & kLsrDr) == 0) {
        return false;
    }
    *out = static_cast<char>(InB(kCom1Base + kRegData));
    return true;
}

/// Whether a byte waits behind the data-ready bit.
bool SerialHasKey() {
    const auto kStatus = InB(kCom1Base + kRegLsr);
    return (kStatus & kLsrDr) != 0;
}

}  // namespace cinux::driver

namespace cinux::platform {
// The console reader drains COM1 itself; there is no extra polling queue.
void PumpInput() {}
}  // namespace cinux::platform

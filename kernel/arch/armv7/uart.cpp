#include "kernel/arch/armv7/uart.hpp"

namespace cinux::armv7 {

namespace {

/// UART1's MMIO base on the i.MX6ULL.
constexpr std::uintptr_t kUart1Base = 0x02020000U;

namespace uart_reg {
constexpr std::uint32_t kUrxd = 0x00;
constexpr std::uint32_t kUtxd = 0x40;
constexpr std::uint32_t kUcr1 = 0x80;
constexpr std::uint32_t kUcr2 = 0x84;
constexpr std::uint32_t kUcr3 = 0x88;
constexpr std::uint32_t kUcr4 = 0x8C;
constexpr std::uint32_t kUfcr = 0x90;
constexpr std::uint32_t kUsr2 = 0x98;
constexpr std::uint32_t kUts1 = 0xB4;

/// UTS1 bit 5: the receive FIFO is empty.
constexpr std::uint32_t kUts1RxEmpty = 1U << 5U;
/// UTS1 bit 6: the whole transmit path, FIFO and shifter, is empty.
constexpr std::uint32_t kUts1TxEmpty = 1U << 6U;
constexpr std::uint32_t kUbir = 0xA4;
constexpr std::uint32_t kUbmr = 0xA8;
}  // namespace uart_reg

constexpr std::uint32_t kUcr1Uarten = 1U << 0;
constexpr std::uint32_t kUcr2Srst   = 1U << 0;
constexpr std::uint32_t kUcr2Rxen   = 1U << 1;
constexpr std::uint32_t kUcr2Txen   = 1U << 2;
constexpr std::uint32_t kUcr2Ws     = 1U << 5;  // 1 selects 8 data bits.
constexpr std::uint32_t kUcr2Irts   = 1U << 14;
constexpr std::uint32_t kUcr3Dsr    = 1U << 10;  // Data set ready, as U-Boot sets it.
constexpr std::uint32_t kUcr3RxdMuxSel = 1U << 2;  // The manual says always set.
constexpr std::uint32_t kUsr2Txdc      = 1U << 3;
constexpr std::uint32_t kUfcrRfdivDiv2 = 4U << 7;
// UFCR bits [5:0] are the receive threshold: the receive-ready flag is
// measured against it, and with one byte the line drops as the FIFO
// empties, on QEMU's model and on silicon both.
constexpr std::uint32_t kUfcrRxtlOne = 1;
// UCR1 bit 9: receive-ready interrupt enable.
constexpr std::uint32_t kUcr1Rrdyen  = 1U << 9U;
constexpr std::uint32_t kUbirValue     = 15;
constexpr std::uint32_t kUbmrValue     = 346;

std::uint32_t ReadRegister(std::uint32_t offset) {
    return *reinterpret_cast<volatile std::uint32_t*>(kUart1Base + offset);
}

void WriteRegister(std::uint32_t offset, std::uint32_t value) {
    *reinterpret_cast<volatile std::uint32_t*>(kUart1Base + offset) = value;
}

/// Gives the controller a moment after the soft reset before reprogramming.
void WaitForReset() {
    for (std::uint32_t spin = 0; spin < 1000; spin = spin + 1) {
        asm volatile("" ::: "memory");
    }
}

}  // namespace

void UartInit() {
    WriteRegister(uart_reg::kUcr1, 0);
    // SRST self-clears on silicon; QEMU's model keeps it set, so the reset
    // is not polled: the final UCR2 write settles both models.
    WriteRegister(uart_reg::kUcr2, kUcr2Srst);
    WaitForReset();

    WriteRegister(uart_reg::kUcr3, kUcr3Dsr | kUcr3RxdMuxSel);
    WriteRegister(uart_reg::kUcr4, 0);
    WriteRegister(uart_reg::kUfcr, kUfcrRfdivDiv2 | kUfcrRxtlOne);
    WriteRegister(uart_reg::kUbir, kUbirValue);
    WriteRegister(uart_reg::kUbmr, kUbmrValue);

    // 8 data bits, ignore RTS, transmitter and receiver on.
    WriteRegister(uart_reg::kUcr2, kUcr2Ws | kUcr2Irts | kUcr2Txen | kUcr2Rxen);
    WriteRegister(uart_reg::kUcr1, kUcr1Uarten);
}

void UartPutChar(char character) {
    while ((ReadRegister(uart_reg::kUsr2) & kUsr2Txdc) == 0) {
    }
    WriteRegister(uart_reg::kUtxd,
                  static_cast<std::uint32_t>(static_cast<unsigned char>(character)));
}

void UartDrain() {
    // UTS1's TXEMPTY covers the whole transmit path, FIFO and shifter.
    while ((ReadRegister(uart_reg::kUts1) & uart_reg::kUts1TxEmpty) == 0) {
    }
}

bool UartReceiveReady() {
    // UTS1's RXEMPTY is the authoritative "is anything queued" bit. The
    // USR2 RDR bit is cleared by reading URXD, so it under-reports when a
    // caller peeks; UTS1 stays honest until the byte is taken.
    return (ReadRegister(uart_reg::kUts1) & uart_reg::kUts1RxEmpty) == 0;
}

void UartEnableRxInterrupt() {
    // A read-modify-write, not a fresh program: the enable bit rides
    // beside UARTEN in UCR1, and the console is already speaking.
    const std::uint32_t kImage = ReadRegister(uart_reg::kUcr1);
    WriteRegister(uart_reg::kUcr1, kImage | kUcr1Rrdyen);
}

char UartReadChar() {
    return static_cast<char>(ReadRegister(uart_reg::kUrxd) & 0xFFU);
}

void UartWrite(const char* text) {
    for (const char* cursor = text; *cursor != '\0'; ++cursor) {
        UartPutChar(*cursor);
    }
}

}  // namespace cinux::armv7

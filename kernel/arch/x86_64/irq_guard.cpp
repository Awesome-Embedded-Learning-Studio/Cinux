#include "kernel/arch/x86_64/irq_guard.hpp"

namespace cinux::arch {

unsigned long long SaveAndDisableIrq() {
    unsigned long long snapshot = 0;  // NOLINT(misc-const-correctness) written by the asm output
    __asm__ volatile("pushfq\n\tpopq %0\n\tcli" : "=r"(snapshot) : : "memory");
    return snapshot;
}

void RestoreIrq(unsigned long long snapshot) {
    if (IrqWasEnabled(snapshot)) {
        __asm__ volatile("sti" : : : "memory");
    }
}

void EnableIrqAndHalt() {
    __asm__ volatile("sti; hlt" : : : "memory");
}

}  // namespace cinux::arch

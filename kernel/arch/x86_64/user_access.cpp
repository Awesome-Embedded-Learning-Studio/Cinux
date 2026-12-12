/**
 * @file    user_access.cpp
 * @brief   The x86-64 door into user memory: the SMAP window, the
 *          annotated byte move, and its exception-table fixups.
 *
 * A user copy runs through rep movsb, with an exception-table entry
 * planted against the move so a fault mid-copy lands on a fixup word
 * that shuts the SMAP window, clears the verdict, and rejoins the normal
 * exit. Which instruction carries the move, and how the recovery point
 * is expressed, is the port's business.
 *
 * @author  Charliechen114514
 * @date    2026-11-12
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#include "kernel/arch/user_access.hpp"

namespace cinux::arch {
namespace {
// Set at boot, before the first user copy. CPUs without SMAP must never
// execute STAC/CLAC. The exception-table entries close all open windows.
bool g_windows_armed = false;
}  // namespace

void ArmUserWindows(bool supported) {
    g_windows_armed = supported;
}

bool MoveUserBytes(unsigned long long destination, unsigned long long source,
                   unsigned long long bytes) {
    unsigned long long verdict = 1;  // NOLINT(misc-const-correctness) written by the asm output
    if (g_windows_armed) {
        asm volatile(
            "stac\n"
            "1: rep movsb\n"
            "2: clac\n"
            ".pushsection .ex_table,\"a\"\n"
            ".balign 16\n"
            ".quad 1b, 3f\n"
            ".popsection\n"
            "jmp 4f\n"
            "3: clac\n"
            "xorq %q0, %q0\n"
            "4:\n"
            : "+r"(verdict), "+D"(destination), "+S"(source), "+c"(bytes)
            :
            : "memory", "cc");
        return verdict != 0;
    }
    asm volatile(
        "1: rep movsb\n"
        ".pushsection .ex_table,\"a\"\n"
        ".balign 16\n"
        ".quad 1b, 2f\n"
        ".popsection\n"
        "jmp 3f\n"
        "2: xorq %q0, %q0\n"
        "3:\n"
        : "+r"(verdict), "+D"(destination), "+S"(source), "+c"(bytes)
        :
        : "memory", "cc");
    return verdict != 0;
}

/// Fault-contained atomic user-word update; expected receives the observed value.
bool CompareExchangeUserWord(unsigned long long address, unsigned& expected, unsigned desired) {
    unsigned long verdict = 1;
    if (g_windows_armed) {
        asm volatile(
            "stac\n"
            "1: lock cmpxchgl %3, (%2)\n"
            "clac\n"
            ".pushsection .ex_table,\"a\"\n.balign 16\n.quad 1b, 2f\n.popsection\n"
            "jmp 3f\n2: clac\nxorq %0, %0\n3:\n"
            : "+&r"(verdict), "+a"(expected)
            : "r"(address), "r"(desired)
            : "memory", "cc");
    } else {
        asm volatile(
            "1: lock cmpxchgl %3, (%2)\n"
            ".pushsection .ex_table,\"a\"\n.balign 16\n.quad 1b, 2f\n.popsection\n"
            "jmp 3f\n2: xorq %0, %0\n3:\n"
            : "+&r"(verdict), "+a"(expected)
            : "r"(address), "r"(desired)
            : "memory", "cc");
    }
    return verdict != 0;
}

}  // namespace cinux::arch

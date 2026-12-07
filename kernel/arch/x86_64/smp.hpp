/**
 * @file smp.hpp
 * @brief Secondary processor startup and mechanism readback.
 * @author Charliechen114514
 * @date 2026-10-20
 * @version 0.1
 * @since 0.3.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */
#pragma once

namespace cinux::arch::smp {

/**
 * @brief Hardware mechanism snapshot captured on its owning processor.
 * @since 0.3.0
 * @ingroup kernel_arch
 */
struct CpuMechanisms {
    unsigned long long cr4;
    unsigned long long efer;
    unsigned long long lstar;
    unsigned long long star;
    unsigned long long sfmask;
    unsigned long long gdt_base;
    unsigned long long tss_base;
    unsigned long long owned_tss;
    unsigned int       task_register;
    unsigned int       timer_interrupts;
    unsigned int       cpu_id;
    unsigned int       apic_id;
    unsigned int       magic;
};

/**
 * @brief Boot firmware processors and wait for their mechanism readback.
 * @return True when all discovered secondary processors reported online.
 * @since 0.3.0
 * @ingroup kernel_arch
 */
[[nodiscard]] bool BootSecondaryCpus();

/**
 * @brief Count processors that completed initialization.
 * @return Online count including the BSP.
 * @since 0.3.0
 * @ingroup kernel_arch
 */
[[nodiscard]] unsigned int OnlineCpuCount();

/**
 * @brief Read the published mechanism snapshot for one online CPU.
 * @param[in] cpu Logical CPU index.
 * @return Its readback, captured before online publication.
 * @since 0.3.0
 * @ingroup kernel_arch
 */
[[nodiscard]] const CpuMechanisms& Mechanisms(unsigned int cpu);

/**
 * @brief Wake other online processors after runnable work is published.
 * @since 0.3.0
 * @ingroup kernel_arch
 */
void NotifyRunnable();

/**
 * @brief         Makes every other online processor drop its stale translations.
 * @note          Call it after this processor rewrote or removed page
 *                table entries another processor may still have cached,
 *                and before giving any removed frame back. The call
 *                waits for the other processors to acknowledge, so it
 *                must run outside every spin lock those processors wait
 *                on: they acknowledge from an interrupt handler, which
 *                never runs while they spin with interrupts masked.
 * @since         0.9.1
 * @ingroup       kernel_arch
 */
void FlushRemoteTlbs();

/**
 * @brief         The receiving half of a translation flush.
 * @note          Runs from the interrupt gate: it reloads the root, which
 *                drops every non-global translation this processor held,
 *                and then publishes the generation it acted on.
 * @since         0.9.1
 * @ingroup       kernel_arch
 */
void HandleTlbFlushInterrupt();

/**
 * @brief Publish the initialized scheduler to secondary idle loops.
 * @since 0.3.0
 * @ingroup kernel_arch
 */
void EnableSecondaryDispatch();

}

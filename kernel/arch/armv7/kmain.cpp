/**
 * @file    kmain.cpp
 * @brief   The armv7 bring-up entry: say hello, show the timer, wait.
 *
 * @author  Charliechen114514
 * @date    2026-11-12
 * @version 0.2
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#include "kernel/arch/armv7/cow_repair.hpp"
#include "kernel/arch/armv7/fdt.hpp"
#include "kernel/arch/armv7/firmware.hpp"
#include "kernel/arch/armv7/gic.hpp"
#include "kernel/arch/armv7/instructions.hpp"
#include "kernel/arch/armv7/lcdif.hpp"
#include "kernel/arch/armv7/per_cpu.hpp"
#if defined(CINUX_ARM_SELFTEST)
#include "kernel/arch/armv7/selftest/selfcheck.hpp"
#endif
#include "kernel/arch/armv7/timer.hpp"
#include "kernel/arch/armv7/uart.hpp"
#include "kernel/arch/armv7/user_fs.hpp"
#include "kernel/arch/cpuid.hpp"
#include "kernel/arch/page.hpp"
#include "kernel/arch/page_walk.hpp"
#include "kernel/boot/boot_info.hpp"
#include "kernel/boot/print.hpp"
#include "kernel/console/console.hpp"
#include "kernel/drivers/usb/ehci.hpp"
#include "kernel/drivers/usb/hcd.hpp"
#include "kernel/drivers/usb/usb_keyboard.hpp"
#include "kernel/drivers/usdhc/usdhc.hpp"
#include "kernel/init/init_thread.hpp"
#include "kernel/lib/runtime/lifetime.hpp"
#include "kernel/mm/heap_runtime.hpp"
#include "kernel/mm/layout.hpp"
#include "kernel/mm/pmm.hpp"
#include "kernel/mm/vmm.hpp"
#include "kernel/proc/fault_resolve.hpp"
#include "kernel/proc/sched_class.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/time/tick_config.hpp"

extern "C" unsigned long c_seat_irq_door;

namespace {

/// The boot core's scratch block. The self-check image swaps in its own
/// during the probe; a production boot keeps this one for good.
cinux::arch::per_cpu::PerCpu g_boot_per_cpu{};

/// The full-boot lane: the card's world is adopted by the file world,
/// the fault resolver is the shared one, and the kernel_init ladder --
/// console pump, net pump, /sbin/init with respawn -- runs exactly the
/// way it runs on x86. This frame becomes the scheduler's idle loop.
void run_init_lane() {
    // The station ladder's verdict ears -- per-repair pages and the
    // tick heartbeat -- close here: a real boot forks hundreds of
    // repairs every second and would drown its own console.
    cinux::mm::cow::SetTraceRepairs(false);
    cinux::armv7::SetTickTrace(false);
    // The very same ladder kernel.cpp runs on x86: classes, the
    // kernel switch sink, preemption, then the init thread.
    cinux::proc::Scheduler::self().install_class(cinux::proc::DefaultFifoClass());
    cinux::proc::Scheduler::self().install_class(cinux::proc::PriorityClass());
    cinux::proc::InstallKernelSwitchSink();
    cinux::proc::Scheduler::self().set_preemption(true);
    cinux::armv7::userfs::init();
    cinux::proc::InstallFaultResolver();
    asm volatile("cpsie if" ::: "memory");
    // The seated world's IRQ door: from here on user tasks run and park
    // mid-frame, so their interrupt frames need the task-owned path the
    // station episodes raise around themselves. This world never
    // lowers it again - it stays seated for good.
    c_seat_irq_door = 1;
    cinux::armv7::UartWrite("[armv7] init lane: irqs on, init thread starts\n");
    cinux::init::StartInitThread();
    for (;;) {
        cinux::proc::Scheduler::self().run_until_done();
        cinux::arch::CpuIdle();
    }
}

}  // namespace

extern "C" [[noreturn]] void kmain() {
    cinux::armv7::UartInit();
    // The per-CPU block is bring-up, not a probe: the scheduler, the
    // spin ledger and the task switch all read it through TPIDRPRW.
    cinux::arch::per_cpu::Install(&g_boot_per_cpu);
    cinux::boot::BootInfo console_seat{};
    cinux::console::InitConsole(console_seat);
    cinux::armv7::UartWrite("\nCinux armv7: alive on i.MX6ULL\n");

    cinux::print::Println("[armv7] page %lu bytes, timer: freq %u Hz, counter 0x%llX",
                          cinux::arch::page::kSize, cinux::armv7::TimerFrequency(),
                          cinux::armv7::TimerCounter());

    static_assert(cinux::arch::page::kLeafLevel == cinux::arch::page::WalkLevel::kL2,
                  "the bring-up image walks two levels");
    static_assert(cinux::arch::page::EntriesAt(cinux::arch::page::WalkLevel::kL1) == 4096,
                  "level 1 holds 4096 entries");
    static_assert(cinux::mm::kUserMmapTop < cinux::mm::kUserStackBottom,
                  "the user seats keep their order on a 32-bit address space");

    extern int _vectors[];
    asm volatile("mcr p15, 0, %0, c12, c0, 0" : : "r"(_vectors));  // VBAR
    asm volatile("isb");
    cinux::armv7::GicInit();
    // The receive line goes live here, not after the guest: a desk run
    // never returns from its guest, so anything past it would leave the
    // keyboard on the heartbeat's poll. IRQs stay masked until a user
    // world raises them, so an early byte waits in the FIFO as before.
    cinux::armv7::UartEnableRxInterrupt();
    cinux::armv7::GicEnableInterrupt(cinux::armv7::kUart1InterruptId);
    cinux::armv7::TimerArmAfter(cinux::armv7::TimerFrequency() / cinux::time::kTickHz.value);
    cinux::armv7::TimerEnable();
    {
        constexpr unsigned long kDtbAddress = 0x81000000UL;
        cinux::arch::firmware::SetDtb(kDtbAddress);
        cinux::armv7::MemoryRange range{};
        if (!cinux::armv7::ReadMemoryRange(kDtbAddress, range)) {
            cinux::armv7::UartWrite("[armv7] dtb missing or unreadable\n");
        } else {
            cinux::print::Println("[armv7] dtb memory 0x%llX + 0x%llX", range.base, range.size);

            // The firmware face: the same name the x86 lane reads from
            // fw_cfg answers from the tree this port booted with.
            char environment[64];
            if (cinux::arch::firmware::ReadString("opt/cinux/init-env", environment)) {
                cinux::armv7::UartWrite("[armv7] firmware init-env ");
                cinux::armv7::UartWrite(environment);
                cinux::armv7::UartWrite("\n");
            } else {
                cinux::armv7::UartWrite("[armv7] firmware init-env missing\n");
            }

            cinux::boot::BootInfo info{};
            info.magic       = cinux::boot::kBootInfoMagic;
            info.version     = cinux::boot::kBootInfoVersion;
            info.struct_size = sizeof(cinux::boot::BootInfo);
            info.e820_count  = 1;
            info.e820[0]     = cinux::boot::E820Entry{.base = range.base,
                                                      .length = range.size,
                                                      .type   = cinux::boot::kE820Usable};
            // The kernel image ends at the last bank stack: the abort-mode
            // stack sits after the fiq stack, and everything above must stay
            // reserved or the PMM hands those frames to the kernel heap.
            extern unsigned char __abt_stack_top[];
            info.kernel_paddr    = 0x80000000UL;
            info.kernel_mem_size = reinterpret_cast<unsigned long>(__abt_stack_top) - 0x80000000UL;
            info.kernel_file_size = info.kernel_mem_size;
            info.kernel_entry     = 0x80000000UL;
            if (cinux::mm::Pmm::self().init(info)) {
                cinux::mm::BringUpAddressSpace(info);
                cinux::armv7::UartWrite("[armv7] mmu on\n");
#if defined(CINUX_ARM_SELFTEST)
                cinux::armv7::UartWrite(cinux::armv7::TwoLevelDemo()
                                            ? "[armv7] two-level page ok\n"
                                            : "[armv7] two-level page FAILED\n");
#endif
                cinux::print::Println("[armv7] pmm free pages %lu",
                                      cinux::mm::Pmm::self().free_page_count());
#if defined(CINUX_ARM_SELFTEST)
                cinux::armv7::UartWrite(cinux::armv7::RunPmmSelfCheck()
                                            ? "[armv7] selfcheck pmm ok\n"
                                            : "[armv7] selfcheck pmm FAILED\n");
#endif
                cinux::print::Println("[armv7] console up, %u pages managed",
                                      cinux::mm::Pmm::self().managed_page_count());
#if defined(CINUX_ARM_SELFTEST)
                cinux::print::Println(cinux::armv7::RunStaticInitSelfCheck()
                                          ? "[armv7] selfcheck static init ok"
                                          : "[armv7] selfcheck static init FAILED");
                cinux::print::Println(cinux::armv7::RunHeapSelfCheck()
                                          ? "[armv7] selfcheck heap ok"
                                          : "[armv7] selfcheck heap FAILED");
#endif
                if (cinux::mm::BringUpHeap()) {
                    cinux::runtime::RunConstructors();
#if defined(CINUX_ARM_SELFTEST)
                    auto* const probe = new unsigned long(0x114514UL);
                    cinux::print::Println("[armv7] paged heap live, probe %X", *probe);
                    delete probe;
                    cinux::print::Println(cinux::armv7::RunStdlibSelfCheck()
                                              ? "[armv7] selfcheck standard library ok"
                                              : "[armv7] selfcheck standard library FAILED");
                    cinux::print::Println(cinux::armv7::RunMapSelfCheck()
                                              ? "[armv7] mapped page ok"
                                              : "[armv7] mapped page FAILED");
                    cinux::print::Println(cinux::armv7::RunContextSelfCheck()
                                              ? "[armv7] context switch ok"
                                              : "[armv7] context switch FAILED");
                    cinux::print::Println(cinux::armv7::RunSignalFrameSelfCheck()
                                              ? "[armv7] signal frame roundtrip ok"
                                              : "[armv7] signal frame roundtrip FAILED");
                    cinux::print::Println(cinux::armv7::RunPerCpuSelfCheck()
                                              ? "[armv7] per-cpu ok"
                                              : "[armv7] per-cpu FAILED");
#endif
                    {
                        // The identity probe exercises the port's MIDR
                        // decode on real hardware; QEMU's Cortex-A7
                        // answers implementer 0x41, part 0xC07.
                        const auto kIdentity = cinux::arch::ReadCpuIdentity(0);
                        cinux::print::Println("[armv7] cpu id %s %X",
                                              kIdentity.vendor[0] != '\0' ? kIdentity.vendor
                                                                          : "unknown",
                                              kIdentity.model);
                    }
#if defined(CINUX_ARM_SELFTEST)
                    cinux::print::Println(cinux::armv7::RunCowSelfCheck()
                                              ? "[armv7] cow ledger ok"
                                              : "[armv7] cow ledger FAILED");
                    cinux::print::Println(cinux::armv7::RunSpaceSelfCheck()
                                              ? "[armv7] space teardown ok"
                                              : "[armv7] space teardown FAILED");
                    cinux::print::Println(cinux::armv7::RunSharedSpaceSelfCheck()
                                              ? "[armv7] shared frame ok"
                                              : "[armv7] shared frame FAILED");
                    cinux::print::Println(cinux::armv7::RunSchedulerSelfCheck()
                                              ? "[armv7] sched roundtrip ok"
                                              : "[armv7] sched roundtrip FAILED");
#endif
                    {
                        const unsigned long kFrame = cinux::armv7::lcdif::InitFramebuffer();
                        cinux::print::Println("[armv7] lcdif 640x480 fb %X",
                                              kFrame != 0 ? kFrame : 0);
                    }
                    // Each chipidea block owns its schedules and seats. Reusing
                    // one host here discarded the first bus when the second
                    // block was initialized.
                    static constinit cinux::driver::usb::EhciHost usb_hosts[2]{};
                    constexpr unsigned long kUsbBases[] = {0x02184000UL, 0x02184200UL};
                    for (unsigned int index = 0; index < 2; ++index) {
                        auto&               host  = usb_hosts[index];
                        const unsigned long kBase = kUsbBases[index];
                        if (host.init(kBase)) {
                            for (unsigned int port = 1; port <= host.max_ports() && port <= 15;
                                 ++port) {
                                cinux::print::Println(
                                    "[armv7] ehci %X rev %X ports %u, port %u %s", kBase,
                                    host.revision(), host.max_ports(), port,
                                    host.port_connected(port) ? "attached" : "quiet");
                            }
                        }
                    }
                    cinux::print::Println(!cinux::driver::usb::Hosts().empty()
                                              ? "[armv7] ehci host running"
                                              : "[armv7] ehci absent");
#if defined(CINUX_ARM_SELFTEST)
                    for (auto& host : usb_hosts) {
                        if (!host.present()) {
                            continue;
                        }
                        for (unsigned int port = 1; port <= host.max_ports(); ++port) {
                            if (host.port_taken(port) || !host.port_connected(port)) {
                                continue;
                            }
                            void* seat = host.address(port);
                            if (seat == nullptr) {
                                cinux::print::Println("[armv7] ehci seat refused %u",
                                                      host.last_fail());
                                break;
                            }
                            unsigned char descriptor[18] = {};
                            if (host.control_read(seat, 0x0100, descriptor, sizeof(descriptor))) {
                                const unsigned int kVendor =
                                    descriptor[8] | (descriptor[9] << 8U);
                                const unsigned int kProduct =
                                    descriptor[10] | (descriptor[11] << 8U);
                                cinux::print::Println("[armv7] ehci device %04X:%04X seated",
                                                       kVendor, kProduct);
                            } else {
                                cinux::print::Println("[armv7] ehci descriptor read FAILED");
                            }
                            // The street below re-seats this port through
                            // the neutral walk, so hand the seat back.
                            host.detach(seat);
                        }
                    }
#endif
                    // The whole neutral walk — enumerate, configure,
                    // arm — lives in the class driver now; this lane
                    // only asks for its seat and keeps the verdict.
                    cinux::print::Println(cinux::driver::UsbKeyboard::self().init()
                                              ? "[armv7] ehci keyboard street ok"
                                              : "[armv7] ehci keyboard street FAILED");
                    if (!cinux::driver::UsdhcHost::self().init(0x02190000UL)) {
                        cinux::print::Println("[armv7] usdhc init FAILED %u",
                                              cinux::driver::UsdhcHost::self().last_fail());
                    }
#if defined(CINUX_ARM_SELFTEST)
                    else {
                        cinux::armv7::CheckStorage();
                    }
                    cinux::print::Println(cinux::armv7::RunForkSelfCheck()
                                              ? "[armv7] fork clone ok"
                                              : "[armv7] fork clone FAILED");
                    cinux::print::Println(cinux::armv7::RunTaskSelfCheck()
                                              ? "[armv7] two tasks ok"
                                              : "[armv7] two tasks FAILED");
#endif
                    // The full-boot door: when the firmware words say
                    // so, the station is skipped and the very same
                    // kernel_init ladder x86 runs takes over -- pid 1
                    // from /sbin/init on the card, respawn and all.
                    {
                        char init_lane[8]{};
                        if (cinux::arch::firmware::ReadString("opt/cinux/init-lane",
                                                               init_lane)) {
                            cinux::print::Println(
                                "[armv7] init lane: kernel_init takes over");
                            run_init_lane();
                        }
                    }
#if defined(CINUX_ARM_SELFTEST)
                    // The bring-up task world is gone: the seated
                    // scheduler world is the one user-mode round trip.
                    const bool kSeatOk = cinux::armv7::RunSchedulerUserSelfCheck();
                    cinux::print::Println(kSeatOk ? "[armv7] sched user seat ok"
                                                  : "[armv7] sched user seat FAILED");
                    cinux::print::Println(kSeatOk ? "[armv7] user mode round trip ok"
                                                  : "[armv7] user mode round trip FAILED");
                    asm volatile("cpsie if" ::: "memory");
                    cinux::armv7::UartWrite("[armv7] irq on, timer armed\n");
                    const unsigned long long kWait =
                        static_cast<unsigned long long>(cinux::armv7::TimerFrequency()) / 5U;
                    const unsigned long long kStart = cinux::armv7::TimerCounter();
                    while (cinux::armv7::TimerCounter() - kStart < kWait) {
                        cinux::arch::CpuIdle();
                    }
                    cinux::armv7::UartWrite("[armv7] kernel fault probe\n");
                    // Deliberately unmapped: the abort reporter should name it.
                    *reinterpret_cast<volatile unsigned long*>(0x51000000UL) = 0xDEADUL;
#endif
                } else {
                    cinux::print::Println("[armv7] paged heap FAILED");
                }
            } else {
                cinux::armv7::UartWrite("[armv7] pmm refused init\n");
            }
        }
    }
    // The USB street drains on read through the class driver's poll
    // hook, the same face the x86 lane owns; nothing needs polling here.
    for (;;) {
        cinux::arch::CpuIdle();
    }
}

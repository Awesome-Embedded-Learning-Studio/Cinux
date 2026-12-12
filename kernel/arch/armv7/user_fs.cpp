/**
 * @file    user_fs.cpp
 * @brief   Wiring the armv7 user world onto the shared fs stack.
 *
 * The card's ext2 volume is the one file world, and the UART console
 * appears as a character-device face so descriptors 0-2 can live in the
 * same FileTable as everything else.
 *
 * @author  Charliechen114514
 * @date    2026-11-12
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_arch
 * @copyright Copyright (c) 2026
 */

#include "kernel/arch/armv7/user_fs.hpp"

#include "cinux/assert.hpp"
#include "kernel/arch/armv7/lcdif.hpp"
#include "kernel/arch/root_port.hpp"
#include "kernel/boot/boot_info.hpp"
#include "kernel/boot/print.hpp"
#include "kernel/drivers/framebuffer/framebuffer.hpp"
#include "kernel/drivers/usb/usb_keyboard.hpp"
#include "kernel/drivers/usdhc/usdhc.hpp"
#include "kernel/fs/file_world.hpp"
#include "kernel/fs/kernel_vfs.hpp"

namespace cinux::armv7::userfs {

void init() {
    static bool seeded = false;
    if (seeded) {
        return;
    }
    seeded = true;

    // The screen joins the fs: the LCDIF's frame, adopted by the
    // neutral Framebuffer singleton, seats fb0 inside a real devfs.
    const unsigned long kFrame = lcdif::InitFramebuffer();
    if (kFrame == 0) {
        return;
    }
    const boot::FramebufferInfo kInfo{
        .physical    = kFrame,
        .pitch       = static_cast<std::uint32_t>(lcdif::kWidth * 4),
        .width       = static_cast<std::uint32_t>(lcdif::kWidth),
        .height      = static_cast<std::uint32_t>(lcdif::kHeight),
        .bpp         = 32,
        .red_size    = 8,
        .red_shift   = 16,
        .green_size  = 8,
        .green_shift = 8,
        .blue_size   = 8,
        .blue_shift  = 0,
    };
    base::safety::Check(driver::Framebuffer::self().init(kInfo),
                        "framebuffer refused the LCDIF geometry");

    // MakeRootPort owns partition selection. Only the test image probes raw sectors.
    if (driver::UsdhcHost::self().block_count() == 0) {
        return;
    }
    unsigned long long (*wall_clock)() = nullptr;
    driver::BlockPort* const kRootPort = arch::MakeRootPort(&wall_clock);
    fs::FileWorld::self().init(*kRootPort, wall_clock);
    const auto kWorldShell = fs::kernel_vfs().resolve("/bin/sh");
    const bool kShellFound =
        kWorldShell.ok() &&
        kWorldShell.value().ops->lookup(kWorldShell.value().self, kWorldShell.value().rest).ok();
    print::Println(kShellFound ? "[armv7] file world seated from the card, sh answers through it"
                               : "[armv7] file world seating FAILED");
    if (driver::SeatUsbKeyboard()) {
        print::Println("[armv7] dev usbkbd seated");
    }
}

}  // namespace cinux::armv7::userfs

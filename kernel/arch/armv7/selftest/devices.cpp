#include <fstream>
#include <string_view>

#include "cinux/assert.hpp"
#include "kernel/arch/abi.hpp"
#include "kernel/arch/armv7/selftest/selfcheck.hpp"
#include "kernel/arch/armv7/uart_input.hpp"
#include "kernel/boot/print.hpp"
#include "kernel/drivers/block/mbr_window.hpp"
#include "kernel/drivers/framebuffer/framebuffer.hpp"
#include "kernel/drivers/input/event_stream.hpp"
#include "kernel/drivers/input/input_config.hpp"
#include "kernel/drivers/usdhc/usdhc.hpp"
#include "kernel/fs/devfs/devfs.hpp"
#include "kernel/fs/file_world.hpp"
#include "kernel/fs/vfs.hpp"

namespace cinux::armv7 {

void CheckStorage() {
    auto&                card = driver::UsdhcHost::self();
    static unsigned char mbr[512]{};
    if (!card.read_blocks(driver::Lba{0}, driver::BlockSpan{1}, mbr)) {
        print::Println("[armv7] usdhc read FAILED %u", card.last_fail());
        return;
    }
    print::Println(mbr[510] == 0x55 && mbr[511] == 0xAA
                       ? "[armv7] usdhc card %llu sectors mbr 55AA"
                       : "[armv7] usdhc card %llu sectors mbr missing",
                   card.block_count());

    // This image runs against a disposable SD snapshot, never the production volume.
    static unsigned char stamp[512]{};
    static unsigned char echo[512]{};
    for (unsigned i = 0; i < sizeof(stamp); ++i) {
        stamp[i] = static_cast<unsigned char>(0xC0 ^ i);
    }
    bool ok = card.write_blocks(driver::Lba{2}, driver::BlockSpan{1}, stamp) &&
              card.read_blocks(driver::Lba{2}, driver::BlockSpan{1}, echo);
    for (unsigned i = 0; ok && i < sizeof(echo); ++i) {
        ok = echo[i] == stamp[i];
    }
    print::Println(ok ? "[armv7] usdhc write readback ok" : "[armv7] usdhc write readback FAILED");

    static driver::MbrWindow partition;
    if (!partition.adopt(card)) {
        print::Println("[armv7] dev mmcblk0 read FAILED");
        return;
    }
    print::Println("[armv7] dev mmcblk0 %llu sectors mbr 55AA", card.block_count());
    if (partition.port()->read_blocks(driver::Lba{0}, driver::BlockSpan{1}, echo)) {
        print::Println("[armv7] mmcblk0 p1 at %lu", static_cast<unsigned long>(partition.base()));
    } else {
        print::Println("[armv7] mmcblk0 p1 missing");
    }
}

void CheckFileWorld() {
    fs::Vfs&                   kWorld = fs::FileWorld::self().vfs();
    fs::DevFs&                 kDev   = fs::FileWorld::self().devices();
    // Exercise the same standard filebuf on the card and a generated file.
    {
        std::ifstream motd("/etc/motd");
        char          bytes[256];
        unsigned long length = 0;
        while (motd) {
            motd.read(bytes, sizeof(bytes));
            length += static_cast<unsigned long>(motd.gcount());
        }
        base::safety::Check(motd.eof() && length != 0, "ext2 motd read failed");
        motd.clear();
        motd.close();
        base::safety::Check(!motd.fail(), "ext2 motd I/O error");
        print::Println("[armv7] ext2 mounted, motd is %lu bytes", length);
    }
    {
        std::ifstream cpu("/proc/cpuinfo");
        char          record[96];
        cpu.read(record, sizeof(record));
        const std::string_view text(record, static_cast<std::size_t>(cpu.gcount()));
        base::safety::Check(text.contains("ARM"), "proc cpuinfo lacks the vendor line");
        print::Println("[armv7] proc cpuinfo %u bytes", static_cast<unsigned>(text.size()));
    }
    const auto kFbView = kWorld.resolve("/dev/fb0");
    base::safety::Check(kFbView.ok(), "dev fb0 resolve failed");
    print::Println("[armv7] dev fb0 %ux%u", driver::Framebuffer::self().width(),
                   driver::Framebuffer::self().height());
    // ptmx answers through the very vfs the syscalls use.
    const auto kPtmxView = kWorld.resolve("/dev/ptmx");
    base::safety::Check(kPtmxView.ok(), "dev ptmx resolve failed");
    print::Println("[armv7] dev ptmx seated");

    // The probe plants one key report and reads it back through
    // the very vfs.
    armv7::UartKeyboardEvents().publish(driver::kEvKey, 30U, 1);
    armv7::UartKeyboardEvents().publish(driver::kEvKey, 30U, 0);
    armv7::UartKeyboardEvents().publish_report();
    const auto kEventNode = kDev.lookup("event0");
    base::safety::Check(kEventNode.ok(), "dev event0 lookup failed");
    const auto kOpened = kDev.adopt_open(kEventNode.value(), "event0");
    base::safety::Check(kOpened.ok(), "dev event0 open failed");
    // Three records in this ABI's shape: the key press, the
    // release, and the report word that closes the frame.
    constexpr arch::abi::InputEventLayout kEventLayout = arch::abi::kInputEventLayout;
    unsigned char                         raw[3 * kEventLayout.bytes] = {};
    const auto                            kChunk = kDev.read(kOpened.value(), 0, raw, sizeof(raw));
    kDev.release(kOpened.value());
    base::safety::Check(kChunk.ok() && kChunk.value() == sizeof(raw), "dev event0 read failed");
    print::Println("[armv7] dev event0 %u bytes", static_cast<unsigned>(kChunk.value()));
}

}  // namespace cinux::armv7

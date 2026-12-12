#include "cinux/assert.hpp"
#include "cinux/own.hpp"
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
    const auto                 kMotd  = kWorld.resolve("/etc/motd");
    base::Own<unsigned char[]> kMotdBytes;
    unsigned long              kMotdSize = 0;
    const bool kMotdRead = kMotd.ok() &&
                           fs::ReadWholeFile(kMotd.value(), kMotdBytes, kMotdSize).ok() &&
                           kMotdSize != 0;
    print::Println(kMotdRead ? "[armv7] ext2 mounted, motd is %lu bytes"
                             : "[armv7] ext2 mounted, motd read FAILED",
                   kMotdSize);
    // Read-back probe: /proc/cpuinfo must answer through
    // the very vfs the syscalls use, and the first record
    // carries the port's vendor.
    const auto kView = kWorld.resolve("/proc/cpuinfo");
    base::safety::Check(kView.ok(), "proc cpuinfo resolve failed");
    const auto kNode = kView.value().ops->lookup(kView.value().self, kView.value().rest);
    base::safety::Check(kNode.ok(), "proc cpuinfo lookup failed");
    char       record[96]{};
    const auto kProcRead =
        kView.value().ops->read(kView.value().self, kNode.value(), 0, record, sizeof(record));
    kView.value().ops->release(kView.value().self, kNode.value());
    base::safety::Check(kProcRead.ok() && kProcRead.value() != 0, "proc cpuinfo read failed");
    const unsigned long kBytes     = kProcRead.value();
    bool                saw_vendor = false;
    for (unsigned long index = 0; index + 4 < kBytes; ++index) {
        if (record[index] == 'A' && record[index + 1] == 'R' && record[index + 2] == 'M') {
            saw_vendor = true;
            break;
        }
    }
    base::safety::Check(saw_vendor, "proc cpuinfo lacks the vendor line");
    print::Println("[armv7] proc cpuinfo %u bytes", kBytes);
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

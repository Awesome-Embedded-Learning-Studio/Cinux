/**
 * @file    file_world.hpp
 * @brief   The kernel's one file-system world: a mount table, an ext2 root.
 *
 * Both ports supply a boot-lifetime block port. The shared world owns
 * the root mount, the device tree and the process view.
 *
 * @author  Charliechen114514
 * @date    2026-10-11
 * @version 0.3
 * @since   0.1.0
 * @ingroup kernel_fs
 * @copyright Copyright (c) 2026
 */

#pragma once

#include <string_view>

#include "cinux/result.hpp"
#include "cinux/singleton.hpp"
#include "kernel/fs/block_volume.hpp"
#include "kernel/fs/devfs/devfs.hpp"
#include "kernel/fs/procfs/procfs.hpp"
#include "kernel/fs/vfs.hpp"

namespace cinux::fs {

struct FileTable;

/**
 * @brief   The one mount table and its disk-backed root, kernel-wide.
 * @note    Constant-initialized shell after Pmm and Tick: the mount
 *          table rides inside, while the queue and the volume —
 *          objects that own state and therefore want the heap — are
 *          planted by init() once block devices are up, and live for
 *          the rest of the boot.
 * @since   0.1.0
 * @ingroup kernel_fs
 */
class FileWorld : public cinux::base::Singleton<FileWorld> {
    friend class cinux::base::Singleton<FileWorld>;

public:
    /**
     * @brief   Plants the queue and volume, mounts ext2 at the root and
     *          the device table at /dev.
     *
     * @note    Runs exactly once, from inside the kernel_init task:
     *          every block ask sleeps on the queue, so the caller must
     *          already be schedulable. A volume refusing to mount is
     *          a build or wiring bug and dies loudly. DevFs carries no
     *          I/O of its own, so it rides as a plain member and its
     *          seat at /dev costs no queue.
     * @since   0.1.0
     * @ingroup kernel_fs
     */
    void init(driver::BlockPort& root_port, unsigned long long (*wall_clock)() = nullptr);

    /**
     * @brief         True once the root and both pseudo-filesystems are mounted.
     * @note          The init thread asks before mounting its own root:
     * a bring-up lane that already seated the card needs no second
     * mount through the door.
     * @since         0.8.0
     * @ingroup       kernel_fs
     */
    [[nodiscard]] bool seated() const { return seated_; }

    /// The device tree init() grew: the arch hook seats into it, and a
    /// lane that wants its own leaves can reach the same tree.
    [[nodiscard]] DevFs& devices();

    /**
     * @brief   Hands out the mount table this world owns.
     * @return  The one Vfs the kernel booted with.
     * @note    The kernel_vfs() face backs onto this; read-only wiring
     *          that only resolves paths should prefer that face.
     * @since   0.1.0
     * @ingroup kernel_fs
     */
    [[nodiscard]] Vfs& vfs();

    /**
     * @brief         Seats a table's standard streams on the console.
     *
     * @param[in,out] table   The table receiving seats zero through two.
     * @return        Success, or the resolve, lookup or seating errors.
     * @note          One console open, shared by all three seats, read-
     *                write from birth — the shape a shell expects to
     *                inherit, and the shape that makes the descriptor
     *                numbers' fixed meanings real: closing seat zero
     *                really closes it, and the next open may take it.
     * @since         0.5.0
     * @ingroup       kernel_fs
     */
    [[nodiscard]] base::Result<void> seat_console_streams(FileTable& table);

private:
    FileWorld() = default;

    Vfs         vfs_;
    BlockVolume root_{};
    bool        seated_ = false;
    DevFs       devfs_;
    ProcFs      procfs_;
};

}  // namespace cinux::fs

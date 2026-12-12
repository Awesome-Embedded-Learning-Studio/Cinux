/** @file permissions.hpp
 * @brief Unix discretionary access checks shared by mutable filesystems.
 * @ingroup kernel_fs
 */
#pragma once
#include <cstdint>
namespace cinux::fs {
/// Snapshot of the IDs and supplementary groups used for one permission check.
struct Credentials {
    std::uint32_t        uid = 0, gid = 0;
    const std::uint32_t* groups      = nullptr;
    unsigned             group_count = 0;
    [[nodiscard]] bool   in_group(std::uint32_t wanted) const;
};
/// mask uses the Unix R_OK/W_OK/X_OK bit values. UID zero bypasses DAC,
/// but may execute an ordinary file only when some execute bit is set.
[[nodiscard]] bool Allows(std::uint32_t mode, std::uint32_t owner, std::uint32_t group,
                          const Credentials& credentials, unsigned mask);
/// Sticky directories allow removal only to root, their owner, or the entry owner.
[[nodiscard]] bool MayRemove(std::uint32_t parent_mode, std::uint32_t parent_owner,
                             std::uint32_t entry_owner, const Credentials& credentials);
}  // namespace cinux::fs

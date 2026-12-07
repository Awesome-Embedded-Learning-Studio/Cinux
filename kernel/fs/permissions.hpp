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
    bool                 in_group(std::uint32_t wanted) const {
        if (gid == wanted) {
            return true;
        }
        for (unsigned n = 0; n < group_count; ++n) {
            if (groups[n] == wanted) {
                return true;
            }
        }
        return false;
    }
};
/// mask uses the Unix R_OK/W_OK/X_OK bit values. UID zero bypasses DAC,
/// but may execute an ordinary file only when some execute bit is set.
inline bool Allows(std::uint32_t mode, std::uint32_t owner, std::uint32_t group,
                   const Credentials& credentials, unsigned mask) {
    if ((mask & ~7U) != 0) {
        return false;
    }
    if (credentials.uid == 0) {
        return (mask & 1U) == 0 || (mode & 0170000U) == 0040000U || (mode & 0111U) != 0;
    }
    const unsigned shift = credentials.uid == owner ? 6 : credentials.in_group(group) ? 3 : 0;
    return (((mode >> shift) & 7U) & mask) == mask;
}
/// Sticky directories allow removal only to root, their owner, or the entry owner.
inline bool MayRemove(std::uint32_t parent_mode, std::uint32_t parent_owner,
                      std::uint32_t entry_owner, const Credentials& credentials) {
    return (parent_mode & 01000U) == 0 || credentials.uid == 0 || credentials.uid == parent_owner ||
           credentials.uid == entry_owner;
}
}

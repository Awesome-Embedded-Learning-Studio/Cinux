#include "kernel/fs/permissions.hpp"

namespace cinux::fs {

bool Credentials::in_group(std::uint32_t wanted) const {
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

bool Allows(std::uint32_t mode, std::uint32_t owner, std::uint32_t group,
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

bool MayRemove(std::uint32_t parent_mode, std::uint32_t parent_owner, std::uint32_t entry_owner,
               const Credentials& credentials) {
    return (parent_mode & 01000U) == 0 || credentials.uid == 0 || credentials.uid == parent_owner ||
           credentials.uid == entry_owner;
}

}  // namespace cinux::fs

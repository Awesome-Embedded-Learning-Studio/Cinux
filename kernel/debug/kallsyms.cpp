#include "kernel/debug/kallsyms.hpp"

#include <algorithm>

namespace cinux::debug {

namespace {

const KallsymEntry* g_table      = nullptr;
unsigned long long  g_table_size = 0;

}  // namespace

void KallsymsInstall(const KallsymEntry* table, unsigned long long count) {
    g_table      = table;
    g_table_size = count;
}

void KallsymsInstallBuiltIn() {
    if (&kBuiltInKallsyms == nullptr || kBuiltInKallsymsCount == 0) {
        return;
    }
    KallsymsInstall(kBuiltInKallsyms, kBuiltInKallsymsCount);
}

bool KallsymsTableReady() {
    return g_table != nullptr && g_table_size != 0;
}

const char* KallsymsLookup(unsigned long long addr, unsigned long long& symbol_offset) {
    if (!KallsymsTableReady() || addr < g_table[0].addr) {
        return nullptr;
    }
    const auto* const kPast =
        std::ranges::upper_bound(g_table, g_table + g_table_size, addr, {}, &KallsymEntry::addr);
    const auto& hit = *(kPast - 1);
    symbol_offset   = addr - hit.addr;
    return hit.name;
}

}  // namespace cinux::debug

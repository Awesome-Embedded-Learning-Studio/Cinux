#include "kernel/drivers/usb/hcd.hpp"

#include <iterator>

namespace cinux::driver::usb {
namespace {
HostDriver* g_hosts[4]{};
unsigned    g_count = 0;
}  // namespace

std::span<HostDriver* const> Hosts() {
    return {g_hosts, g_count};
}

void RegisterHost(HostDriver& host) {
    for (auto* seated : Hosts()) {
        if (seated == &host) {
            return;
        }
    }
    if (g_count < std::size(g_hosts)) {
        g_hosts[g_count++] = &host;
    }
}

}  // namespace cinux::driver::usb

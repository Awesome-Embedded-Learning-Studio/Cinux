#include "kernel/net/ifaces.hpp"

#include <algorithm>
#include <cstdint>
#include <string_view>

#include "kernel/net/net_config.hpp"

namespace cinux::net {

namespace {

constexpr char kLoopbackName[] = "lo";
constexpr char kWireName[] = "eth0";
WireFactsSource g_wire_facts = nullptr;

/// The loopback's mask: the top byte alone, its network's own shape.
constexpr std::uint32_t kLoopbackMask = 0xFF000000;

/// The loopback answers no hardware size limit of its own.
constexpr std::uint32_t kLoopbackMtu = 65536;

static_assert(sizeof(kLoopbackName) <= kIfNameMax && sizeof(kWireName) <= kIfNameMax);

}  // namespace

void SetWireFactsSource(WireFactsSource source) {
    g_wire_facts = source;
}

bool ReadInterfaceFacts(const char* name, InterfaceFacts& into) {
    if (name == nullptr) {
        return false;
    }
    const std::string_view kRequested(name);
    if (kRequested == kLoopbackName) {
        into               = InterfaceFacts{};
        into.address       = kLoopbackAddress;
        into.netmask       = kLoopbackMask;
        into.broadcast     = kLoopbackAddress;
        into.hardware_type = kHardwareLoopback;
        into.mtu           = kLoopbackMtu;
        return true;
    }
    if (kRequested == kWireName) {
        into = InterfaceFacts{};
        return g_wire_facts != nullptr && g_wire_facts(into);
    }
    return false;
}

bool NameInterfaceAt(unsigned long ordinal, char* out) {
    if (out == nullptr) {
        return false;
    }
    if (ordinal == 0) {
        std::ranges::copy(kLoopbackName, out);
        return true;
    }
    if (ordinal == 1 && g_wire_facts != nullptr) {
        std::ranges::copy(kWireName, out);
        return true;
    }
    return false;
}

}  // namespace cinux::net

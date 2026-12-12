#include "kernel/net/ifaces.hpp"

#include <stddef.h>
#include <stdint.h>

#include "kernel/drivers/net/net_device.hpp"
#include "kernel/net/net_config.hpp"

namespace cinux::net {

namespace {

constexpr char kLoopbackName[] = "lo";
constexpr char kWireName[] = "eth0";
WireFactsSource g_wire_facts = nullptr;

/// The loopback's mask: the top byte alone, its network's own shape.
constexpr uint32_t kLoopbackMask = 0xFF000000;

/// The loopback answers no hardware size limit of its own.
constexpr uint32_t kLoopbackMtu = 65536;

template <unsigned long Size>
bool matches(const char* input, const char (&name)[Size]) {
    for (unsigned long i = 0; i < Size; ++i) {
        if (input[i] != name[i]) {
            return false;
        }
    }
    return true;
}

void copy_name(char* out, const char* name) {
    unsigned long index = 0;
    while (name[index] != '\0' && index < kIfNameMax - 1) {
        out[index] = name[index];
        ++index;
    }
    out[index] = '\0';
}

}  // namespace

void SetWireFactsSource(WireFactsSource source) {
    g_wire_facts = source;
}

bool ReadInterfaceFacts(const char* name, InterfaceFacts& into) {
    if (name == nullptr) {
        return false;
    }
    if (matches(name, kLoopbackName)) {
        into               = InterfaceFacts{};
        into.address       = kLoopbackAddress;
        into.netmask       = kLoopbackMask;
        into.broadcast     = kLoopbackAddress;
        into.hardware_type = kHardwareLoopback;
        into.mtu           = kLoopbackMtu;
        return true;
    }
    if (matches(name, kWireName)) {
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
        copy_name(out, kLoopbackName);
        return true;
    }
    if (ordinal == 1 && g_wire_facts != nullptr) {
        copy_name(out, kWireName);
        return true;
    }
    return false;
}

}  // namespace cinux::net

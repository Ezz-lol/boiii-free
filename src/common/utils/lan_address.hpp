#pragma once

#include <cstdint>

// Deliberately free of Windows and game headers so tests/lan_address_test.cpp
// can compile it on any host.
namespace utils::lan_address {
// Whether an IPv4 address belongs to the local network or this PC. The address
// is in HOST byte order, 10.0.0.1 being 0x0A000001. Winsock's s_addr and the
// game's netadr_t::addr are in network byte order, so both need ntohl first.
//
// This is an allowlist: everything it does not name is refused, including
// 0.0.0.0, multicast, 255.255.255.255 and the 100.64.0.0/10 range some VPNs use
[[nodiscard]] constexpr bool is_lan(const uint32_t host_order) noexcept {
  return (host_order & 0xFF000000) == 0x0A000000 || // 10.0.0.0/8
         (host_order & 0xFFF00000) == 0xAC100000 || // 172.16.0.0/12
         (host_order & 0xFFFF0000) == 0xC0A80000 || // 192.168.0.0/16
         (host_order & 0xFFFF0000) == 0xA9FE0000 || // 169.254.0.0/16
         (host_order & 0xFF000000) == 0x7F000000;   // 127.0.0.0/8
}
} // namespace utils::lan_address

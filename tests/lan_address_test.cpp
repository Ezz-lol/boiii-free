// Run from the repository root:
// clang-format off
// clang++ -std=c++20 -Isrc/common tests/lan_address_test.cpp -o /tmp/lan_address_test && /tmp/lan_address_test
// clang-format on

#include <utils/lan_address.hpp>

#include <arpa/inet.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace {
int failures = 0;

// Converts the way the game code does: both sockaddr_in::sin_addr and
// netadr_t::addr hold the four octets in memory order, then go through ntohl
uint32_t host_order(const char *text) {
  uint8_t octets[4]{};
  if (inet_pton(AF_INET, text, octets) != 1) {
    std::printf("FAIL: bad address %s in the test\n", text);
    ++failures;
  }
  uint32_t network_order = 0;
  std::memcpy(&network_order, octets, sizeof(network_order));
  return ntohl(network_order);
}

void expect(const char *text, const bool lan) {
  if (utils::lan_address::is_lan(host_order(text)) != lan) {
    std::printf("FAIL: %s should be %s\n", text, lan ? "allowed" : "refused");
    ++failures;
  }
}

// The first and last address of a range, and the ones just outside it
void expect_range(const char *before, const char *first, const char *last,
                  const char *after) {
  expect(before, false);
  expect(first, true);
  expect(last, true);
  expect(after, false);
}
} // namespace

int main() {
  static_assert(utils::lan_address::is_lan(0x0A000001));
  static_assert(!utils::lan_address::is_lan(0x0100000A));

  expect_range("9.255.255.255", "10.0.0.0", "10.255.255.255", "11.0.0.0");
  expect_range("126.255.255.255", "127.0.0.0", "127.255.255.255", "128.0.0.0");
  expect_range("169.253.255.255", "169.254.0.0", "169.254.255.255",
               "169.255.0.0");
  expect_range("172.15.255.255", "172.16.0.0", "172.31.255.255", "172.32.0.0");
  expect_range("192.167.255.255", "192.168.0.0", "192.168.255.255",
               "192.169.0.0");

  expect("192.168.1.255", true); // Could be a host or a subnet's broadcast
  expect("0.0.0.0", false);
  expect("255.255.255.255", false);
  expect("224.0.0.1", false);
  expect("239.255.255.250", false);
  expect("100.64.0.1", false); // Tailscale and carrier NAT
  expect("8.8.8.8", false);
  expect("1.1.1.1", false);

  // Private addresses with their octets reversed: these pass if ntohl is
  // forgotten
  expect("1.0.0.10", false);
  expect("1.0.16.172", false);
  expect("1.1.168.192", false);
  expect("1.0.0.127", false);

  // Every /16 against a plain octet comparison
  for (uint32_t prefix = 0; prefix <= 0xFFFF; ++prefix) {
    const uint32_t a = prefix >> 8;
    const uint32_t b = prefix & 0xFF;
    const bool lan = a == 10 || a == 127 || (a == 172 && b >= 16 && b <= 31) ||
                     (a == 192 && b == 168) || (a == 169 && b == 254);
    for (const uint32_t suffix : {0x0000U, 0x0001U, 0xFFFFU}) {
      if (utils::lan_address::is_lan(prefix << 16 | suffix) != lan) {
        std::printf("FAIL: %u.%u.x.x\n", a, b);
        ++failures;
      }
    }
  }

  std::printf(failures == 0 ? "All passed\n" : "%d failed\n", failures);
  return failures == 0 ? 0 : 1;
}

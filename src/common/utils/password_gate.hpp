#pragma once

#include "hmac_sha256.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The challenge-response behind net_password. The password never crosses the
// network: the host sends a random challenge and the joiner answers with an
// HMAC-SHA-256 over it, keyed with the password.
//
// Deliberately free of Windows and game headers so tests/password_gate_test.cpp
// can compile it on any host.
namespace utils::password_gate {
using clock = std::chrono::steady_clock;

constexpr size_t NONCE_SIZE = 16;
constexpr size_t CHALLENGE_SIZE = 32;
using nonce = std::array<uint8_t, NONCE_SIZE>;
using challenge = std::array<uint8_t, CHALLENGE_SIZE>;
using proof = cryptography::hmac_sha256::digest;

// Both fields are in host byte order
struct endpoint {
  uint32_t ip{};
  uint16_t port{};

  bool operator==(const endpoint &) const = default;
};

// How long a joiner has to answer a challenge
constexpr std::chrono::seconds CHALLENGE_LIFETIME{10};
// Every guess at the password uses up a challenge, so limiting the challenges
// an IP address can get also limits how fast it can guess
constexpr std::chrono::seconds RATE_WINDOW{60};
constexpr uint32_t MAX_CHALLENGES_PER_WINDOW = 10;
// Someone in a lobby only connects to the match once the host starts it, and a
// match can take hours, so this covers an evening of play since last seen
constexpr std::chrono::hours ADMISSION_LIFETIME{12};
// Requests carry whatever sender address an attacker likes, so nothing they
// cause to be stored may grow without limit
constexpr size_t MAX_PENDING = 64;
constexpr size_t MAX_RATE_ENTRIES = 256;
constexpr size_t MAX_ADMITTED = 256;

// Fills the buffer from the operating system's secure random generator. Throws
// when that fails
void fill_random(std::span<uint8_t> out);

[[nodiscard]] std::string to_hex(std::span<const uint8_t> data);
// Only succeeds when the text is exactly as many hex digits as out needs
[[nodiscard]] bool from_hex(std::string_view text, std::span<uint8_t> out);

// host is the address the joiner connected to. Binding the proof to it stops
// another PC from passing on the real host's challenge and using the answer
[[nodiscard]] std::optional<proof> make_proof(std::string_view password,
                                              const nonce &client_nonce,
                                              const challenge &host_challenge,
                                              const endpoint &host);

// The host's side. Not thread safe
class gate {
public:
  // Changing the password forgets every challenge and everyone let in with the
  // old one. An empty password turns the gate off
  void set_password(std::string_view password);

  // Empty when the sender has to wait, or too many joins are under way.
  // Repeating a request gives the same challenge, so lost packets are harmless
  [[nodiscard]] std::optional<challenge> issue(const endpoint &client,
                                               const nonce &client_nonce,
                                               clock::time_point now);

  [[nodiscard]] bool has_challenge(const endpoint &client,
                                   clock::time_point now) const;

  // Uses up the client's challenge whether or not the proof is right. host is
  // the address of this PC that the client reached
  bool verify(const endpoint &client, const endpoint &host,
              const proof &client_proof, clock::time_point now);

  [[nodiscard]] bool is_admitted(const endpoint &client, clock::time_point now);

private:
  struct pending_entry {
    endpoint client;
    nonce client_nonce;
    challenge host_challenge;
    clock::time_point expires;
  };

  struct rate_entry {
    uint32_t ip;
    uint32_t count;
    clock::time_point window_end;
  };

  struct admitted_entry {
    endpoint client;
    clock::time_point last_seen;
  };

  std::string password_;
  std::vector<pending_entry> pending_;
  std::vector<rate_entry> rates_;
  std::vector<admitted_entry> admitted_;

  bool take_rate_slot(uint32_t ip, clock::time_point now);
};
} // namespace utils::password_gate

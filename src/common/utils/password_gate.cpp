#include "password_gate.hpp"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <random>

namespace utils::password_gate {
namespace {
// Domain separation: names this protocol, version and direction, so a proof
// can't be mistaken for any other HMAC made with the same password
constexpr std::string_view PROOF_DOMAIN = "boiii net_password v1 join proof";
} // namespace

void fill_random(const std::span<uint8_t> out) {
  // On Windows std::random_device reads the system's cryptographic generator.
  // It keeps no state here, so threads can't disturb each other
  std::random_device device{};
  size_t offset = 0;
  while (offset < out.size()) {
    const std::random_device::result_type value = device();
    const size_t size = std::min(sizeof(value), out.size() - offset);
    std::memcpy(out.data() + offset, &value, size);
    offset += size;
  }
}

std::string to_hex(const std::span<const uint8_t> data) {
  constexpr std::string_view digits = "0123456789abcdef";
  std::string result;
  result.reserve(data.size() * 2);
  for (const uint8_t byte : data) {
    result.push_back(digits[byte >> 4]);
    result.push_back(digits[byte & 0xF]);
  }
  return result;
}

bool from_hex(const std::string_view text, const std::span<uint8_t> out) {
  if (text.size() != out.size() * 2) {
    return false;
  }

  for (size_t i = 0; i < out.size(); ++i) {
    const char *begin = text.data() + i * 2;
    const auto [end, error] = std::from_chars(begin, begin + 2, out[i], 16);
    if (error != std::errc{} || end != begin + 2) {
      return false;
    }
  }
  return true;
}

std::optional<proof> make_proof(const std::string_view password,
                                const nonce &client_nonce,
                                const challenge &host_challenge,
                                const endpoint &host) {
  // Every field has a fixed size, so no two inputs give the same message
  std::vector<uint8_t> message;
  message.insert(message.end(), PROOF_DOMAIN.begin(), PROOF_DOMAIN.end());
  message.insert(message.end(), client_nonce.begin(), client_nonce.end());
  message.insert(message.end(), host_challenge.begin(), host_challenge.end());
  for (const int shift : {24, 16, 8, 0}) {
    message.push_back(static_cast<uint8_t>(host.ip >> shift));
  }
  for (const int shift : {8, 0}) {
    message.push_back(static_cast<uint8_t>(host.port >> shift));
  }
  return cryptography::hmac_sha256::compute(message, password);
}

void gate::set_password(const std::string_view password) {
  if (password_ == password) {
    return;
  }

  password_ = password;
  pending_.clear();
  admitted_.clear();
}

std::optional<challenge> gate::issue(const endpoint &client,
                                     const nonce &client_nonce,
                                     const clock::time_point now) {
  if (password_.empty()) {
    return std::nullopt;
  }

  std::erase_if(pending_, [now](const pending_entry &entry) {
    return now >= entry.expires;
  });

  const auto existing =
      std::ranges::find(pending_, client, &pending_entry::client);
  if (existing != pending_.end()) {
    if (existing->client_nonce == client_nonce) {
      return existing->host_challenge;
    }
    pending_.erase(existing);
  }

  if (pending_.size() >= MAX_PENDING || !take_rate_slot(client.ip, now)) {
    return std::nullopt;
  }

  pending_entry entry{client, client_nonce, {}, now + CHALLENGE_LIFETIME};
  fill_random(entry.host_challenge);
  pending_.push_back(entry);
  return entry.host_challenge;
}

bool gate::has_challenge(const endpoint &client,
                         const clock::time_point now) const {
  return std::ranges::any_of(pending_, [&](const pending_entry &entry) {
    return entry.client == client && now < entry.expires;
  });
}

bool gate::verify(const endpoint &client, const endpoint &host,
                  const proof &client_proof, const clock::time_point now) {
  const auto found =
      std::ranges::find(pending_, client, &pending_entry::client);
  if (found == pending_.end()) {
    return false;
  }

  // Removed before looking at the proof: one challenge allows one guess
  const pending_entry entry = *found;
  pending_.erase(found);
  if (now >= entry.expires) {
    return false;
  }

  const std::optional<proof> expected =
      make_proof(password_, entry.client_nonce, entry.host_challenge, host);
  if (!expected || !cryptography::hmac_sha256::equal(*expected, client_proof)) {
    return false;
  }

  if (is_admitted(client, now)) {
    return true;
  }
  if (admitted_.size() >= MAX_ADMITTED) {
    // Only someone with the password gets this far, so making room for them
    // can't be used to push others out
    admitted_.erase(
        std::ranges::min_element(admitted_, {}, &admitted_entry::last_seen));
  }
  admitted_.push_back({client, now});
  return true;
}

bool gate::is_admitted(const endpoint &client, const clock::time_point now) {
  std::erase_if(admitted_, [now](const admitted_entry &entry) {
    return now - entry.last_seen >= ADMISSION_LIFETIME;
  });

  const auto found =
      std::ranges::find(admitted_, client, &admitted_entry::client);
  if (found == admitted_.end()) {
    return false;
  }
  found->last_seen = now;
  return true;
}

bool gate::take_rate_slot(const uint32_t ip, const clock::time_point now) {
  std::erase_if(rates_, [now](const rate_entry &entry) {
    return now >= entry.window_end;
  });

  const auto found = std::ranges::find(rates_, ip, &rate_entry::ip);
  if (found != rates_.end()) {
    if (found->count >= MAX_CHALLENGES_PER_WINDOW) {
      return false;
    }
    ++found->count;
    return true;
  }

  if (rates_.size() >= MAX_RATE_ENTRIES) {
    return false;
  }
  rates_.push_back({ip, 1, now + RATE_WINDOW});
  return true;
}
} // namespace utils::password_gate

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <list>
#include <optional>

// Platform-neutral and free of game types, so it can be tested on its own. See
// tests/challenge_table_test.cpp
namespace utils {
// Remembers the random challenge issued to each address. Sender addresses can
// be faked, so it holds at most `Capacity` of them and drops the oldest first.
//
// Not thread-safe. `Address` only has to be copyable and equality comparable.
template <typename Address, size_t Length, size_t Capacity>
class challenge_table {
  static_assert(Length > 0 && Capacity > 0);

public:
  using clock = std::chrono::steady_clock;
  using challenge = std::array<uint8_t, Length>;

  static constexpr std::chrono::minutes LIFETIME{10};

  // The unexpired challenge of this address, or a new one. `fill_random` is
  // called as fill_random(void *, size_t), and must be cryptographically secure
  template <typename F>
  challenge issue(const Address &address, const clock::time_point now,
                  F &&fill_random) {
    if (const std::optional<challenge> existing = this->find(address, now)) {
      return *existing;
    }

    if (this->entries_.size() >= Capacity) {
      this->entries_.pop_front();
    }

    entry &added = this->entries_.emplace_back(entry{address, now, {}});
    fill_random(added.value.data(), added.value.size());
    return added.value;
  }

  // Never issues one, so an address that didn't ask for a challenge has none
  [[nodiscard]] std::optional<challenge> find(const Address &address,
                                              const clock::time_point now) {
    this->remove_expired(now);

    const auto existing =
        std::ranges::find_if(this->entries_, [&address](const entry &e) {
          return e.address == address;
        });
    return existing != this->entries_.end() ? std::optional(existing->value)
                                            : std::nullopt;
  }

  void remove_expired(const clock::time_point now) {
    // Kept in order of issue, so the oldest is at the front
    while (!this->entries_.empty() &&
           now - this->entries_.front().issued >= LIFETIME) {
      this->entries_.pop_front();
    }
  }

  [[nodiscard]] size_t size() const { return this->entries_.size(); }

private:
  struct entry {
    Address address;
    clock::time_point issued;
    challenge value;
  };

  std::list<entry> entries_{};
};
} // namespace utils

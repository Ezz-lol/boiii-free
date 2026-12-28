#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>

// Deliberately free of Windows and game headers so tests/rate_limiter_test.cpp
// can compile it on any host.
namespace utils {
// Limits how often something may happen, in total and for each IPv4 address.
// Bursts are allowed on top, and refill at the given rate per second. Not
// thread-safe.
//
// An address over its own limit uses up nothing of the total, so one address
// can't starve the others. Sender addresses can be faked though, and many of
// them together can use up the total.
template <size_t Rate, size_t Burst, size_t AddressRate, size_t AddressBurst>
class rate_limiter {
  static_assert(Rate > 0 && Burst > 0 && AddressRate > 0 && AddressBurst > 0);

public:
  using time_point = std::chrono::steady_clock::time_point;

  // An address only takes up space until its burst has refilled, and the total
  // caps how many can get in during that time. So memory is fixed, but nobody
  // can push an address out early to escape its limit
  static constexpr size_t CAPACITY =
      Burst + (Rate * ((AddressBurst + AddressRate - 1) / AddressRate)) + 1;

  [[nodiscard]] bool allow(const uint32_t address, const time_point now) {
    if (!total_.has_room(now)) {
      return false;
    }

    entry *unused = nullptr;
    for (entry &e : entries_) {
      if (e.usage.is_unused(now)) {
        unused = &e;
      } else if (e.address == address) {
        if (!e.usage.has_room(now)) {
          return false;
        }
        e.usage.take(now);
        total_.take(now);
        return true;
      }
    }

    if (unused == nullptr) {
      return false;
    }
    *unused = {address, {}};
    unused->usage.take(now);
    total_.take(now);
    return true;
  }

private:
  // Only remembers when everything taken so far will have refilled
  template <size_t PerSecond, size_t Size> struct bucket {
    // Signed, as an unsigned count would turn negative differences around
    static constexpr std::chrono::nanoseconds INTERVAL =
        std::chrono::nanoseconds{std::chrono::seconds{1}} /
        static_cast<int64_t>(PerSecond);
    static constexpr std::chrono::nanoseconds MAX_WAIT =
        INTERVAL * static_cast<int64_t>(Size - 1);

    time_point refilled{};

    [[nodiscard]] bool is_unused(const time_point now) const {
      return refilled <= now;
    }

    [[nodiscard]] bool has_room(const time_point now) const {
      return refilled - now <= MAX_WAIT;
    }

    void take(const time_point now) {
      refilled = std::max(refilled, now) + INTERVAL;
    }
  };

  struct entry {
    uint32_t address{};
    bucket<AddressRate, AddressBurst> usage{};
  };

  bucket<Rate, Burst> total_{};
  std::array<entry, CAPACITY> entries_{};
};
} // namespace utils

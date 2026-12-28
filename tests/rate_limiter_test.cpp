// Run from the repository root:
// clang-format off
// g++ -std=c++23 -Wall -Wextra -fsanitize=address,undefined -Isrc/common tests/rate_limiter_test.cpp -o /tmp/rate_limiter_test && /tmp/rate_limiter_test
// clang-format on

#include <utils/rate_limiter.hpp>

#include <cstdio>

namespace {
using namespace std::chrono_literals;

// 10 a second in total with bursts of 10, 1 a second with bursts of 3 each
using limiter = utils::rate_limiter<10, 10, 1, 3>;

int failures = 0;

void check(const bool passed, const char *what) {
  if (!passed) {
    std::printf("FAIL: %s\n", what);
    ++failures;
  }
}

size_t count_allowed(limiter &l, const uint32_t address, const size_t tries,
                     const limiter::time_point now) {
  size_t allowed = 0;
  for (size_t i = 0; i < tries; ++i) {
    allowed += l.allow(address, now) ? 1 : 0;
  }
  return allowed;
}
} // namespace

int main() {
  const limiter::time_point start{1000s};

  {
    limiter l;
    check(count_allowed(l, 1, 100, start) == 3, "one address gets its burst");
    check(count_allowed(l, 1, 100, start + 999ms) == 0, "and then nothing");
    check(count_allowed(l, 1, 100, start + 1s) == 1, "until it refills");
    check(count_allowed(l, 1, 100, start + 1h) == 3, "up to one burst");
  }

  {
    limiter l;
    check(count_allowed(l, 1, 100'000, start) == 3, "a flood is cut off");
    check(count_allowed(l, 2, 1, start) == 1,
          "a flood from one address doesn't starve another");
    // The flood goes on for a minute, and somebody else asks once a second
    bool served = true;
    for (int i = 1; i <= 60; ++i) {
      const auto now = start + std::chrono::seconds{i};
      count_allowed(l, 1, 1000, now);
      served &= l.allow(2, now);
    }
    check(served, "not even over time");
  }

  {
    limiter l;
    size_t allowed = 0;
    for (uint32_t address = 0; address < 100'000; ++address) {
      allowed += l.allow(address, start) ? 1 : 0;
    }
    check(allowed == 10, "many addresses share the total");
    check(l.allow(7'000'000, start + 100ms), "the total refills");
    check(!l.allow(7'000'001, start + 100ms), "at its own rate");
  }

  {
    // Asks from a new address every time to push the first one out of memory
    limiter l;
    size_t victim = 0;
    size_t total = 0;
    uint32_t address = 100;
    for (auto now = start; now < start + 60s; now += 1ms) {
      victim += l.allow(1, now) ? 1 : 0;
      total += l.allow(address++, now) ? 1 : 0;
    }
    check(victim <= 63, "an address can't be pushed out to escape its limit");
    check(victim + total <= 610, "the total holds");
    check(victim + total >= 600, "and is used in full");
  }

  std::printf(failures ? "%d failure(s)\n" : "All passed\n", failures);
  return failures != 0;
}

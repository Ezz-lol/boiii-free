// Run from the repository root:
// clang-format off
// clang++ -std=c++20 -Wall -Wextra -Isrc/common tests/challenge_table_test.cpp -o /tmp/challenge_table_test && /tmp/challenge_table_test
// clang-format on

#include <utils/challenge_table.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

namespace {
using table = utils::challenge_table<uint64_t, 32, 4>;
using namespace std::chrono_literals;

void check(const bool condition, const char *what) {
  if (!condition) {
    std::fprintf(stderr, "FAILED: %s\n", what);
    std::exit(1);
  }
}

void fill(void *data, const size_t size) {
  static std::random_device random;
  auto *bytes = static_cast<uint8_t *>(data);
  for (size_t i = 0; i < size; ++i) {
    bytes[i] = static_cast<uint8_t>(random());
  }
}
} // namespace

int main() {
  const table::clock::time_point start{};

  {
    table t;
    const auto first = t.issue(1, start, fill);
    check(first != table::challenge{}, "a new challenge is not all zero");
    check(t.issue(2, start, fill) != first, "addresses get different ones");
    check(t.issue(1, start + 9min, fill) == first, "reused while valid");
    check(t.find(1, start + 9min) == first, "found while valid");
    check(!t.find(3, start), "an address that never asked has none");
    check(t.size() == 2, "looking one up does not add it");
    check(!t.find(1, start + 10min), "expires, even if it was reused");
    check(t.issue(1, start + 10min, fill) != first, "replaced once expired");
  }

  {
    table t;
    const auto first = t.issue(0, start, fill);
    for (uint64_t address = 1; address < 10'000; ++address) {
      t.issue(address, start, fill);
      check(t.size() <= 4, "faked addresses can't grow the table");
    }
    check(!t.find(0, start), "the oldest is dropped first");
    check(t.find(9'999, start).has_value(), "the newest is kept");
    check(t.issue(0, start, fill) != first, "a dropped one is not reissued");
    t.remove_expired(start + 10min);
    check(t.size() == 0, "expired entries are removed");
  }

  std::puts("All passed");
}

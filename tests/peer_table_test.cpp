// Run from the repository root:
// clang-format off
// clang++ -std=c++23 -Wall -Wextra -Isrc/common tests/peer_table_test.cpp -o /tmp/peer_table_test && /tmp/peer_table_test
// clang-format on

#include <utils/peer_table.hpp>

#include <cstdio>
#include <cstdlib>

namespace {
bool same(const int a, const int b) { return a == b; }

using table = utils::peer_table<int, same, 6, 2>;

void check(const bool condition, const char *what) {
  if (!condition) {
    std::fprintf(stderr, "FAILED: %s\n", what);
    std::exit(1);
  }
}

bool has(const table &t, const std::string &key, const int endpoint) {
  return std::ranges::contains(t.peers(), table::value_type(key, endpoint));
}
} // namespace

int main() {
  {
    table t;
    check(t.add("a", 1) && t.add("b", 2), "peers are added");
    check(t.add("a", 3) && t.peers().size() == 2, "a key is held once");
    check(has(t, "a", 3) && !has(t, "a", 1), "a key moves to the new endpoint");
    t.remove_endpoint(3);
    check(!has(t, "a", 3) && has(t, "b", 2), "only that endpoint is removed");
  }

  {
    table t;
    check(t.add("friend", 1), "a peer is added");
    for (int i = 0; i < 10'000; ++i) {
      check(t.add(std::to_string(i), 2), "an endpoint can replace its own");
      check(t.peers().size() <= 3, "one endpoint can't grow the table");
    }
    check(has(t, "friend", 1), "a flood leaves other endpoints alone");
    check(has(t, "9999", 2) && !has(t, "0", 2), "the newest keys are kept");
  }

  {
    table t;
    for (int i = 0; i < 6; ++i) {
      check(t.add(std::to_string(i), i), "the table fills up");
    }
    check(!t.add("new", 100), "a full table refuses new peers");
    check(t.peers().size() == 6 && has(t, "0", 0), "and keeps the old ones");
    check(t.add("0", 0), "a known peer can still return");
    t.remove_endpoint(3);
    check(t.add("new", 100), "a free place can be taken");
  }

  std::puts("peer table: all passed");
}

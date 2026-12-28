// Run from the repository root:
// clang-format off
// clang++ -std=c++20 -Isrc/common tests/follow_gate_test.cpp -o /tmp/follow_gate_test && /tmp/follow_gate_test
// clang-format on

#include <utils/follow_gate.hpp>

#include <cstdio>

namespace {
int failures = 0;

void check(const bool passed, const char *what) {
  if (!passed) {
    std::printf("FAIL: %s\n", what);
    ++failures;
  }
}
} // namespace

int main() {
  using utils::follow_gate;
  using namespace std::chrono_literals;
  const follow_gate::time_point start{1000h};

  {
    follow_gate gate;
    check(gate.may_ask("a", start), "the first request is shown");
    gate.asked(start);
    check(!gate.may_ask("a", start + 1h), "one question at a time");
    check(!gate.may_ask("b", start + 1h), "also for another host");
    gate.answered("a", true, start + 5s);
    check(!gate.may_ask("a", start + 29s), "not again within 30 seconds");
    check(!gate.may_ask("b", start + 29s), "nor from another host");
    check(gate.may_ask("a", start + 30s), "accepted host may ask later");
  }
  {
    follow_gate gate;
    gate.asked(start);
    gate.answered("a", false, start + 40s);
    check(gate.may_ask("b", start + 41s), "a no only silences that host");
    check(!gate.may_ask("a", start + 159s), "declined host stays silent");
    check(gate.may_ask("a", start + 160s), "but not for ever");
  }

  std::printf(failures ? "%d failure(s)\n" : "All passed\n", failures);
  return failures != 0;
}

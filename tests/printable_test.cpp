// Run from the repository root:
// clang-format off
// clang++ -std=c++20 -Isrc/common tests/printable_test.cpp -o /tmp/printable_test && /tmp/printable_test
// clang-format on

#include <utils/printable.hpp>

#include <cstdio>
#include <string>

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
  using utils::printable::player_name;
  using utils::printable::text;

  check(text("abc", 10) == "abc", "plain text is kept");
  check(text("abcdef", 3) == "abc", "text is cut to the limit");
  check(text("a\r\nb\x1b[31mc", 32) == "ab[31mc", "control codes go");
  check(text("a\xE2\x80\xAE"
             "b",
             32) == "ab",
        "non-ASCII bytes go");
  check(text(std::string("a\0b", 3), 32) == "ab", "NUL goes");

  check(player_name("^1Red^7 Player", 32) == "Red Player", "colours go");
  check(player_name("^^11Red", 32) == "11Red", "no colour code is left over");
  check(player_name("Red^", 32) == "Red", "trailing caret goes");
  check(player_name("  Red  ", 32) == "Red", "surrounding spaces go");
  check(player_name("^1^2 \n", 32).empty(), "nothing readable is empty");
  check(player_name("", 32).empty(), "empty stays empty");
  check(player_name(std::string(500, 'x'), 32).size() == 32, "long names cut");

  std::printf(failures ? "%d failure(s)\n" : "All passed\n", failures);
  return failures != 0;
}

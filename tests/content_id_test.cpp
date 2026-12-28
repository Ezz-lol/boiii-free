// Run from the repository root:
// clang-format off
// clang++ -std=c++20 -Wall -Wextra -Isrc/common tests/content_id_test.cpp -o /tmp/content_id_test && /tmp/content_id_test
// clang-format on

#include <utils/content_id.hpp>

#include <cstdio>
#include <cstdlib>

namespace {
using namespace utils::content_id;

void check(const bool condition, const std::string_view &what) {
  if (!condition) {
    std::fprintf(stderr, "FAILED: %.*s\n", static_cast<int>(what.size()),
                 what.data());
    std::exit(1);
  }
}
} // namespace

int main() {
  for (const std::string_view name :
       {"2631943123", "zm_castle", "usermaps", "mp_my-map", "My Mod v1.2", "a",
        "console", "com", "com10", "nullify"}) {
    check(is_valid(name), name);
    check(display(name) == name, name);
  }

  for (const std::string_view name :
       {"",        ".",         "..",        "../zone",  "..\\zone",
        "a/b",     "a\\b",      "C:",        "C:\\x",    "\\\\host\\share",
        ".hidden", "trailing.", "trailing ", " leading", "a:stream",
        "a\nb",    "a\"b",      "%s%n",      "^1red",    "caf\xC3\xA9",
        "a;quit",  "CON",       "nul",       "nul.txt",  "Aux .map",
        "COM1",    "lpt9.ff"}) {
    check(!is_valid(name), name);
  }
  check(!is_valid(std::string_view("a\0b", 3)), "embedded NUL");
  check(is_valid(std::string(MAX_LENGTH, 'a')), "longest name");
  check(!is_valid(std::string(MAX_LENGTH + 1, 'a')), "too long name");

  check(display("^1%s\n\x7F\xFF</b>") == "?1?s?????b?", "display replaces");
  check(display(std::string(5000, 'a')) ==
            std::string(MAX_DISPLAY_LENGTH, 'a') + "...",
        "display cuts long names");
  check(display("").empty(), "display of nothing");

  std::puts("content_id: all checks passed");
}

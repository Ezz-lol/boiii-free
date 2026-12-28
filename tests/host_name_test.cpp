// Run from the repository root:
// clang-format off
// clang++ -std=c++20 -Isrc/common tests/host_name_test.cpp -o /tmp/host_name_test && /tmp/host_name_test
// clang-format on

#include <utils/host_name.hpp>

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
  using namespace utils::host_name;

  for (const char *name :
       {"192.168.1.10", "0.0.0.0", "255.255.255.255", "127.0.0.1", "010.0.0.1"})
    check(is_ipv4(name), name);
  for (const char *name :
       {"", ".", "1", "1.2.3", "1.2.3.", "1.2.3.4.", "1.2.3.4.5", "1.2.3.256",
        "1.2.3.0004", "0x7f.0.0.1", "1..2.3", " 1.2.3.4", "1.2.3.4 ",
        "1.2.3.4:80", "+1.2.3.4", "::1", "1.2.3.4.example.com",
        "99999999999.1.1.1"})
    check(!is_ipv4(name), name);

  check(is_this_pc("", "MY-PC"), "no name means this PC");
  check(is_this_pc("LocalHost", ""), "localhost in any case");
  check(is_this_pc("my-pc", "MY-PC"), "own name in any case");
  check(!is_this_pc("my-pc.example.com", "MY-PC"), "own name with a domain");
  check(!is_this_pc("localhost.example.com", "MY-PC"), "localhost prefix");
  check(!is_this_pc("other", ""), "unknown own name matches nothing");

  refused_names names;
  using report = refused_names::report;
  check(names.add("a") == report::NAME, "first time is logged");
  check(names.add("a") == report::NOTHING, "second time is not");
  for (std::size_t i = 1; i < refused_names::LIMIT; ++i)
    check(names.add(std::to_string(i)) == report::NAME, "room for 64 names");
  check(names.add("a") == report::NOTHING, "known name at the limit");
  check(names.add("x") == report::LIMIT_REACHED, "limit is logged once");
  check(names.add("y") == report::NOTHING, "then nothing more");

  std::printf(failures ? "%d failure(s)\n" : "All passed\n", failures);
  return failures != 0;
}

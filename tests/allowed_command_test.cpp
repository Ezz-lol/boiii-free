// Run from the repository root:
// clang-format off
// clang++ -std=c++20 -Wall -Wextra -Isrc/client tests/allowed_command_test.cpp -o /tmp/allowed_command_test && /tmp/allowed_command_test
// clang-format on

#include <component/gsc/func/allowed_command.hpp>

#include <cstdio>
#include <cstdlib>

using namespace gsc::func::command;

namespace {
void check(const bool ok, const std::string &what) {
  if (!ok) {
    std::fprintf(stderr, "FAILED: %s\n", what.c_str());
    std::exit(1);
  }
}

bool runs(const std::string_view text, const std::string_view command) {
  const char *found = find_allowed_command(text);
  return found && found == command;
}
} // namespace

int main() {
  check(runs("status", "status\n"), "status");
  check(runs("fast_restart", "fast_restart\n"), "fast_restart");
  check(runs(" \tFast_Restart ", "fast_restart\n"), "spaces and case");

  using namespace std::string_view_literals;
  for (const std::string_view text : {""sv,
                                      " "sv,
                                      "stat"sv,
                                      "statuses"sv,
                                      "quit"sv,
                                      "status;quit"sv,
                                      "status; quit"sv,
                                      "status\nquit"sv,
                                      "status\rquit"sv,
                                      "\nstatus"sv,
                                      "status\n"sv,
                                      "status quit"sv,
                                      "\"status\""sv,
                                      "status \"x\""sv,
                                      "status//x"sv,
                                      "status\0quit"sv,
                                      "exec status"sv,
                                      "bind a status"sv,
                                      "set status 1"sv,
                                      "seta x y"sv,
                                      "vstr status"sv,
                                      "writeconfig x"sv,
                                      "connect 1.2.3.4"sv,
                                      "cmd status"sv,
                                      "/status"sv,
                                      "\\status"sv,
                                      "st\xc3\xa4tus"sv,
                                      "map_restart"sv,
                                      "$status"sv}) {
    check(!find_allowed_command(text), "refuses: " + std::string(text));
  }

  check(printable_command_name("quit now") == "quit", "first word");
  check(printable_command_name("a;b\n^1%s\"") == "a?b??1?s?", "sanitised");
  check(printable_command_name(std::string(500, 'x')).size() == 32, "short");
  check(printable_command_name("").empty(), "empty");
  std::puts("allowed commands: all passed");
}

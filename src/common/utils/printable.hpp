#pragma once

#include <cstddef>
#include <string>
#include <string_view>

// Deliberately free of Windows and game headers so tests/printable_test.cpp can
// compile it on any host.
namespace utils::printable {
// Text another PC chose, made safe to show or log: only printable ASCII is
// kept, so it can't add lines or control codes, and it can't be longer than
// max_size
[[nodiscard]] inline std::string text(const std::string_view value,
                                      const std::size_t max_size) {
  std::string result;
  for (const char c : value) {
    if (result.size() >= max_size)
      break;
    if (c >= 0x20 && c <= 0x7E)
      result += c;
  }
  return result;
}

// The same for a player name, without the game's ^1 style colour codes and
// surrounding spaces. Empty if nothing readable is left.
[[nodiscard]] inline std::string player_name(const std::string_view value,
                                             const std::size_t max_size) {
  std::string plain;
  for (std::size_t i = 0; i < value.size(); ++i) {
    if (value[i] == '^')
      ++i;
    else
      plain += value[i];
  }
  plain = text(plain, plain.size());

  const std::size_t first = plain.find_first_not_of(' ');
  if (first == std::string::npos)
    return {};
  plain = plain.substr(first, max_size);
  return plain.substr(0, plain.find_last_not_of(' ') + 1);
}
} // namespace utils::printable

#pragma once

#include <algorithm>
#include <string>
#include <string_view>

// What the scripts of maps and mods may run in the console
namespace gsc::func::command {
// Ready to queue, newline included. Neither takes arguments, so none are
// allowed. Never add a command that can run others, bind keys, set dvars, write
// files, connect or quit.
inline constexpr const char *ALLOWED_COMMANDS[] = {
    "fast_restart\n",
    "status\n",
};

// nullptr unless the text, without spaces around it, is exactly one allowed
// command. Separators, quotes and arguments all make it something else.
inline const char *find_allowed_command(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
    text.remove_prefix(1);
  }
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
    text.remove_suffix(1);
  }

  const auto lower = [](const char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
  };
  for (const char *allowed : ALLOWED_COMMANDS) {
    std::string_view name = allowed;
    name.remove_suffix(1);
    if (std::ranges::equal(text, name, {}, lower)) {
      return allowed;
    }
  }
  return nullptr;
}

// The first word, short and without anything the console could interpret
inline std::string printable_command_name(const std::string_view text) {
  constexpr size_t max_length = 32;
  std::string result;
  for (const char c : text.substr(0, max_length)) {
    if (c == ' ' && !result.empty()) {
      break;
    }
    const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                       (c >= '0' && c <= '9') || c == '_' || c == '-';
    result += plain ? c : '?';
  }
  return result;
}
} // namespace gsc::func::command

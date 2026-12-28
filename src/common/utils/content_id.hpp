#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>

// Names and Workshop IDs of maps and mods. They come from other PCs and from
// files inside the maps and mods, so nobody has checked them yet. Kept free of
// Windows and game headers so that tests/content_id_test.cpp can cover it
namespace utils::content_id {
// The longest name the game stores for a map or mod
constexpr size_t MAX_LENGTH = 63;
constexpr size_t MAX_DISPLAY_LENGTH = 48;

constexpr bool is_allowed(const char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == ' ';
}

// Windows opens a device for these names, in any folder and with any extension
inline bool is_device_name(const std::string_view &name) {
  std::string base(name.substr(0, name.find('.')));
  while (base.ends_with(' ')) {
    base.pop_back();
  }
  std::ranges::transform(base, base.begin(), [](const char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
  });
  if (base == "con" || base == "prn" || base == "aux" || base == "nul") {
    return true;
  }
  return base.size() == 4 &&
         (base.starts_with("com") || base.starts_with("lpt")) &&
         base[3] >= '0' && base[3] <= '9';
}

// Whether the name is safe to use as one part of a path. Says nothing about
// whether such a map or mod exists
inline bool is_valid(const std::string_view &name) {
  return !name.empty() && name.size() <= MAX_LENGTH && name.front() != '.' &&
         name.front() != ' ' && name.back() != '.' && name.back() != ' ' &&
         std::ranges::all_of(name, is_allowed) && !is_device_name(name);
}

// A name to show the player, valid or not. Every other character becomes "?",
// so it can't hold color codes, line breaks, quotes or markup
inline std::string display(const std::string_view &name) {
  std::string result(name.substr(0, MAX_DISPLAY_LENGTH));
  std::ranges::replace_if(
      result, [](const char c) { return !is_allowed(c); }, '?');
  if (name.size() > MAX_DISPLAY_LENGTH) {
    result += "...";
  }
  return result;
}
} // namespace utils::content_id

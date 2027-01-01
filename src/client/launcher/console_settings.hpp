#pragma once

#include <charconv>
#include <optional>
#include <string_view>

namespace console_settings {
inline constexpr char accent_property[] = "consoleAccent";
inline constexpr char menu_accent_property[] = "menuAccent";
inline constexpr char default_accent[] = "#FF6E1F";

inline std::optional<unsigned int> parse_accent(std::string_view value) {
  if (value.starts_with('#'))
    value.remove_prefix(1);
  if (value.size() != 6)
    return std::nullopt;

  unsigned int rgb{};
  const auto end = value.data() + value.size();
  const auto result = std::from_chars(value.data(), end, rgb, 16);
  if (result.ec != std::errc{} || result.ptr != end)
    return std::nullopt;
  return rgb;
}
} // namespace console_settings

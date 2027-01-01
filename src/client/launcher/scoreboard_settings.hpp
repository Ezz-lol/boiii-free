#pragma once
#include "console_settings.hpp"
#include <format>
#include <string>
#include <utils/properties.hpp>
namespace scoreboard_settings {
inline bool valid(std::string_view key) {
  return key == "Accent" || key == "Background" || key == "Row" ||
         key == "Text" || key == "Stats";
}
inline std::string read(std::string_view key) {
  if (!valid(key))
    return "";
  const auto value = utils::properties::load("scoreboard" + std::string(key));
  return value && console_settings::parse_accent(*value) ? *value : "";
}
inline bool save(std::string_view key, std::string_view value) {
  if (!valid(key))
    return false;
  const auto rgb = console_settings::parse_accent(value);
  if (!value.empty() && !rgb)
    return false;
  const auto normalized = rgb ? std::format("#{:06X}", *rgb) : std::string{};
  utils::properties::store("scoreboard" + std::string(key), normalized);
  return read(key) == normalized;
}
} // namespace scoreboard_settings

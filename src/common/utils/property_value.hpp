#pragma once

#include <optional>
#include <string>

#include <rapidjson/document.h>

// Kept free of Windows headers so that tests/launcher_model_test.cpp can cover
// it
namespace utils::properties {
// The text stored under a name. Anyone can edit the file, so a value of another
// type counts as missing instead of being converted
inline std::optional<std::string> find_text(const rapidjson::Value &properties,
                                            const char *name) {
  if (!properties.IsObject()) {
    return std::nullopt;
  }
  const auto member = properties.FindMember(name);
  if (member == properties.MemberEnd() || !member->value.IsString()) {
    return std::nullopt;
  }
  return std::string{member->value.GetString()};
}
} // namespace utils::properties

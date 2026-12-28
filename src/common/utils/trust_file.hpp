#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Reads the list of trusted mods and maps that scripts/trust_mod.py writes.
// docs/trusting-mods.md holds the written format.
namespace utils::trust_file {
inline constexpr std::string_view HEADER = "boiii-trusted-mods 1\n";
inline constexpr size_t MAX_SIZE = 64 * 1024;
inline constexpr size_t MAX_LABEL_LENGTH = 80;

struct entry {
  std::string hash; // 64 lowercase hex digits
  uint64_t size = 0;
  std::string label;
};

// All or nothing: one malformed byte and nothing is trusted
std::optional<std::vector<entry>> parse(std::string_view text);
} // namespace utils::trust_file

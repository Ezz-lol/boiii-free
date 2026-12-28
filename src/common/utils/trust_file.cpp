#include "trust_file.hpp"

#include <algorithm>
#include <charconv>

namespace utils::trust_file {
namespace {
constexpr size_t HASH_LENGTH = 64;
constexpr size_t MAX_SIZE_DIGITS = 15;

std::optional<entry> parse_line(std::string_view line) {
  // <hash> <size> <label>
  const size_t size_start = HASH_LENGTH + 1;
  if (line.size() <= size_start || line[HASH_LENGTH] != ' ') {
    return std::nullopt;
  }
  const std::string_view hash = line.substr(0, HASH_LENGTH);
  if (!std::ranges::all_of(hash, [](const char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
      })) {
    return std::nullopt;
  }

  line.remove_prefix(size_start);
  const size_t space = line.find(' ');
  if (space == std::string_view::npos || space == 0 ||
      space > MAX_SIZE_DIGITS || (line[0] == '0' && space != 1)) {
    return std::nullopt;
  }
  const std::string_view digits = line.substr(0, space);
  uint64_t size = 0;
  const auto [end, error] =
      std::from_chars(digits.data(), digits.data() + digits.size(), size);
  if (error != std::errc{} || end != digits.data() + digits.size()) {
    return std::nullopt;
  }

  const std::string_view label = line.substr(space + 1);
  if (label.empty() || label.size() > MAX_LABEL_LENGTH ||
      label.front() == ' ' || label.back() == ' ' ||
      !std::ranges::all_of(
          label, [](const char c) { return c >= 0x20 && c < 0x7f; })) {
    return std::nullopt;
  }
  return entry{
      .hash = std::string(hash), .size = size, .label = std::string(label)};
}
} // namespace

std::optional<std::vector<entry>> parse(std::string_view text) {
  if (text.size() > MAX_SIZE || !text.starts_with(HEADER)) {
    return std::nullopt;
  }
  text.remove_prefix(HEADER.size());

  std::vector<entry> entries;
  while (!text.empty()) {
    const size_t end = text.find('\n');
    if (end == std::string_view::npos) {
      return std::nullopt;
    }
    std::optional<entry> parsed = parse_line(text.substr(0, end));
    if (!parsed || std::ranges::contains(entries, parsed->hash, &entry::hash)) {
      return std::nullopt;
    }
    entries.push_back(std::move(*parsed));
    text.remove_prefix(end + 1);
  }
  return entries;
}
} // namespace utils::trust_file

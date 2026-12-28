#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_set>

// Deliberately free of Windows and game headers so tests/host_name_test.cpp can
// compile it on any host.
namespace utils::host_name {
// Exactly four decimal parts. The shorter and hexadecimal forms Winsock also
// accepts are refused, nothing in the game needs them.
[[nodiscard]] constexpr bool is_ipv4(const std::string_view name) noexcept {
  int parts = 0;
  std::size_t i = 0;
  while (true) {
    int value = 0;
    std::size_t digits = 0;
    while (i < name.size() && name[i] >= '0' && name[i] <= '9') {
      value = value * 10 + (name[i] - '0');
      if (++digits > 3 || value > 255)
        return false;
      ++i;
    }
    if (!digits)
      return false;
    if (++parts == 4)
      return i == name.size();
    if (i >= name.size() || name[i] != '.')
      return false;
    ++i;
  }
}

[[nodiscard]] constexpr bool equals(const std::string_view a,
                                    const std::string_view b) noexcept {
  constexpr auto lower = [](const char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
  };
  if (a.size() != b.size())
    return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (lower(a[i]) != lower(b[i]))
      return false;
  }
  return true;
}

// Names that mean this PC. Windows answers these without asking a DNS server,
// and the game looks up its own name to find its LAN address.
[[nodiscard]] constexpr bool is_this_pc(const std::string_view name,
                                        const std::string_view own) noexcept {
  return name.empty() || equals(name, "localhost") ||
         (!own.empty() && equals(name, own));
}

// Remembers which refused names were logged, so each is logged once and a
// program asking for endless names can't fill the memory or the log
class refused_names {
public:
  static constexpr std::size_t LIMIT = 64;

  enum class report { NAME, LIMIT_REACHED, NOTHING };

  report add(const std::string &name) {
    if (names_.size() >= LIMIT) {
      if (limit_reported_ || names_.contains(name))
        return report::NOTHING;
      limit_reported_ = true;
      return report::LIMIT_REACHED;
    }
    return names_.insert(name).second ? report::NAME : report::NOTHING;
  }

private:
  std::unordered_set<std::string> names_;
  bool limit_reported_{};
};
} // namespace utils::host_name

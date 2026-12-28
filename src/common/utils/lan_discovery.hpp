#pragma once

#include <utils/lan_address.hpp>
#include <utils/printable.hpp>
#include <utils/rate_limiter.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

// The decisions behind finding games on the local network. Deliberately free of
// Windows and game headers so tests/lan_discovery_test.cpp can compile it on
// any host.
//
// Everything in a reply was chosen by another PC, and any device on the network
// can send one. Nothing here proves who is hosting.
namespace utils::lan_discovery {
// Marks the challenges of a scan. A host can then stop answering scans while
// joining it by address, which uses a plain challenge, still works
inline constexpr std::string_view SCAN_PREFIX = "lan-";

inline constexpr size_t MAX_CHALLENGE_LENGTH = 64;

// Hosts echo the challenge, so its length and characters are limited. Without
// this a sender could make replies longer, or add fields of its own to them
[[nodiscard]] inline bool is_valid_challenge(const std::string_view challenge) {
  return !challenge.empty() && challenge.size() <= MAX_CHALLENGE_LENGTH &&
         std::ranges::all_of(challenge, [](const char c) {
           return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                  (c >= 'A' && c <= 'Z') || c == '-';
         });
}

[[nodiscard]] inline bool is_scan_challenge(const std::string_view challenge) {
  return challenge.starts_with(SCAN_PREFIX);
}

// Decides which getInfo requests a host answers. Not thread-safe.
//
// A reply is much longer than its request, and the sender's address can be
// faked, so every kind of request is limited. Scans and joins have limits of
// their own: joining asks only once, and no number of scans may get in its way.
// Each address has its own limit too, so one PC asking all the time doesn't
// keep the others out. What remains is someone who fakes the address of the PC
// that wants to join, or a hundred others a second
class request_gate {
public:
  using time_point = std::chrono::steady_clock::time_point;

  // `ip` is in host byte order
  [[nodiscard]] bool may_answer(const uint32_t ip,
                                const std::string_view challenge,
                                const bool answer_scans, const time_point now) {
    if (!lan_address::is_lan(ip) || !is_valid_challenge(challenge)) {
      return false;
    }
    if (is_scan_challenge(challenge)) {
      return answer_scans && scans_.allow(ip, now);
    }
    return joins_.allow(ip, now);
  }

private:
  rate_limiter<20, 20, 1, 3> scans_{};
  rate_limiter<100, 100, 5, 10> joins_{};
};

// The value of a key in an info string such as \key\value\key\value, or empty.
// Copies nothing and stops at the first match, so it is cheap to use on packets
// nobody asked for
[[nodiscard]] inline std::string_view field(std::string_view info,
                                            const std::string_view key) {
  if (info.starts_with('\\')) {
    info.remove_prefix(1);
  }
  while (true) {
    const size_t name_end = info.find('\\');
    if (name_end == std::string_view::npos) {
      return {};
    }
    const std::string_view name = info.substr(0, name_end);
    info.remove_prefix(name_end + 1);

    const size_t value_end = std::min(info.find('\\'), info.size());
    if (name == key) {
      return info.substr(0, value_end);
    }
    info.remove_prefix(std::min(value_end + 1, info.size()));
  }
}

// Text for the server list. Leaves out the game's colour codes and every
// character that means something to the engine: material and button markup
// ($ { }), text placeholders (% &), info strings (\) and commands (" ;)
[[nodiscard]] inline std::string clean_text(const std::string_view value,
                                            const size_t max_size) {
  std::string result = printable::player_name(value, value.size());
  std::erase_if(result, [](const char c) {
    return std::string_view{"${}%&\\\";"}.find(c) != std::string_view::npos;
  });
  return printable::player_name(result, max_size);
}

// A map or game type name. Empty unless all of it is fit to be one
[[nodiscard]] inline std::string clean_name(const std::string_view value,
                                            const size_t max_size) {
  const bool valid =
      value.size() <= max_size && std::ranges::all_of(value, [](const char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
               (c >= 'A' && c <= 'Z') || c == '_' || c == '-';
      });
  return valid ? std::string{value} : std::string{};
}

// The whole text as a number, or the fallback if it isn't one in this range
template <typename T>
[[nodiscard]] T clean_number(const std::string_view value, const T min,
                             const T max, const T fallback,
                             const int base = 10) {
  T number{};
  const char *const end = value.data() + value.size();
  const auto [parsed_to, error] =
      std::from_chars(value.data(), end, number, base);
  return error == std::errc{} && parsed_to == end && number >= min &&
                 number <= max
             ? number
             : fallback;
}

struct server {
  std::string name;
  std::string description;
  std::string map;
  std::string game_type;
  std::string mod_name;
  uint64_t xuid{};
  int sub_protocol{-1};
  int play_mode{-1};
  int clients{};
  int max_clients{};
  int bots{};
  int rounds{};
  bool password{};
  bool dedicated{};
  bool hardcore{};
};

// Reads an infoResponse. `get` returns the value of a key as text. Nothing if
// it isn't from this game or lacks what joining needs
template <typename F>
[[nodiscard]] std::optional<server> read_server(const F &get) {
  constexpr int MAX_CLIENTS = 64;
  constexpr int MAX_ROUNDS = 9999;

  const auto text = [&get](const std::string_view key, const size_t max_size) {
    return clean_text(std::string{get(key)}, max_size);
  };
  const auto name = [&get](const std::string_view key, const size_t max_size) {
    return clean_name(std::string{get(key)}, max_size);
  };
  const auto number = [&get](const std::string_view key, const int max,
                             const int fallback) {
    return clean_number<int>(std::string{get(key)}, 0, max, fallback);
  };
  const auto enabled = [&get](const std::string_view key) {
    return get(key) == "1";
  };

  server result{};
  result.map = name("mapname", 63);
  result.game_type = name("gametype", 31);
  if (get("gamename") != "T7" || result.map.empty() ||
      result.game_type.empty()) {
    return std::nullopt;
  }

  result.name = text("hostname", 63);
  if (result.name.empty()) {
    result.name = "Unnamed server";
  }
  result.description = text("description", 63);
  result.mod_name = text("modName", 63);
  result.xuid =
      clean_number<uint64_t>(std::string{get("xuid")}, 0, UINT64_MAX, 0, 16);
  result.sub_protocol = number("sub_protocol", INT16_MAX, -1);
  result.play_mode = number("playmode", 2, -1);
  result.clients = number("clients", MAX_CLIENTS, 0);
  result.max_clients = number("sv_maxclients", MAX_CLIENTS, 0);
  result.bots = std::min(number("bots", MAX_CLIENTS, 0), result.clients);
  result.rounds = number("rounds_played", MAX_ROUNDS, 0);
  result.password = enabled("isPrivate");
  result.dedicated = enabled("dedicated");
  result.hardcore = enabled("hc");
  return result;
}

// One broadcast at a time, and the replies it may still get. Not thread-safe.
class scan {
public:
  using time_point = std::chrono::steady_clock::time_point;

  // How long replies count, and how long until the next scan may start
  static constexpr std::chrono::seconds WINDOW{2};
  static constexpr std::chrono::seconds MIN_INTERVAL{3};
  static_assert(MIN_INTERVAL >= WINDOW);

  // Above what a host sends: its fields are short, and fit in one packet
  static constexpr size_t MAX_REPLY_SIZE = 2048;

  // A PC can run several servers, but can't fill the list by itself
  static constexpr size_t MAX_SERVERS = 64;
  static constexpr size_t MAX_SERVERS_PER_IP = 4;

  // Starts a scan with a new challenge, or returns false if the last one was
  // too recent. `fill_random` is called as fill_random(void *, size_t), and
  // must be cryptographically secure
  template <typename F>
  [[nodiscard]] bool begin(const time_point now, F &&fill_random) {
    if (started_ && now - *started_ < MIN_INTERVAL) {
      return false;
    }

    std::array<uint8_t, 16> random{};
    fill_random(random.data(), random.size());

    std::string challenge{SCAN_PREFIX};
    for (const uint8_t byte : random) {
      constexpr std::string_view DIGITS = "0123456789abcdef";
      challenge += DIGITS[byte >> 4];
      challenge += DIGITS[byte & 0xF];
    }

    challenge_ = std::move(challenge);
    started_ = now;
    found_.clear();
    return true;
  }

  // The server in a reply, if it counts. The reply must arrive in time, come
  // from another PC on the network, be of a sane size and carry exactly the
  // current challenge. The rest of it isn't read before that. `ip` is in host
  // byte order
  [[nodiscard]] std::optional<server> accept(const uint32_t ip,
                                             const uint16_t port,
                                             const std::string_view reply,
                                             const time_point now) {
    if (!started_ || now < *started_ || now - *started_ >= WINDOW ||
        !lan_address::is_lan(ip) || (ip >> 24) == 127 || port < 1024 ||
        reply.size() > MAX_REPLY_SIZE ||
        field(reply, "challenge") != challenge_) {
      return std::nullopt;
    }

    const auto same_ip =
        std::ranges::count(found_, ip, &std::pair<uint32_t, uint16_t>::first);
    if (found_.size() >= MAX_SERVERS ||
        std::cmp_greater_equal(same_ip, MAX_SERVERS_PER_IP) ||
        std::ranges::contains(found_, std::pair{ip, port})) {
      return std::nullopt;
    }

    std::optional<server> result = read_server(
        [reply](const std::string_view key) { return field(reply, key); });
    if (result) {
      found_.emplace_back(ip, port);
    }
    return result;
  }

  [[nodiscard]] const std::string &challenge() const { return challenge_; }

  [[nodiscard]] std::chrono::milliseconds elapsed(const time_point now) const {
    return started_ ? std::chrono::duration_cast<std::chrono::milliseconds>(
                          now - *started_)
                    : std::chrono::milliseconds{0};
  }

private:
  std::string challenge_{};
  std::optional<time_point> started_{};
  std::vector<std::pair<uint32_t, uint16_t>> found_{};
};
} // namespace utils::lan_discovery

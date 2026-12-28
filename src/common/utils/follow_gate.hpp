#pragma once

#include <chrono>
#include <optional>
#include <string>

// Deliberately free of Windows and game headers so tests/follow_gate_test.cpp
// can compile it on any host.
namespace utils {
// Decides whether a party host's request to follow it to a server may be shown
// to the player. One question at a time, never two in quick succession, and a
// host that got a no is ignored for longer. Not thread-safe.
class follow_gate {
public:
  using time_point = std::chrono::steady_clock::time_point;

  static constexpr std::chrono::seconds MIN_INTERVAL{30};
  static constexpr std::chrono::seconds DECLINED_INTERVAL{120};

  [[nodiscard]] bool may_ask(const std::string &host,
                             const time_point now) const {
    if (pending_ || (last_asked_ && now - *last_asked_ < MIN_INTERVAL))
      return false;
    return host != declined_host_ || now - declined_at_ >= DECLINED_INTERVAL;
  }

  void asked(const time_point now) {
    pending_ = true;
    last_asked_ = now;
  }

  void answered(const std::string &host, const bool accepted,
                const time_point now) {
    pending_ = false;
    declined_host_ = accepted ? std::string{} : host;
    declined_at_ = now;
  }

private:
  bool pending_{};
  std::optional<time_point> last_asked_;
  std::string declined_host_;
  time_point declined_at_{};
};
} // namespace utils

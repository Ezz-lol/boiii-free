#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

// Platform-neutral and free of game types, so it can be tested on its own. See
// tests/peer_table_test.cpp
namespace utils {
// Remembers which endpoint each lobby peer is reached at. Peers choose their
// own keys, so without the limits one PC could fill the memory with them.
//
// Not thread-safe. `Same` tells whether two endpoints are equal.
template <typename Endpoint, auto Same, size_t Capacity, size_t PerEndpoint>
class peer_table {
  static_assert(PerEndpoint > 0 && Capacity >= PerEndpoint);

public:
  using value_type = std::pair<std::string, Endpoint>;

  // An endpoint with too many keys loses its own oldest one. A full table
  // refuses new peers, so a flood can't push out those already in it.
  [[nodiscard]] bool add(std::string key, const Endpoint &endpoint) {
    std::erase_if(this->peers_,
                  [&key](const value_type &peer) { return peer.first == key; });

    const auto same_endpoint = [&endpoint](const value_type &peer) {
      return Same(peer.second, endpoint);
    };
    if (static_cast<size_t>(std::ranges::count_if(
            this->peers_, same_endpoint)) >= PerEndpoint) {
      this->peers_.erase(std::ranges::find_if(this->peers_, same_endpoint));
    }
    if (this->peers_.size() >= Capacity) {
      return false;
    }
    this->peers_.emplace_back(std::move(key), endpoint);
    return true;
  }

  void remove_endpoint(const Endpoint &endpoint) {
    std::erase_if(this->peers_, [&endpoint](const value_type &peer) {
      return Same(peer.second, endpoint);
    });
  }

  // Oldest first
  [[nodiscard]] const std::vector<value_type> &peers() const {
    return this->peers_;
  }

private:
  std::vector<value_type> peers_{};
};
} // namespace utils

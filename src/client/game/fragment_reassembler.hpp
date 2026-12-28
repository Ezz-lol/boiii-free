#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <list>
#include <string>
#include <utility>
#include <vector>

// Platform-neutral and free of game types, so it can be tested on its own. See
// tests/fragment_reassembler_test.cpp
namespace game::fragment_handler {
// Largest payload the sending side puts in one fragment
constexpr size_t MAX_FRAGMENT_SIZE = 0x400;
constexpr size_t MAX_FRAGMENTS = 100;

// Sender addresses can be faked, so every limit below also has a global
// counterpart that doesn't depend on them
constexpr size_t MAX_SENDERS = 64;
// A host sends a joining player one packet per connected player
constexpr size_t MAX_PACKETS_PER_SENDER = 32;
constexpr size_t MAX_BYTES_PER_SENDER = 512 * 1024;
constexpr size_t MAX_TOTAL_BYTES = 4 * 1024 * 1024;

constexpr std::chrono::seconds FRAGMENT_TIMEOUT{5};

// Not thread-safe. `Address` only has to be copyable and equality comparable.
template <typename Address> class reassembler {
public:
  using time_point = std::chrono::steady_clock::time_point;

  // Returns true and sets `final_packet` once every fragment has arrived.
  // `now` must not go backwards between calls.
  bool add(const Address &address, const uint64_t id, const size_t count,
           const size_t index, std::string data, const time_point now,
           std::string &final_packet) {
    if (count == 0 || count > MAX_FRAGMENTS || index >= count || data.empty() ||
        data.size() > MAX_FRAGMENT_SIZE) {
      return false;
    }

    if (count == 1) {
      final_packet = std::move(data);
      return true;
    }

    this->clean(now);

    sender &from = this->get_sender(address);
    packet &target = this->get_packet(from, id, count, now);

    // An empty slot is one that hasn't arrived, as empty fragments are refused
    if (target.fragments.size() != count || !target.fragments[index].empty()) {
      return false;
    }

    if (target.received + 1 < count) {
      this->make_room(from, target, data.size());
      this->charge(from, target, data.size());
      target.fragments[index] = std::move(data);
      ++target.received;
      return false;
    }

    target.fragments[index] = std::move(data);

    final_packet.clear();
    for (const std::string &fragment : target.fragments) {
      final_packet.append(fragment);
    }

    this->erase_packet(from, target);
    return true;
  }

  void clean(const time_point now) {
    for (auto i = this->senders_.begin(); i != this->senders_.end();) {
      // Packets are kept in order of arrival, so the oldest is at the front
      while (!i->packets.empty() &&
             now - i->packets.front().insertion_time > FRAGMENT_TIMEOUT) {
        this->erase_packet(*i, i->packets.front());
      }

      i = i->packets.empty() ? this->senders_.erase(i) : std::next(i);
    }
  }

  [[nodiscard]] size_t sender_count() const { return this->senders_.size(); }

  [[nodiscard]] size_t packet_count() const {
    size_t result = 0;
    for (const sender &entry : this->senders_) {
      result += entry.packets.size();
    }
    return result;
  }

  [[nodiscard]] size_t total_bytes() const { return this->total_bytes_; }

private:
  struct packet {
    uint64_t id;
    time_point insertion_time;
    // Orders packets that arrived at the same time
    uint64_t sequence;
    size_t received{0};
    // Includes the slots, so that many tiny fragments aren't free
    size_t bytes{0};
    std::vector<std::string> fragments;
  };

  struct sender {
    Address address;
    size_t bytes{0};
    std::list<packet> packets{};
  };

  static constexpr size_t slot_bytes(const size_t count) {
    return count * sizeof(std::string);
  }

  void charge(sender &from, packet &target, const size_t bytes) {
    target.bytes += bytes;
    from.bytes += bytes;
    this->total_bytes_ += bytes;
  }

  void erase_packet(sender &from, const packet &target) {
    from.bytes -= target.bytes;
    this->total_bytes_ -= target.bytes;
    from.packets.remove_if(
        [&target](const packet &entry) { return &entry == &target; });
  }

  sender &get_sender(const Address &address) {
    const auto existing =
        std::ranges::find_if(this->senders_, [&address](const sender &entry) {
          return entry.address == address;
        });
    if (existing != this->senders_.end()) {
      return *existing;
    }

    if (this->senders_.size() >= MAX_SENDERS) {
      // add() has just cleaned, so every sender has at least one packet
      const auto oldest =
          std::ranges::min_element(this->senders_, {}, [](const sender &entry) {
            return entry.packets.front().sequence;
          });
      this->total_bytes_ -= oldest->bytes;
      this->senders_.erase(oldest);
    }

    return this->senders_.emplace_back(sender{.address = address});
  }

  packet &get_packet(sender &from, const uint64_t id, const size_t count,
                     const time_point now) {
    const auto existing = std::ranges::find_if(
        from.packets, [id](const packet &entry) { return entry.id == id; });
    if (existing != from.packets.end()) {
      return *existing;
    }

    if (from.packets.size() >= MAX_PACKETS_PER_SENDER) {
      this->erase_packet(from, from.packets.front());
    }

    packet &added = from.packets.emplace_back(
        packet{.id = id,
               .insertion_time = now,
               .sequence = ++this->last_sequence_,
               .fragments = std::vector<std::string>(count)});
    this->make_room(from, added, slot_bytes(count));
    this->charge(from, added, slot_bytes(count));
    return added;
  }

  // Drops the oldest packets, but never `keep`, until `bytes` more would fit
  void make_room(sender &from, const packet &keep, const size_t bytes) {
    // One packet has to fit on its own, or making room for it couldn't finish
    static_assert(slot_bytes(MAX_FRAGMENTS) +
                      MAX_FRAGMENTS * MAX_FRAGMENT_SIZE <=
                  MAX_BYTES_PER_SENDER);
    static_assert(MAX_BYTES_PER_SENDER <= MAX_TOTAL_BYTES);

    while (from.bytes + bytes > MAX_BYTES_PER_SENDER) {
      const packet &front = from.packets.front();
      this->erase_packet(
          from, &front == &keep ? *std::next(from.packets.begin()) : front);
    }

    while (this->total_bytes_ + bytes > MAX_TOTAL_BYTES) {
      sender *owner = nullptr;
      const packet *oldest = nullptr;
      for (sender &entry : this->senders_) {
        for (const packet &candidate : entry.packets) {
          if (&candidate == &keep) {
            continue;
          }
          if (oldest == nullptr || candidate.sequence < oldest->sequence) {
            owner = &entry;
            oldest = &candidate;
          }
          break;
        }
      }

      this->erase_packet(*owner, *oldest);
    }
  }

  // Few enough of either that scanning beats hashing addresses and IDs that a
  // peer picked
  std::list<sender> senders_{};
  size_t total_bytes_{0};
  uint64_t last_sequence_{0};
};
} // namespace game::fragment_handler

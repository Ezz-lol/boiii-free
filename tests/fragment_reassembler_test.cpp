// Run from the repository root (g++ works too):
// clang-format off
// clang++ -std=c++20 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all -Isrc/client tests/fragment_reassembler_test.cpp -o /tmp/fragment_test && /tmp/fragment_test
// clang-format on

#include <game/fragment_reassembler.hpp>

#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <random>

using namespace game::fragment_handler;
using namespace std::chrono_literals;

namespace {
using store = reassembler<uint64_t>;
using time_point = store::time_point;

constexpr time_point START{1h};

#define CHECK(condition)                                                       \
  do {                                                                         \
    if (!(condition)) {                                                        \
      std::fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__,          \
                   #condition);                                                \
      std::exit(1);                                                            \
    }                                                                          \
  } while (false)

std::string make_data(const size_t size, const uint32_t seed) {
  std::mt19937 random(seed);
  std::string result(size, '\0');
  for (char &c : result) {
    c = static_cast<char>(random());
  }
  return result;
}

// Splits the way fragment_data in fragment_handler.cpp does
std::vector<std::string> split(const std::string &data) {
  std::vector<std::string> result{};
  for (size_t i = 0; i < data.size(); i += MAX_FRAGMENT_SIZE) {
    result.push_back(data.substr(i, MAX_FRAGMENT_SIZE));
  }
  return result;
}

void check_limits(const store &s) {
  CHECK(s.sender_count() <= MAX_SENDERS);
  CHECK(s.packet_count() <= MAX_SENDERS * MAX_PACKETS_PER_SENDER);
  CHECK(s.total_bytes() <= MAX_TOTAL_BYTES);
}

void sizes_round_trip() {
  const size_t max = MAX_FRAGMENTS * MAX_FRAGMENT_SIZE;
  for (const size_t size : {size_t{1}, MAX_FRAGMENT_SIZE - 1, MAX_FRAGMENT_SIZE,
                            MAX_FRAGMENT_SIZE + 1, max - 1, max}) {
    const std::string data = make_data(size, 1);
    const std::vector<std::string> fragments = split(data);
    std::vector<size_t> order(fragments.size());
    std::iota(order.begin(), order.end(), size_t{0});

    std::mt19937 random(2);
    for (int round = 0; round < 3; ++round) {
      store s{};
      std::string out{};
      for (size_t i = 0; i < order.size(); ++i) {
        const bool done = s.add(1, 7, order.size(), order[i],
                                fragments[order[i]], START, out);
        CHECK(done == (i + 1 == order.size()));
      }
      CHECK(out == data);
      CHECK(s.packet_count() == 0 && s.total_bytes() == 0);
      std::shuffle(order.begin(), order.end(), random);
    }
  }
}

void invalid_fragments_are_refused() {
  store s{};
  std::string out = "untouched";
  CHECK(!s.add(1, 1, 0, 0, "x", START, out));
  CHECK(!s.add(1, 1, 1, 1, "x", START, out));
  CHECK(!s.add(1, 1, 2, 2, "x", START, out)); // used to be accepted
  CHECK(!s.add(1, 1, 2, 0xFFFFFFFF, "x", START, out));
  CHECK(!s.add(1, 1, MAX_FRAGMENTS + 1, 0, "x", START, out));
  CHECK(!s.add(1, 1, 0xFFFFFFFF, 0, "x", START, out));
  CHECK(!s.add(1, 1, 2, 0, "", START, out));
  CHECK(!s.add(1, 1, 1, 0, "", START, out));
  CHECK(
      !s.add(1, 1, 2, 0, std::string(MAX_FRAGMENT_SIZE + 1, 'x'), START, out));
  CHECK(s.sender_count() == 0 && s.total_bytes() == 0 && out == "untouched");
}

void index_equal_to_count_does_not_complete_a_packet() {
  store s{};
  std::string out{};
  CHECK(!s.add(1, 1, 3, 0, "a", START, out));
  CHECK(!s.add(1, 1, 3, 3, "z", START, out));
  CHECK(!s.add(1, 1, 3, 1, "b", START, out));
  CHECK(s.add(1, 1, 3, 2, "c", START, out));
  CHECK(out == "abc");
}

void duplicates_do_not_grow_or_complete() {
  store s{};
  std::string out{};
  CHECK(!s.add(1, 1, 3, 0, "a", START, out));
  const size_t bytes = s.total_bytes();
  for (int i = 0; i < 1000; ++i) {
    CHECK(!s.add(1, 1, 3, 0, std::string(MAX_FRAGMENT_SIZE, 'x'), START, out));
  }
  CHECK(s.total_bytes() == bytes && s.packet_count() == 1);
  CHECK(!s.add(1, 1, 3, 2, "c", START, out));
  CHECK(!s.add(1, 1, 3, 2, "x", START, out));
  CHECK(s.add(1, 1, 3, 1, "b", START, out));
  CHECK(out == "abc");
}

void inconsistent_counts_are_refused() {
  store s{};
  std::string out{};
  CHECK(!s.add(1, 1, 3, 0, "a", START, out));
  const size_t bytes = s.total_bytes();
  CHECK(!s.add(1, 1, 2, 1, "x", START, out));
  CHECK(!s.add(1, 1, MAX_FRAGMENTS, 99, "x", START, out));
  CHECK(s.total_bytes() == bytes && s.packet_count() == 1);
  CHECK(!s.add(1, 1, 3, 1, "b", START, out));
  CHECK(s.add(1, 1, 3, 2, "c", START, out));
  CHECK(out == "abc");
}

void senders_and_ids_do_not_mix() {
  store s{};
  std::string out{};
  CHECK(!s.add(1, 1, 2, 0, "a", START, out));
  CHECK(!s.add(2, 1, 2, 1, "B", START, out));
  CHECK(!s.add(1, 2, 2, 1, "Z", START, out));
  CHECK(s.add(1, 1, 2, 1, "b", START, out) && out == "ab");
  CHECK(s.add(2, 1, 2, 0, "A", START, out) && out == "AB");
}

void old_packets_expire() {
  store s{};
  std::string out{};
  CHECK(!s.add(1, 1, 2, 0, "a", START, out));
  s.clean(START + FRAGMENT_TIMEOUT);
  CHECK(s.packet_count() == 1);
  s.clean(START + FRAGMENT_TIMEOUT + 1ns);
  CHECK(s.sender_count() == 0 && s.total_bytes() == 0);

  // Without waiting for clean() too
  CHECK(!s.add(1, 1, 2, 0, "a", START, out));
  CHECK(!s.add(1, 1, 2, 1, "b", START + 6s, out));
  CHECK(s.packet_count() == 1);
}

void faked_senders_stay_bounded_and_evict_oldest() {
  store s{};
  std::string out{};
  for (uint64_t i = 0; i < 100000; ++i) {
    CHECK(!s.add(i, i, MAX_FRAGMENTS, 0, std::string(MAX_FRAGMENT_SIZE, 'x'),
                 START, out));
    check_limits(s);
  }
  CHECK(s.sender_count() == MAX_SENDERS);

  // The newest survive, the one before them is gone
  const uint64_t oldest = 100000 - MAX_SENDERS;
  store t{};
  for (uint64_t i = 0; i < 100000; ++i) {
    CHECK(!t.add(i, 1, 2, 0, "a", START, out));
  }
  CHECK(t.add(oldest, 1, 2, 1, "b", START, out) && out == "ab");
  CHECK(!t.add(oldest - 1, 1, 2, 1, "b", START, out));
}

void one_sender_only_evicts_itself() {
  store s{};
  std::string out{};
  CHECK(!s.add(1, 1, 2, 0, "a", START, out));

  // Incomplete packets, each as large as it can be
  for (uint64_t id = 0; id < 200; ++id) {
    for (size_t i = 0; i + 1 < MAX_FRAGMENTS; ++i) {
      CHECK(!s.add(2, id, MAX_FRAGMENTS, i, std::string(MAX_FRAGMENT_SIZE, 'x'),
                   START, out));
      CHECK(s.total_bytes() <= MAX_BYTES_PER_SENDER + 1024);
    }
  }

  // Many tiny ones
  for (uint64_t id = 0; id < 10000; ++id) {
    CHECK(!s.add(2, id, MAX_FRAGMENTS, 0, "x", START, out));
    CHECK(s.packet_count() <= MAX_PACKETS_PER_SENDER + 1);
  }

  CHECK(s.add(1, 1, 2, 1, "b", START, out) && out == "ab");
}

void total_limit_evicts_the_oldest_packet() {
  store s{};
  std::string out{};
  CHECK(!s.add(0, 1, 2, 0, "a", START, out));
  for (uint64_t sender = 1; sender < MAX_SENDERS; ++sender) {
    for (size_t i = 0; i + 1 < MAX_FRAGMENTS; ++i) {
      CHECK(!s.add(sender, 1, MAX_FRAGMENTS, i,
                   std::string(MAX_FRAGMENT_SIZE, 'x'), START, out));
      check_limits(s);
    }
  }
  CHECK(!s.add(0, 1, 2, 1, "b", START, out));

  // The packet being received isn't the one dropped, so it still completes
  const std::string last(MAX_FRAGMENT_SIZE, 'x');
  CHECK(s.add(MAX_SENDERS - 1, 1, MAX_FRAGMENTS, MAX_FRAGMENTS - 1, last, START,
              out));
  CHECK(out.size() == MAX_FRAGMENTS * MAX_FRAGMENT_SIZE);
}

// A host sends a joining player everyone's profile at once, and the last
// fragment of each may be the one still missing
void full_lobby_of_profiles_fits() {
  constexpr uint64_t PLAYERS = 18;
  store s{};
  std::string out{};
  std::vector<std::string> profiles{};
  for (uint32_t id = 0; id < PLAYERS; ++id) {
    profiles.push_back(make_data(20 * 1024, id));
    const std::vector<std::string> fragments = split(profiles.back());
    for (size_t i = 0; i + 1 < fragments.size(); ++i) {
      CHECK(!s.add(1, id, fragments.size(), i, fragments[i], START, out));
    }
  }
  for (uint32_t id = 0; id < PLAYERS; ++id) {
    const std::vector<std::string> fragments = split(profiles[id]);
    CHECK(s.add(1, id, fragments.size(), fragments.size() - 1, fragments.back(),
                START, out));
    CHECK(out == profiles[id]);
  }
  s.clean(START);
  CHECK(s.sender_count() == 0 && s.total_bytes() == 0);
}

void random_input_stays_bounded() {
  std::mt19937 random(3);
  const auto pick = [&random](const size_t limit) { return random() % limit; };

  store s{};
  time_point now = START;
  size_t completed = 0;
  for (int i = 0; i < 300000; ++i) {
    const size_t count = pick(4) != 0 ? pick(5) : pick(MAX_FRAGMENTS + 3);
    std::string out{};
    const bool done =
        s.add(pick(200), pick(60), count, pick(count + 2),
              std::string(pick(MAX_FRAGMENT_SIZE + 2), 'x'), now, out);
    CHECK(done == !out.empty());
    CHECK(out.size() <= MAX_FRAGMENTS * MAX_FRAGMENT_SIZE);
    completed += done;
    check_limits(s);
    now += std::chrono::microseconds(pick(3000));
  }
  CHECK(completed > 0);

  s.clean(now + 1h);
  CHECK(s.sender_count() == 0 && s.total_bytes() == 0);
}
} // namespace

int main() {
  sizes_round_trip();
  invalid_fragments_are_refused();
  index_equal_to_count_does_not_complete_a_packet();
  duplicates_do_not_grow_or_complete();
  inconsistent_counts_are_refused();
  senders_and_ids_do_not_mix();
  old_packets_expire();
  faked_senders_stay_bounded_and_evict_oldest();
  one_sender_only_evicts_itself();
  total_limit_evicts_the_oldest_packet();
  full_lobby_of_profiles_fits();
  random_input_stays_bounded();
  std::puts("All fragment reassembler tests passed");
}

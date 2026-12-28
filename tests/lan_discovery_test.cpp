// Run from the repository root:
// clang-format off
// g++ -std=c++23 -Wall -Wextra -fsanitize=address,undefined -Isrc/common tests/lan_discovery_test.cpp -o /tmp/lan_discovery_test && /tmp/lan_discovery_test
// clang-format on

#include <utils/lan_discovery.hpp>

#include <cstdio>
#include <random>
#include <string>

namespace {
using namespace utils::lan_discovery;
using namespace std::chrono_literals;

constexpr uint32_t HOST = 0xC0A80005; // 192.168.0.5
constexpr uint16_t PORT = 27017;

int failures = 0;

void check(const bool passed, const char *what) {
  if (!passed) {
    std::printf("FAIL: %s\n", what);
    ++failures;
  }
}

void fill(void *data, const size_t size) {
  static std::random_device random;
  auto *bytes = static_cast<uint8_t *>(data);
  for (size_t i = 0; i < size; ++i) {
    bytes[i] = static_cast<uint8_t>(random());
  }
}

std::string reply_to(const std::string &challenge,
                     const std::string &extra = {}) {
  // The first of two equal keys counts, so extra can replace what follows
  return "\\challenge\\" + challenge + extra +
         "\\gamename\\T7\\hostname\\My game\\mapname\\mp_nuketown_x"
         "\\gametype\\tdm\\clients\\4\\bots\\1\\sv_maxclients\\18"
         "\\playmode\\1\\sub_protocol\\1\\xuid\\1A2B\\isPrivate\\1"
         "\\dedicated\\0\\description\\";
}

std::optional<server> read(const std::string &extra) {
  const std::string reply = reply_to("x", extra);
  return read_server(
      [&reply](const std::string_view key) { return field(reply, key); });
}

void test_challenges() {
  check(is_valid_challenge("0011AAFF99887766"), "a join's challenge is valid");
  check(!is_scan_challenge("0011AAFF99887766"), "and doesn't belong to a scan");
  check(!is_valid_challenge(""), "an empty challenge isn't valid");
  check(is_valid_challenge(std::string(64, 'a')), "64 characters are");
  check(!is_valid_challenge(std::string(65, 'a')), "65 aren't");
  check(!is_valid_challenge("a\\mapname\\b"), "a challenge can't add fields");
  check(!is_valid_challenge(std::string("a\0b", 3)), "or hold a NUL");
  check(!is_valid_challenge("a\nb"), "or a new line");

  scan s;
  check(s.begin(scan::time_point{1s}, fill), "the first scan starts");
  const std::string first = s.challenge();
  check(first.size() == 36 && is_valid_challenge(first), "hosts accept it");
  check(is_scan_challenge(first), "and see that it is a scan");
  check(!s.begin(scan::time_point{1s} + 2999ms, fill), "scans are limited");
  check(s.challenge() == first, "a refused scan changes nothing");
  check(s.begin(scan::time_point{4s}, fill), "the next one starts later");
  check(s.challenge() != first, "with a new challenge");
}

void test_requests() {
  const request_gate::time_point now{10s};
  const std::string scan_challenge = "lan-00112233445566778899aabbccddeeff";
  const std::string join_challenge = "0011223344556677";

  {
    request_gate g;
    check(g.may_answer(HOST, scan_challenge, true, now), "scans are answered");
    check(!g.may_answer(HOST, scan_challenge, false, now),
          "unless that is turned off");
    check(g.may_answer(HOST, join_challenge, false, now),
          "which doesn't stop joins by address");
    check(!g.may_answer(0x08080808, scan_challenge, true, now) &&
              !g.may_answer(0x08080808, join_challenge, true, now),
          "public addresses get no answer");
    check(!g.may_answer(HOST, "", true, now) &&
              !g.may_answer(HOST, "a\\b", true, now),
          "neither do invalid challenges");
  }

  {
    request_gate g;
    size_t answered = 0;
    for (uint32_t i = 0; i < 100'000; ++i) {
      answered += g.may_answer(HOST + 1 + i % 5000, scan_challenge, true, now);
    }
    check(answered == 20, "scans are limited in total");
    check(g.may_answer(HOST, join_challenge, true, now),
          "a flood of scans doesn't stop a join");
  }

  {
    request_gate g;
    size_t answered = 0;
    for (int i = 0; i < 100'000; ++i) {
      answered += g.may_answer(HOST + 1, join_challenge, true, now);
    }
    check(answered == 10, "one address is limited");
    check(g.may_answer(HOST, join_challenge, true, now),
          "and doesn't stop another from joining");
  }
}

void test_fields() {
  check(field("\\a\\1\\b\\2", "b") == "2", "finds a value");
  check(field("a\\1\\b\\2", "a") == "1", "the first \\ is optional");
  check(field("\\a\\1\\a\\2", "a") == "1", "the first key counts");
  check(field("\\a\\b\\b\\2", "b") == "2", "a value isn't taken for a key");
  check(field("\\a\\\\b\\2", "b") == "2", "empty values are skipped");
  for (const char *text : {"", "\\", "\\\\", "\\a", "\\a\\", "\\x\\1\\a"}) {
    check(field(text, "a").empty(), "an incomplete string has no value");
  }
}

void test_replies() {
  const scan::time_point start{10s};
  scan s;
  check(!s.accept(HOST, PORT, reply_to(""), start), "no scan, no replies");
  check(s.begin(start, fill), "the scan starts");
  const std::string good = reply_to(s.challenge());

  check(!s.accept(HOST, PORT, reply_to("lan-0"), start), "wrong challenge");
  check(!s.accept(HOST, PORT, reply_to(""), start), "empty challenge");
  check(!s.accept(HOST, PORT, "\\gamename\\T7", start), "no challenge");
  check(!s.accept(HOST, PORT, "", start), "empty reply");
  check(!s.accept(HOST, PORT, reply_to(s.challenge() + "0"), start),
        "longer challenge");
  check(!s.accept(HOST, PORT, reply_to(s.challenge().substr(0, 35)), start),
        "shorter challenge");

  check(!s.accept(0x08080808, PORT, good, start), "public address");
  check(!s.accept(0x64400001, PORT, good, start), "VPN address");
  check(!s.accept(0xFFFFFFFF, PORT, good, start), "broadcast address");
  check(!s.accept(0x7F000001, PORT, good, start), "loopback");
  check(!s.accept(0x0500A8C0, PORT, good, start),
        "address in wrong byte order");
  check(!s.accept(HOST, 1023, good, start), "reserved port");

  check(!s.accept(HOST, PORT, good, start - 1ms), "before the scan");
  check(!s.accept(HOST, PORT, good, start + scan::WINDOW), "too late");
  check(
      !s.accept(HOST, PORT,
                good + std::string(scan::MAX_REPLY_SIZE + 1 - good.size(), 'x'),
                start),
      "too long");
  check(!s.accept(HOST, PORT, reply_to(s.challenge(), "\\gamename\\X"), start),
        "another game");

  // None of the above used up anything
  const auto found = s.accept(HOST, PORT, good, start + 1999ms);
  check(found && found->name == "My game", "a good reply counts");
  check(s.elapsed(start + 1999ms) == 1999ms, "its ping is known");
  check(!s.accept(HOST, PORT, good, start + 1999ms), "but only once");

  check(s.begin(start + 3s, fill), "the next scan starts");
  check(!s.accept(HOST, PORT, good, start + 3s), "old replies don't count");
  check(s.accept(HOST, PORT, reply_to(s.challenge()), start + 3s).has_value(),
        "the same server is found again");
}

void test_caps() {
  const scan::time_point start{10s};
  scan s;
  check(s.begin(start, fill), "the scan starts");
  const std::string good = reply_to(s.challenge());

  size_t from_one = 0;
  for (uint16_t port = 2000; port < 3000; ++port) {
    from_one += s.accept(HOST, port, good, start) ? 1 : 0;
  }
  check(from_one == scan::MAX_SERVERS_PER_IP, "one PC can't fill the list");
  check(s.accept(HOST + 1, PORT, good, start).has_value(),
        "others still get in");

  size_t total = from_one + 1;
  for (uint32_t ip = HOST + 2; ip < HOST + 5000; ++ip) {
    total += s.accept(ip, PORT, good, start) ? 1 : 0;
  }
  check(total == scan::MAX_SERVERS, "the list has an end");
}

void test_server_fields() {
  const auto plain = read("");
  check(plain && plain->map == "mp_nuketown_x" && plain->game_type == "tdm" &&
            plain->clients == 4 && plain->bots == 1 &&
            plain->max_clients == 18 && plain->play_mode == 1 &&
            plain->sub_protocol == 1 && plain->xuid == 0x1A2B &&
            plain->password && !plain->dedicated && !plain->hardcore,
        "an ordinary reply is read");

  const auto name = [](const std::string &value) {
    const auto result = read("\\hostname\\" + value);
    return result ? result->name : std::string{"(refused)"};
  };
  check(name("^1Red^7 [EU] #1") == "Red [EU] #1", "colours go");
  check(name("a\r\n\x1b[31mb\x7f") == "a[31mb", "control characters go");
  check(name(std::string("a\0b", 3)) == "ab", "NUL goes");
  check(name("[{+attack}]$white%s%n&&1\";quit") == "[+attack]whitesn1quit",
        "markup, placeholders and quotes go");
  check(name("{^{1") == "1", "no colour code appears once others are gone");
  check(name(std::string(1500, 'x')).size() == 63, "a long name is cut");
  check(name("") == "Unnamed server", "an empty name is replaced");
  check(name("^1^2 \xE2\x80\xAE") == "Unnamed server", "an unreadable one too");

  check(read("\\description\\" + std::string(1500, 'x'))->description.size() ==
            63,
        "a long description is cut");
  check(read("\\modName\\" + std::string(1500, 'x'))->mod_name.size() == 63,
        "a long mod name is cut");

  check(!read("\\mapname\\"), "a map is needed");
  check(!read("\\mapname\\mp_x;quit"), "a map name is only a name");
  check(!read("\\mapname\\../../x"), "not a path");
  check(!read("\\mapname\\" + std::string(64, 'x')), "and short");
  check(!read("\\gametype\\"), "a game type is needed");
  check(!read("\\gametype\\^1tdm"), "a game type is only a name");
  check(!read("\\gametype\\" + std::string(32, 'x')), "and short");

  for (const char *number : {"", "-1", "65", "4x", " 4", "+4", "0x4", "4.0",
                             "99999999999999999999"}) {
    const auto result = read("\\clients\\" + std::string{number});
    check(result && result->clients == 0 && result->bots == 0,
          "a player count out of range is 0");
  }
  check(read("\\bots\\60")->bots == 4, "no more bots than players");
  check(read("\\playmode\\3")->play_mode == -1, "an unknown mode is no mode");
  check(read("\\sub_protocol\\x")->sub_protocol == -1, "nor a version");
  check(read("\\rounds_played\\-5")->rounds == 0, "rounds aren't negative");
  check(read("\\xuid\\11112222333344445")->xuid == 0, "an XUID has 64 bits");
}
} // namespace

int main() {
  test_challenges();
  test_requests();
  test_fields();
  test_replies();
  test_caps();
  test_server_fields();

  std::printf(failures ? "%d failure(s)\n" : "All passed\n", failures);
  return failures != 0;
}

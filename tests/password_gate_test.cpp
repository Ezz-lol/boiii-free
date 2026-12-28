// Run from the repository root, with the libtomcrypt submodule fetched:
// sh tests/password_gate_test.sh

#include <utils/password_gate.hpp>

#include <cstdio>
#include <initializer_list>
#include <set>
#include <string>

using namespace utils::password_gate;
namespace hmac = utils::cryptography::hmac_sha256;
using namespace std::chrono_literals;

namespace {
int failures = 0;

#define CHECK(condition)                                                       \
  do {                                                                         \
    if (!(condition)) {                                                        \
      std::printf("FAIL: line %d: %s\n", __LINE__, #condition);                \
      ++failures;                                                              \
    }                                                                          \
  } while (false)

std::string mac(const std::string &key, const std::string &data) {
  const auto digest = hmac::compute(
      {reinterpret_cast<const uint8_t *>(data.data()), data.size()}, key);
  return digest ? to_hex(*digest) : "none";
}

void test_rfc_4231() {
  CHECK(mac(std::string(20, '\x0b'), "Hi There") ==
        "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
  CHECK(mac("Jefe", "what do ya want for nothing?") ==
        "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
  CHECK(mac(std::string(20, '\xaa'), std::string(50, '\xdd')) ==
        "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe");
  std::string counting;
  for (char c = 1; c <= 25; ++c) {
    counting.push_back(c);
  }
  CHECK(mac(counting, std::string(50, '\xcd')) ==
        "82558a389a443c0ea4cc819899f2083a85f0faa3e578f8077a2e3ff46729665b");
  CHECK(mac(std::string(20, '\x0c'), "Test With Truncation").substr(0, 32) ==
        "a3b6167473100ee06e0c796c2955552b");
  CHECK(mac(std::string(131, '\xaa'),
            "Test Using Larger Than Block-Size Key - Hash Key First") ==
        "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
  CHECK(mac(std::string(131, '\xaa'),
            "This is a test using a larger than block-size key and a larger "
            "than block-size data. The key needs to be hashed before being "
            "used by the HMAC algorithm.") ==
        "9b09ffa71b942fcb27635fbcd5b0e944bfdc63644f0713938a7f51535c3a35e2");
  CHECK(mac("", "data") == "none");
}

void test_equal() {
  const hmac::digest a{1, 2, 3};
  CHECK(hmac::equal(a, a));
  for (size_t i = 0; i < a.size(); ++i) {
    hmac::digest b = a;
    b[i] ^= 0x80;
    CHECK(!hmac::equal(a, b));
  }
}

void test_hex() {
  const nonce value{0x00, 0x7f, 0xff, 0xa0};
  nonce parsed{};
  CHECK(from_hex(to_hex(value), parsed) && parsed == value);
  std::string text(NONCE_SIZE * 2, '0');
  CHECK(from_hex(text, parsed));
  CHECK(!from_hex(text + "00", parsed));
  CHECK(!from_hex(text.substr(1), parsed));
  CHECK(!from_hex("", parsed));
  for (const char bad : {'g', ' ', '-', '+', 'x', '\0'}) {
    for (const size_t position : {size_t{0}, text.size() - 1}) {
      std::string broken = text;
      broken[position] = bad;
      CHECK(!from_hex(broken, parsed));
    }
  }
}

constexpr endpoint HOST{0xC0A80105, 27017};
constexpr endpoint CLIENT{0xC0A80106, 27018};
constexpr nonce NONCE{1, 2, 3};
const clock::time_point START = clock::now();

void test_proof_binding() {
  const challenge asked{9, 8, 7};
  const auto base = make_proof("secret", NONCE, asked, HOST);
  CHECK(base.has_value());
  CHECK(make_proof("secret", NONCE, asked, HOST) == base);
  CHECK(make_proof("Secret", NONCE, asked, HOST) != base);
  CHECK(make_proof("secret", nonce{1}, asked, HOST) != base);
  CHECK(make_proof("secret", NONCE, challenge{9}, HOST) != base);
  CHECK(make_proof("secret", NONCE, asked, {HOST.ip + 1, HOST.port}) != base);
  CHECK(make_proof("secret", NONCE, asked, {HOST.ip, 27016}) != base);
  CHECK(!make_proof("", NONCE, asked, HOST).has_value());
  // The proof is not just the HMAC of the challenge
  CHECK(hmac::compute(asked, "secret") != base);
}

// Runs the whole exchange with the password the client typed
bool join(gate &host, const std::string &password,
          const endpoint &client = CLIENT,
          const clock::time_point now = START) {
  const auto asked = host.issue(client, NONCE, now);
  if (!asked) {
    return false;
  }
  const auto answer = make_proof(password, NONCE, *asked, HOST);
  return answer && host.verify(client, HOST, *answer, now);
}

void test_join() {
  gate host;
  CHECK(!host.issue(CLIENT, NONCE, START)); // No password, nothing to prove
  CHECK(!host.verify(CLIENT, HOST, proof{}, START));

  host.set_password("secret");
  CHECK(!host.is_admitted(CLIENT, START));
  CHECK(!join(host, "wrong"));
  CHECK(!host.is_admitted(CLIENT, START));
  CHECK(join(host, "secret"));
  CHECK(host.is_admitted(CLIENT, START));
  CHECK(!host.is_admitted({CLIENT.ip, CLIENT.port + 1}, START));
  CHECK(!host.is_admitted({CLIENT.ip + 1, CLIENT.port}, START));

  host.set_password("secret"); // Unchanged, so nobody is forgotten
  CHECK(host.is_admitted(CLIENT, START));
  host.set_password("other");
  CHECK(!host.is_admitted(CLIENT, START));
  CHECK(join(host, "other"));
  host.set_password("");
  CHECK(!host.is_admitted(CLIENT, START));
}

void test_challenge_rules() {
  gate host;
  host.set_password("secret");

  const auto asked = host.issue(CLIENT, NONCE, START);
  CHECK(asked.has_value());
  CHECK(host.has_challenge(CLIENT, START));
  CHECK(host.issue(CLIENT, NONCE, START) == asked); // A resent request
  const auto answer = make_proof("secret", NONCE, *asked, HOST);

  // Another address can't use it, and trying doesn't use it up
  CHECK(!host.verify({CLIENT.ip + 1, CLIENT.port}, HOST, *answer, START));
  CHECK(host.verify(CLIENT, HOST, *answer, START));
  // Single use, whether right or wrong
  CHECK(!host.has_challenge(CLIENT, START));
  CHECK(!host.verify(CLIENT, HOST, *answer, START));

  const endpoint second{CLIENT.ip, 5000};
  const auto next = host.issue(second, NONCE, START);
  CHECK(next.has_value() && next != asked);
  const auto good = make_proof("secret", NONCE, *next, HOST);
  CHECK(!host.verify(second, HOST, proof{}, START));
  CHECK(!host.verify(second, HOST, *good, START));

  // Relayed from a client that thought it was talking to another PC
  const auto relayed = host.issue(second, NONCE, START);
  const auto elsewhere =
      make_proof("secret", NONCE, *relayed, {HOST.ip + 9, HOST.port});
  CHECK(!host.verify(second, HOST, *elsewhere, START));

  // Expired
  const auto late = host.issue(second, NONCE, START);
  const auto late_proof = make_proof("secret", NONCE, *late, HOST);
  CHECK(!host.has_challenge(second, START + CHALLENGE_LIFETIME));
  CHECK(!host.verify(second, HOST, *late_proof, START + CHALLENGE_LIFETIME));

  // A new nonce replaces the old challenge
  const auto before = host.issue(second, NONCE, START);
  const auto after = host.issue(second, nonce{5}, START);
  CHECK(before && after && before != after);
  CHECK(!host.is_admitted(second, START));
}

void test_limits() {
  gate host;
  host.set_password("secret");
  for (uint32_t i = 0; i < MAX_CHALLENGES_PER_WINDOW; ++i) {
    // Changing port doesn't help
    CHECK(!join(host, "guess", {CLIENT.ip, static_cast<uint16_t>(2000 + i)}));
  }
  CHECK(!host.issue(CLIENT, NONCE, START));
  CHECK(!host.issue(CLIENT, NONCE, START + RATE_WINDOW - 1ms));
  CHECK(host.issue({CLIENT.ip + 1, 1}, NONCE, START).has_value());
  CHECK(join(host, "secret", CLIENT, START + RATE_WINDOW));

  gate flooded;
  flooded.set_password("secret");
  size_t issued = 0;
  for (uint32_t i = 0; i < 10000; ++i) {
    issued += flooded.issue({i, 1}, NONCE, START).has_value() ? 1 : 0;
  }
  CHECK(issued == MAX_PENDING);
  CHECK(flooded.issue({1, 2}, NONCE, START + CHALLENGE_LIFETIME).has_value());

  // Someone who was let in keeps their place while they keep being seen
  gate long_night;
  long_night.set_password("secret");
  CHECK(join(long_night, "secret"));
  clock::time_point now = START;
  for (int i = 0; i < 5; ++i) {
    now += ADMISSION_LIFETIME - 1s;
    CHECK(long_night.is_admitted(CLIENT, now));
  }
  CHECK(!long_night.is_admitted(CLIENT, now + ADMISSION_LIFETIME));

  gate full;
  full.set_password("secret");
  for (uint32_t i = 0; i <= MAX_ADMITTED; ++i) {
    CHECK(join(full, "secret", {i, 1}, START + i * 1s));
  }
  const clock::time_point end = START + MAX_ADMITTED * 1s;
  CHECK(!full.is_admitted({0, 1}, end)); // The oldest made room
  CHECK(full.is_admitted({1, 1}, end));
  CHECK(full.is_admitted({MAX_ADMITTED, 1}, end));
}

void test_random() {
  std::set<challenge> seen;
  for (int i = 0; i < 1000; ++i) {
    challenge value{};
    fill_random(value);
    seen.insert(value);
  }
  CHECK(seen.size() == 1000);
}
} // namespace

int main() {
  test_rfc_4231();
  test_equal();
  test_hex();
  test_proof_binding();
  test_join();
  test_challenge_rules();
  test_limits();
  test_random();
  std::printf(failures == 0 ? "All passed\n" : "%d failed\n", failures);
  return failures == 0 ? 0 : 1;
}

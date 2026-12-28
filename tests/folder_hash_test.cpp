// Built and run, together with the Python tests, from the repository root:
// sh tests/trust_test.sh

#include <utils/folder_hash.hpp>
#include <utils/trust_file.hpp>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

using namespace utils;

namespace {
void check(const bool ok, const char *what) {
  if (!ok) {
    std::fprintf(stderr, "FAILED: %s\n", what);
    std::exit(1);
  }
}

std::string line(const char digit, const std::string &rest) {
  return std::string(64, digit) + rest + "\n";
}

void test_trust_file() {
  const std::string header(trust_file::HEADER);
  const auto refused = [&](const std::string &text, const char *what) {
    check(!trust_file::parse(text), what);
  };

  const auto none = trust_file::parse(header);
  check(none && none->empty(), "a header alone trusts nothing");

  const auto two = trust_file::parse(header + line('a', " 12 My mod (v2)") +
                                     line('0', " 0 b"));
  check(two && two->size() == 2, "two entries");
  check((*two)[0].hash == std::string(64, 'a') && (*two)[0].size == 12 &&
            (*two)[0].label == "My mod (v2)",
        "fields");

  refused("", "empty file");
  refused("boiii-trusted-mods 2\n", "unknown version");
  refused("boiii-trusted-mods 1", "header without newline");
  refused("\xef\xbb\xbf" + header, "byte order mark");
  refused("boiii-trusted-mods 1\r\n" + line('a', " 1 x"), "CRLF header");
  refused(header + line('a', " 1 x\r"), "CRLF entry");
  refused(header + "\n", "blank line");
  refused(header + std::string(64, 'a') + " 1 x", "cut off last line");
  refused(header + line('A', " 1 x"), "uppercase hash");
  refused(header + line('g', " 1 x"), "not hex");
  refused(header + std::string(63, 'a') + " 1 x\n", "short hash");
  refused(header + std::string(65, 'a') + " 1 x\n", "long hash");
  refused(header + line('a', ""), "hash only");
  refused(header + line('a', " "), "no size");
  refused(header + line('a', " 1"), "no label");
  refused(header + line('a', " 1 "), "empty label");
  refused(header + line('a', " x y"), "size not a number");
  refused(header + line('a', " -1 y"), "negative size");
  refused(header + line('a', " +1 y"), "signed size");
  refused(header + line('a', " 01 y"), "leading zero");
  refused(header + line('a', " 1234567890123456 y"), "size too long");
  refused(header + line('a', "  1 y"), "two spaces");
  refused(header + line('a', " 1  y"), "label starts with a space");
  refused(header + line('a', " 1 y "), "label ends with a space");
  refused(header + line('a', " 1 y\ty"), "control character");
  refused(header + line('a', " 1 \xc3\xa9"), "label not ASCII");
  refused(header + line('a', std::string(" 1 y\0y", 6)), "zero byte");
  refused(header + line('a', " 1 " + std::string(81, 'y')), "long label");
  refused(header + line('a', " 1 x") + line('a', " 2 y"), "duplicate");
  refused(header + line('a', " 1 x") + "junk\n", "one bad line spoils all");

  std::string big = header;
  while (big.size() <= trust_file::MAX_SIZE) {
    big += line('a', " 1 x");
  }
  refused(big, "too big");
}

// Prints "<hash> <size>" the way `trust_mod.py hash` does
int hash_folder(const char *path) {
  std::string error;
  std::optional<folder_hash::folder> folder = folder_hash::list(path, error);
  if (!folder || !folder_hash::compute(*folder, error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  std::printf("%s %llu\n", folder_hash::to_hex(folder->hash).c_str(),
              static_cast<unsigned long long>(folder->total_size));
  return 0;
}

// Prints the entries the game would accept, one per line
int read_trust_file(const char *path) {
  std::ifstream file(path, std::ios::binary);
  const std::string text((std::istreambuf_iterator<char>(file)), {});
  const auto entries = trust_file::parse(text);
  if (!entries) {
    std::fprintf(stderr, "malformed\n");
    return 1;
  }
  for (const trust_file::entry &entry : *entries) {
    std::printf("%s %llu %s\n", entry.hash.c_str(),
                static_cast<unsigned long long>(entry.size),
                entry.label.c_str());
  }
  return 0;
}
} // namespace

int main(const int argc, char **argv) {
  if (argc == 3 && std::string(argv[1]) == "hash") {
    return hash_folder(argv[2]);
  }
  if (argc == 3 && std::string(argv[1]) == "read") {
    return read_trust_file(argv[2]);
  }
  test_trust_file();
  std::puts("trust file parser: all passed");
}

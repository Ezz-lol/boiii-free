#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include "nt.hpp"
#else
#include <fstream>
#endif

// One SHA-256 over every file in a folder. docs/trusting-mods.md holds the
// written format; scripts/trust_mod.py implements the same one. Change all
// three together, and VERSION_TAG with them.
namespace utils::folder_hash {
inline constexpr std::string_view VERSION_TAG = "boiii-folder-hash-v1\n";
inline constexpr size_t MAX_FILES = 100000;

using digest = std::array<uint8_t, 32>;

struct file_entry {
  // Relative to the folder, UTF-8, separated by '/', case as on disk
  std::string path;
  uint64_t size = 0;
  std::filesystem::file_time_type modified;
  digest hash{};

  // Everything but the hash, which a listing does not know
  [[nodiscard]] bool same_listing(const file_entry &other) const {
    return path == other.path && size == other.size &&
           modified == other.modified;
  }
};

struct folder {
  std::filesystem::path root;
  std::vector<file_entry> files; // Sorted by the bytes of path
  uint64_t total_size = 0;
  digest hash{};
};

// A file nobody can write, rename or delete while this object lives (Windows
// only; elsewhere it is an ordinary open file, enough for the tests)
class locked_file {
public:
  // Refuses links, reparse points, folders and devices
  static std::optional<locked_file> open(const std::filesystem::path &path,
                                         std::string &error);

  // Reads the whole file. nullopt if it is unreadable or not `size` bytes long
  std::optional<digest> hash(uint64_t size, std::string &error);

  // Where the open file really is, or nullopt if Windows cannot tell
  [[nodiscard]] std::optional<std::filesystem::path> final_path() const;

private:
  std::filesystem::path path_;
#ifdef _WIN32
  nt::handle<-1> file_;
#else
  std::ifstream file_;
#endif
};

// Names and sizes only; no file is opened. Fails on anything the format
// refuses.
std::optional<folder> list(const std::filesystem::path &root,
                           std::string &error);

// Fills in the hash of every listed file and of the folder
bool compute(folder &target, std::string &error);

std::string to_hex(const digest &hash);
} // namespace utils::folder_hash

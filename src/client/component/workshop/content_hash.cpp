#include <std_include.hpp>

#include "workshop.hpp"

#include <game/game.hpp>
#include <game/impl/ugc/ugc.hpp>
#include <game/utils.hpp>

#include <utils/cryptography.hpp>
#include <utils/string.hpp>

#include <chrono>
#include <fstream>
#include <mutex>
#include <unordered_map>

namespace workshop {
namespace {
constexpr size_t SAMPLE_SIZE = 64 * 1024;
constexpr std::chrono::seconds CACHE_TTL{30};

struct content_file {
  std::string name;
  std::filesystem::path path;
  uint64_t size{};
  std::filesystem::file_time_type written;

  auto operator<=>(const content_file &) const = default;
};

struct cached_content {
  content_info info;
  std::vector<content_file> files;
  std::chrono::steady_clock::time_point time;
};

std::mutex cache_mutex;
std::unordered_map<std::string, cached_content> cache;

std::string read_at(std::ifstream &file, const uint64_t offset,
                    const size_t length) {
  std::string data(length, '\0');
  file.seekg(static_cast<std::streamoff>(offset));
  file.read(data.data(), static_cast<std::streamsize>(length));
  data.resize(static_cast<size_t>(file.gcount()));
  return data;
}

std::vector<content_file> list_files(const std::filesystem::path &folder) {
  std::vector<content_file> files;
  std::error_code ec;
  for (std::filesystem::recursive_directory_iterator it(folder, ec), end;
       !ec && it != end; it.increment(ec)) {
    std::error_code file_ec;
    const std::string file_name =
        utils::string::to_lower(it->path().filename().string());
    if (!it->is_regular_file(file_ec) || file_name == "workshop.json" ||
        file_name == "manifest.json") {
      continue;
    }
    files.push_back(
        {utils::string::to_lower(
             it->path().lexically_relative(folder).generic_string()),
         it->path(), it->file_size(file_ec), it->last_write_time(file_ec)});
  }
  std::ranges::sort(files);
  return files;
}

content_info compute_content(const std::vector<content_file> &files) {
  if (files.empty()) {
    return {};
  }

  content_info info{};
  std::string digest;
  for (const content_file &entry : files) {
    std::ifstream file(entry.path, std::ios::binary);
    std::string sample = read_at(file, 0, SAMPLE_SIZE);
    if (entry.size > SAMPLE_SIZE) {
      sample += read_at(file, entry.size - SAMPLE_SIZE, SAMPLE_SIZE);
    }
    if (sample.size() >= 0x18 && sample.starts_with("TAff")) {
      uint64_t built{};
      std::memcpy(&built, sample.data() + 0x10, sizeof(built));
      info.built = std::max(info.built, built);
    }
    digest += entry.name + '\0' + std::to_string(entry.size) + '\0' +
              utils::cryptography::sha1::compute(sample);
  }
  info.hash = utils::cryptography::sha1::compute(digest, true).substr(0, 16);
  return info;
}

content_info zone_content(const char *zone_path) {
  if (!zone_path || !zone_path[0]) {
    return {};
  }
  const std::filesystem::path folder(zone_path);
  std::error_code ec;
  if (!std::filesystem::is_directory(folder, ec) ||
      std::filesystem::equivalent(folder, game::get_game_path() / "zone", ec)) {
    return {};
  }

  const std::string key = folder.generic_string();
  const std::lock_guard lock(cache_mutex);
  const auto now = std::chrono::steady_clock::now();
  cached_content &entry = cache[key];
  if (entry.time == std::chrono::steady_clock::time_point{} ||
      now - entry.time >= CACHE_TTL) {
    // A host answers this during a match, so only read files that changed
    std::vector<content_file> files = list_files(folder);
    if (entry.info.hash.empty() || files != entry.files) {
      entry.info = compute_content(files);
      entry.files = std::move(files);
    }
    entry.time = now;
  }
  return entry.info;
}

template <typename Pool>
const game::ugc::UGCItem *find_item(const Pool &pool,
                                    const std::string_view &id) {
  for (uint32_t i = 0; i < pool.count; ++i) {
    const game::ugc::UGCItem *item = &pool.data[i];
    if (item->publisherId == id || item->internalName == id) {
      return item;
    }
  }
  return nullptr;
}
} // namespace

std::optional<content_info> mod_content(const std::string_view &id) {
  if (id.empty() || id == "usermaps") {
    return std::nullopt;
  }
  if (const game::ugc::UGCItem *mod = find_item(game::ugc::modsPool, id)) {
    return zone_content(mod->absolutePathZoneFiles);
  }
  // A mod folder without a workshop.json is not in the pool, but can be loaded
  if (game::ugc::active_mod->publisherId == id) {
    return zone_content(game::ugc::active_mod->absolutePathZoneFiles);
  }
  return std::nullopt;
}

std::optional<content_info> usermap_content(const std::string_view &id) {
  if (id.empty()) {
    return std::nullopt;
  }
  const game::ugc::UGCItem *usermap = find_item(game::ugc::usermapsPool, id);
  return usermap ? std::optional(zone_content(usermap->absolutePathZoneFiles))
                 : std::nullopt;
}
} // namespace workshop

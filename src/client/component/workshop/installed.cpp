#include <std_include.hpp>

#include "workshop.hpp"

#include <game/utils.hpp>

#include <utils/content_id.hpp>
#include <utils/io.hpp>
#include <utils/string.hpp>

#include <rapidjson/document.h>

namespace workshop {
namespace {
constexpr std::chrono::seconds CACHE_TTL = 3s;

std::mutex cache_mutex;
std::vector<installed_item> cache;
std::chrono::steady_clock::time_point cache_expiry{};

std::filesystem::path root_for(const game::ZoneType type) {
  return game::get_game_path() / std::format("{}s", game::toString(type));
}

std::filesystem::path steam_root() {
  return game::get_game_path().parent_path().parent_path() / "workshop" /
         "content" / game::APP_ID_STR;
}

std::optional<rapidjson::Document>
read_workshop_json(const std::filesystem::path &dir) {
  for (const std::filesystem::path &file :
       {dir / "workshop.json", dir / "zone" / "workshop.json"}) {
    std::string json;
    rapidjson::Document doc;
    if (utils::io::read_file(file.string(), &json) &&
        !doc.Parse(json.c_str()).HasParseError() && doc.IsObject()) {
      return doc;
    }
  }
  return std::nullopt;
}

std::string json_string(const rapidjson::Document &doc,
                        std::initializer_list<const char *> keys) {
  for (const char *key : keys) {
    const rapidjson::Document::ConstMemberIterator it = doc.FindMember(key);
    if (it != doc.MemberEnd() && it->value.IsString() &&
        it->value.GetStringLength()) {
      return it->value.GetString();
    }
  }
  return {};
}

std::optional<game::ZoneType> normalize_kind(const std::string_view &kind) {
  const std::string k = utils::string::to_lower(std::string(kind));
  if (k.starts_with("map") || k.starts_with("usermap") ||
      k.starts_with("custom map")) {
    return game::ZoneType::USERMAP;
  }
  if (k.find("mod") != std::string::npos) {
    return game::ZoneType::MOD;
  }
  return std::nullopt;
}

std::optional<game::ZoneType> detect_kind(const std::filesystem::path &dir) {
  if (const std::optional<rapidjson::Document> doc = read_workshop_json(dir)) {
    const std::optional<game::ZoneType> kind =
        normalize_kind(json_string(*doc, {"Type", "type"}));
    if (kind.has_value())
      return kind.value();
  }

  bool has_map_zone = false;
  std::error_code ec;
  for (const std::filesystem::path &zone_dir : {dir / "zone", dir}) {
    for (const std::filesystem::directory_entry &entry :
         std::filesystem::directory_iterator(zone_dir, ec)) {
      const std::string name =
          utils::string::to_lower(entry.path().filename().string());
      if (name == "mod.ff" || name.ends_with("_mod.ff"))
        return game::ZoneType::MOD;
      has_map_zone |= entry.path().extension() == ".ff" &&
                      (name.starts_with("zm_") || name.starts_with("mp_") ||
                       name.starts_with("cp_"));
    }
  }
  return has_map_zone ? std::optional(game::ZoneType::USERMAP) : std::nullopt;
}

void scan_root(const std::filesystem::path &root,
               const std::optional<game::ZoneType> type,
               std::vector<installed_item> &items) {
  std::error_code ec;
  for (const std::filesystem::directory_entry &entry :
       std::filesystem::directory_iterator(root, ec)) {
    if (entry.is_directory(ec) && entry.path().extension() != ".deleting" &&
        entry.path().filename() != "usermaps") {
      const std::optional<rapidjson::Document> doc =
          read_workshop_json(entry.path());
      const std::optional<game::ZoneType> detected =
          doc && type ? type : detect_kind(entry.path());
      const std::optional<game::ZoneType> kind =
          type && detected ? type : detected;
      if (kind) {
        installed_item item{};
        item.folder = entry.path().filename().string();
        item.type = *kind;
        item.path = entry.path().generic_string();
        if (doc) {
          item.id = json_string(*doc, {"PublisherID", "PublishedFileId"});
          item.title = json_string(*doc, {"Title", "FolderName"});
          item.description =
              clean_description(json_string(*doc, {"Description"}));
        }
        if (std::ranges::none_of(items, [&](const installed_item &existing) {
              return existing.id == (item.id.empty() ? item.folder : item.id);
            })) {
          if (item.id.empty()) {
            item.id = item.folder;
          }
          if (item.title.empty()) {
            item.title = item.folder;
          }
          item.file_size = compute_folder_size_bytes(entry.path());
          items.push_back(std::move(item));
        }
      }
    }
  }
}

void recover_misplaced() {
  const std::filesystem::path misplaced = root_for(game::ZoneType::OFFICIAL);
  std::error_code ec;
  if (!std::filesystem::is_directory(misplaced, ec))
    return;
  for (const std::filesystem::directory_entry &entry :
       std::filesystem::directory_iterator(misplaced, ec)) {
    const std::optional<game::ZoneType> kind = detect_kind(entry.path());
    if (!kind)
      continue;
    const std::filesystem::path target =
        root_for(*kind) / entry.path().filename();
    std::error_code move_ec;
    if (std::filesystem::exists(target, move_ec))
      continue;
    std::filesystem::create_directories(target.parent_path(), move_ec);
    std::filesystem::rename(entry.path(), target, move_ec);
  }
  if (std::filesystem::is_empty(misplaced, ec))
    std::filesystem::remove(misplaced, ec);
}

} // namespace

std::vector<installed_item> list_installed() {
  std::lock_guard lock(cache_mutex);
  const auto now = std::chrono::steady_clock::now();
  if (now >= cache_expiry) {
    cache.clear();
    recover_misplaced();
    scan_root(root_for(game::ZoneType::MOD), game::ZoneType::MOD, cache);
    scan_root(root_for(game::ZoneType::USERMAP), game::ZoneType::USERMAP,
              cache);
    scan_root(steam_root(), std::nullopt, cache);
    cache_expiry = std::chrono::steady_clock::now() + CACHE_TTL;
  }
  return cache;
}

std::filesystem::path find_installed(const std::string_view &id) {
  if (id.empty())
    return {};
  for (const installed_item &item : list_installed()) {
    if (item.id == id || item.folder == id)
      return item.path;
  }

  // The ID can come from a script, so it must not lead out of these folders
  if (!utils::content_id::is_valid(id)) {
    return {};
  }

  // Stop at the first KB instead of sizing the whole folder
  const auto has_content = [](const std::filesystem::path &folder) {
    std::error_code ec;
    std::uintmax_t total = 0;
    for (std::filesystem::recursive_directory_iterator it(folder, ec), end;
         !ec && it != end; it.increment(ec)) {
      std::error_code file_ec;
      if (!it->is_regular_file(file_ec))
        continue;
      const std::uintmax_t size = it->file_size(file_ec);
      if (!file_ec && (total += size) > 1024)
        return true;
    }
    return false;
  };
  for (const std::filesystem::path &root :
       {root_for(game::ZoneType::USERMAP), root_for(game::ZoneType::MOD),
        steam_root()}) {
    if (has_content(root / id))
      return root / id;
  }
  return {};
}

} // namespace workshop

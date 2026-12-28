#include <std_include.hpp>

#include "workshop.hpp"
#include <loader/component_loader.hpp>

#include <component/command.hpp>
#include <game/utils.hpp>

#include <utils/content_id.hpp>
#include <utils/hook.hpp>
#include <utils/io.hpp>
#include <utils/string.hpp>

#include <component/content_trust.hpp>
#include <component/path.hpp>
#include <component/scheduler.hpp>
#include <component/toast.hpp>

#include <game/impl/db/xzone/xzone.hpp>
#include <game/impl/lua/lua.hpp>
#include <game/impl/ugc/ugc.hpp>
#include <game/ui_scripting/execution.hpp>

#include <frozen/string.h>
#include <frozen/unordered_set.h>

using namespace game::db;
using XZoneName = xzone::XZoneName;

namespace workshop {
utils::hook::detour CL_SetupForNewServerMap_hook;

uint32_t get_xzone_index_by_name(const char *zone_name) {
  const xzone::ZonePool<XZoneName> &zone_names = *xzone::g_zoneNames;
  const uint32_t count =
      std::min<uint32_t>(*xzone::g_zoneCount, xzone::MAX_ZONE_COUNT);
  for (uint32_t zone_idx = 0; zone_idx <= count; zone_idx++) {
    if (std::strcmp(zone_names[zone_idx].name, zone_name) == 0) {
      return zone_idx;
    }
  }

  return std::numeric_limits<uint32_t>::max(); // Invalid index
}

bool is_xzone_loaded(const char *zone_name) {
  const uint32_t zone_idx = get_xzone_index_by_name(zone_name);
  return zone_idx != std::numeric_limits<uint32_t>::max() &&
         (*xzone::g_zoneNames)[zone_idx].state ==
             xzone::XZoneState::XZONE_COMPLETE;
}

bool are_xzones_loading() {
  const xzone::ZonePool<XZoneName> &zone_names = *xzone::g_zoneNames;
  const uint32_t count =
      std::min<uint32_t>(*xzone::g_zoneCount, xzone::MAX_ZONE_COUNT);
  for (uint32_t zone_idx = 0; zone_idx <= count; zone_idx++) {
    switch (zone_names[zone_idx].state) {
    case xzone::XZoneState::XZONE_UNLOADING:
    case xzone::XZoneState::XZONE_LOADING:
    case xzone::XZoneState::XZONE_LOADED:
      return true;
    default:
      break;
    }
  }
  return false;
}

bool unload_xzone_by_name(const char *zone_name, bool createDefault,
                          bool suppressSync) {
  uint32_t zoneIdx = get_xzone_index_by_name(zone_name);
  if (zoneIdx != 0xFFFFFFFF) {
    load::DB_UnloadXZone(zoneIdx, createDefault,
                         suppressSync ? game::qtrue : game::qfalse);
    return true;
  }
  return false; // Zone not found
}

// Name of the map being set up, safe to show
std::string setup_map_name;

void CL_SetupForNewServerMap_stub(game::LocalClientNum_t localClientNum,
                                  const char *map, const char *gametype) {
  const std::string loaded_mod_id = game::ugc::UGC_ActiveMod_PublisherId();
  const bool is_usermap =
      utils::string::is_numeric(map) ||
      game::ugc::UGC_GetUsermapByInternalName(map).has_value();
  const bool mod_loaded = loaded_mod_id.size() > 0;
  const bool usermaps_mod_loaded = mod_loaded && loaded_mod_id == "usermaps";

  if (is_usermap) {
    if (!mod_loaded) {
      game::ugc::UGC_LoadModByPublisherId_Impl(localClientNum, "usermaps",
                                               false);
    }
  } else {
    if (usermaps_mod_loaded) {
      game::ugc::UGC_LoadModByPublisherId_Impl(localClientNum, "", false);
    }

    unload_xzone_by_name("zm_levelcommon", false, false);
  }

  setup_map_name = utils::content_id::display(map);
  CL_SetupForNewServerMap_hook.invoke(localClientNum, map, gametype);
}

utils::hook::detour LobbyHost_SetMap_hook;

void LobbyHost_SetMap_stub(const char *map_name) {
  const game::ugc::OptionalUGCItemRef usermap =
      game::ugc::UGC_GetUsermapByInternalName(map_name ? map_name : "");
  if (usermap.has_value() &&
      utils::string::is_numeric(usermap->get().publisherId)) {
    map_name = usermap->get().publisherId;
  }
  LobbyHost_SetMap_hook.invoke(map_name);
}

// Steam descriptions are BBCode. Only known tags are touched, so text like
// "[ZM]" survives
std::string clean_description(const std::string_view &text) {
  static const std::unordered_set<std::string_view> dropped_blocks = {
      "img", "previewyoutube", "video", "previewimg"};
  static const std::unordered_set<std::string_view> line_tags = {
      "h1",    "h2",   "h3",    "hr", "list",    "olist",
      "quote", "code", "table", "tr", "spoiler", "p"};
  static const std::unordered_set<std::string_view> inline_tags = {
      "b", "i",     "u",    "s",    "strike", "noparse", "url",
      "*", "color", "size", "font", "center", "emoticon"};

  const auto lower = [](std::string_view value) {
    std::string out(value);
    for (char &c : out)
      c = static_cast<char>(std::tolower(static_cast<uint8_t>(c)));
    return out;
  };

  const std::string lowered = lower(text);
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size();) {
    const char c = text[i];
    if (c == '\r') {
      ++i;
      continue;
    }
    if (c != '[') {
      out.push_back(c);
      ++i;
      continue;
    }

    const size_t end = text.find(']', i);
    if (end == std::string_view::npos) {
      // A tag cut off at the end of the text
      break;
    }
    std::string_view tag = text.substr(i + 1, end - i - 1);
    const bool closing = tag.starts_with('/');
    if (closing)
      tag.remove_prefix(1);
    const size_t param = tag.find_first_of("= ");
    const std::string name = lower(tag.substr(0, param));

    if (!closing && dropped_blocks.contains(name)) {
      const size_t close = lowered.find("[/" + name + "]", end);
      i = close == std::string::npos ? text.size() : close + name.size() + 3;
      continue;
    }
    if (!closing && name == "url" && param == std::string_view::npos) {
      // A bare link, the text is the URL itself
      const size_t close = lowered.find("[/url]", end);
      i = close == std::string::npos ? text.size() : close + 6;
      continue;
    }
    if (line_tags.contains(name)) {
      out.push_back('\n');
    } else if (name == "*") {
      out += "\n- ";
    } else if (name == "td" || name == "th") {
      out.push_back(' ');
    } else if (!inline_tags.contains(name)) {
      out.push_back('[');
      ++i;
      continue;
    }
    i = end + 1;
  }

  // Bare links and HTML entities
  std::string result;
  result.reserve(out.size());
  for (size_t i = 0; i < out.size();) {
    const std::string_view rest = std::string_view(out).substr(i);
    if (rest.starts_with("http://") || rest.starts_with("https://") ||
        rest.starts_with("www.")) {
      while (i < out.size() && !std::isspace(static_cast<uint8_t>(out[i])))
        ++i;
      continue;
    }
    bool replaced = false;
    for (const auto &[entity, value] :
         {std::pair{"&amp;", "&"}, std::pair{"&quot;", "\""},
          std::pair{"&#39;", "'"}, std::pair{"&apos;", "'"},
          std::pair{"&lt;", "<"}, std::pair{"&gt;", ">"},
          std::pair{"&nbsp;", " "}}) {
      if (rest.starts_with(entity)) {
        result += value;
        i += std::string_view(entity).size();
        replaced = true;
        break;
      }
    }
    if (!replaced)
      result.push_back(out[i++]);
  }

  // The game font only has Latin-1, so map common symbols and drop the rest
  // (emoji and such) instead of showing boxes
  std::string glyphs;
  glyphs.reserve(result.size());
  for (size_t i = 0; i < result.size();) {
    const uint8_t lead = static_cast<uint8_t>(result[i]);
    const size_t length = lead < 0x80   ? 1
                          : lead < 0xE0 ? 2
                          : lead < 0xF0 ? 3
                                        : 4;
    if (length == 1 || i + length > result.size()) {
      glyphs.push_back(result[i++]);
      continue;
    }
    uint32_t code = lead & (0xFF >> (length + 1));
    for (size_t k = 1; k < length; ++k)
      code = (code << 6) | (static_cast<uint8_t>(result[i + k]) & 0x3F);

    if (code < 0x100) {
      glyphs.append(result, i, length);
    } else if (code == 0x2018 || code == 0x2019) {
      glyphs.push_back('\'');
    } else if (code == 0x201C || code == 0x201D) {
      glyphs.push_back('"');
    } else if (code == 0x2013 || code == 0x2014 || code == 0x2022 ||
               code == 0x2606) {
      glyphs.push_back('-');
    } else if (code == 0x2605) {
      glyphs.push_back('*');
    } else if (code == 0x2026) {
      glyphs += "...";
    }
    i += length;
  }
  result = std::move(glyphs);

  // Trim each line and drop empty ones
  std::string cleaned;
  cleaned.reserve(result.size());
  size_t start = 0;
  while (start <= result.size()) {
    size_t stop = result.find('\n', start);
    if (stop == std::string::npos)
      stop = result.size();
    std::string_view line =
        std::string_view(result).substr(start, stop - start);
    while (!line.empty() && std::isspace(static_cast<uint8_t>(line.front())))
      line.remove_prefix(1);
    while (!line.empty() && std::isspace(static_cast<uint8_t>(line.back())))
      line.remove_suffix(1);
    if (!line.empty() && line != "-") {
      if (!cleaned.empty())
        cleaned.push_back('\n');
      // Removed links leave double spaces behind
      for (const char c : line) {
        const bool space = c == ' ' || c == '\t';
        if (!space || cleaned.back() != ' ')
          cleaned.push_back(space ? ' ' : c);
      }
    }
    start = stop + 1;
  }
  return cleaned;
}

void load_workshop_data(game::ugc::UGCItem *item) {
  const char *base_path = item->absolutePathZoneFiles;
  const char *path = utils::string::va("%s/workshop.json", base_path);
  const std::string json_str = utils::io::read_file(path);

  if (json_str.empty()) {
    return;
  }

  rapidjson::Document doc;
  const rapidjson::ParseResult parse_result = doc.Parse(json_str.data());

  if (parse_result.IsError() || !doc.IsObject()) {
    printf("[ Workshop ] Unable to parse workshop.json from folder:\n%s\n",
           path);
    return;
  }

  // The file comes with the map or mod, so any field can have any type
  for (const char *key :
       {"Title", "Description", "FolderName", "PublisherID"}) {
    if (!doc.HasMember(key) || !doc[key].IsString()) {
      printf("[ Workshop ] workshop.json is invalid:\n%s\n", path);
      return;
    }
  }

  utils::string::copy(item->title, doc["Title"].GetString());
  utils::string::copy(
      item->description,
      clean_description(doc["Description"].GetString()).c_str());
  utils::string::copy(item->internalName, doc["FolderName"].GetString());
  utils::string::copy(item->publisherId, doc["PublisherID"].GetString());
  item->publisherIdInteger = std::strtoull(item->publisherId, nullptr, 10);
  item->publisherIdHash = game::ugc::UGC_Hash(item->publisherId);
}

void populate_workshop_paths(game::ugc::UGCItem *item,
                             const std::filesystem::path &content_folder,
                             const game::ZoneType type) {
  item->clear();

  const std::filesystem::path zone_path = content_folder / "zone";
  const std::filesystem::path relative_zone_path =
      std::filesystem::path(type == game::ZoneType::MOD ? "mods" : "usermaps") /
      content_folder.filename() / "zone";

  utils::string::copy(item->contentPathToZoneFiles,
                      relative_zone_path.generic_string().c_str());
  utils::string::copy(item->absolutePathContentDirectory,
                      content_folder.generic_string().c_str());
  utils::string::copy(item->absolutePathZoneFiles,
                      zone_path.generic_string().c_str());
  item->version = 1;
  item->publisherIdHash = 0;
  item->type = type;
}

void supplement_mods_from_disk() {
  if (game::ugc::modsPool.count != 0) {
    return;
  }

  std::error_code ec;
  const std::filesystem::path mods_dir =
      std::filesystem::current_path() / "mods";
  if (!std::filesystem::exists(mods_dir, ec)) {
    return;
  }

  uint32_t count = 0;
  for (const std::filesystem::directory_entry &entry :
       std::filesystem::directory_iterator(mods_dir, ec)) {
    if (ec || !entry.is_directory(ec)) {
      continue;
    }

    const std::filesystem::path zone_dir = entry.path() / "zone";
    const std::filesystem::path workshop_json = zone_dir / "workshop.json";
    if (!std::filesystem::exists(zone_dir, ec) ||
        !std::filesystem::exists(workshop_json, ec)) {
      continue;
    }

    game::ugc::UGCItem *mod_data = &game::ugc::modsPool.data[count];
    populate_workshop_paths(mod_data, entry.path(), game::ZoneType::MOD);
    load_workshop_data(mod_data);
    ++count;
  }

  if (count) {
    game::ugc::modsPool.count = count;
    printf("[ Workshop ] Supplemented %u mods from disk fallback\n", count);
  }
}

void supplement_usermaps_from_disk() {
  std::error_code ec;
  uint32_t count = game::ugc::usermapsPool.count;
  for (const std::filesystem::directory_entry &entry :
       std::filesystem::directory_iterator(
           std::filesystem::current_path() / "usermaps", ec)) {
    if (count >= game::ugc::EXTENDED_WORKSHOP_DATA_POOL_SIZE)
      break;
    if (!entry.is_directory(ec) ||
        (!std::filesystem::exists(entry.path() / "workshop.json", ec) &&
         !std::filesystem::exists(entry.path() / "zone" / "workshop.json",
                                  ec))) {
      continue;
    }

    const std::string folder = entry.path().filename().string();
    if (std::any_of(game::ugc::usermapsPool.data,
                    game::ugc::usermapsPool.data + count,
                    [&](const game::ugc::UGCItem &existing) {
                      return folder == existing.publisherId ||
                             folder == existing.internalName;
                    })) {
      continue;
    }

    game::ugc::UGCItem *map_data = &game::ugc::usermapsPool.data[count++];
    populate_workshop_paths(map_data, entry.path(), game::ZoneType::USERMAP);
    load_workshop_data(map_data);
  }

  if (count != game::ugc::usermapsPool.count) {
    printf("[ Workshop ] Supplemented %u usermaps from disk fallback\n",
           count - game::ugc::usermapsPool.count);
    game::ugc::usermapsPool.count = count;
  }
}

void supplement_ugc_from_workshop(game::ZoneType zoneType) {
  if (game::ugc::usermapsPool.count >=
      game::ugc::EXTENDED_WORKSHOP_DATA_POOL_SIZE) {
    return;
  }

  std::error_code ec;
  const std::filesystem::path current_dir = std::filesystem::current_path();
  const std::filesystem::path steamapps =
      current_dir.parent_path().parent_path();
  const std::filesystem::path workshop_path =
      steamapps / "workshop" / "content" / game::APP_ID_STR;

  if (!std::filesystem::exists(workshop_path, ec)) {
    return;
  }

  const char *ugc_dirname;
  const char *ugc_type_str;
  game::ugc::ExtendedUGCPool *pool;
  switch (zoneType) {
  case game::ZoneType::USERMAP:
    ugc_dirname = "usermaps";
    ugc_type_str = "map";
    pool = &game::ugc::usermapsPool;
    break;
  case game::ZoneType::MOD:
    ugc_dirname = "mods";
    ugc_type_str = "mod";
    pool = &game::ugc::modsPool;
    break;
  default:
    return;
  }

  uint32_t count = pool->count;
  for (const std::filesystem::directory_entry &entry :
       std::filesystem::directory_iterator(workshop_path, ec)) {
    if (ec || !entry.is_directory(ec)) {
      continue;
    }

    const std::filesystem::path workshop_json = entry.path() / "workshop.json";
    if (!std::filesystem::exists(workshop_json, ec)) {
      continue;
    }

    const std::string json_data = utils::io::read_file(workshop_json.string());

    rapidjson::Document doc;
    const rapidjson::ParseResult parse_result = doc.Parse(json_data.c_str());

    if (parse_result.IsError() || !doc.IsObject()) {
      continue;
    }

    if (!doc.HasMember("Type") || !doc["Type"].IsString() ||
        strcmp(doc["Type"].GetString(), ugc_type_str) != 0) {
      continue;
    }

    game::ugc::UGCItem *ugc_data = &pool->data[count];

    ugc_data->clear();
    utils::string::copy(ugc_data->absolutePathContentDirectory,
                        entry.path().generic_string().c_str());
    utils::string::copy(ugc_data->absolutePathZoneFiles,
                        entry.path().generic_string().c_str());

    const std::filesystem::path relative_path =
        std::filesystem::path(ugc_dirname) / entry.path().filename();
    utils::string::copy(ugc_data->contentPathToZoneFiles,
                        relative_path.generic_string().c_str());

    ugc_data->version = 1;
    ugc_data->type = zoneType;

    if (doc.HasMember("Title") && doc["Title"].IsString()) {
      utils::string::copy(ugc_data->title, doc["Title"].GetString());
    }
    if (doc.HasMember("Description") && doc["Description"].IsString()) {
      utils::string::copy(
          ugc_data->description,
          clean_description(doc["Description"].GetString()).c_str());
    }
    if (doc.HasMember("FolderName") && doc["FolderName"].IsString()) {
      utils::string::copy(ugc_data->internalName,
                          doc["FolderName"].GetString());
    }
    if (doc.HasMember("PublisherID") && doc["PublisherID"].IsString()) {
      utils::string::copy(ugc_data->publisherId,
                          doc["PublisherID"].GetString());
      ugc_data->publisherIdInteger =
          std::strtoull(ugc_data->publisherId, nullptr, 10);
      ugc_data->publisherIdHash = game::ugc::UGC_Hash(ugc_data->publisherId);
    }
    ++count;

    if (count >= game::ugc::EXTENDED_WORKSHOP_DATA_POOL_SIZE) {
      break;
    }
  }

  const uint32_t added = count - pool->count;
  if (added) {
    pool->count = count;
    printf("[ Workshop ] Supplemented %u %s from Steam workshop\n", added,
           ugc_dirname);
  }
}

utils::hook::detour UGC_LoadUsermapByPublisherId_hook;
game::ugc::UGCItem *
UGC_LoadUsermapByPublisherId_HandleInternalName(const char *maybePublisherId) {
  std::string publisherId = maybePublisherId;
  if (!utils::string::is_numeric(maybePublisherId)) {
    const game::ugc::OptionalUGCItemRef item =
        game::ugc::UGC_GetUsermapByInternalName(maybePublisherId);
    if (item.has_value()) {
      publisherId = item->get().publisherId;
    } else {
      // Not a usermap, e.g. a stock map after a custom one. Clear the active
      // usermap as the load does when it finds none, so the previous custom
      // map doesn't stay active
      game::ugc::UGC_SetActiveUsermap(nullptr);
      return nullptr;
    }
  }

  return game::ugc::UGC_LoadUsermapByPublisherId_Impl(publisherId.data());
}

utils::hook::detour UGC_VerifyVersion_hook;
bool UGC_VerifyVersion_HandleInternalName(game::ZoneType type,
                                          const char *maybePublisherId,
                                          uint32_t version) {
  std::string publisherId = maybePublisherId;
  if (!utils::string::is_numeric(maybePublisherId) &&
      type == game::ZoneType::USERMAP) {
    const game::ugc::OptionalUGCItemRef item =
        game::ugc::UGC_GetUsermapByInternalName(maybePublisherId);
    if (item.has_value()) {
      publisherId = item->get().publisherId;
    } else {
      return false;
    }
  }
  return game::ugc::UGC_VerifyVersion_Impl(type, publisherId.c_str(), version);
}

const char *va_mods_path(const char *fmt, const char *root_dir,
                         const char *mods_dir, const char *dir_name) {
  const char *original_path =
      utils::string::va(fmt, root_dir, mods_dir, dir_name);

  if (utils::io::directory_exists(original_path)) {
    return original_path;
  }

  return utils::string::va("%s/%s/%s", root_dir, mods_dir, dir_name);
}

const char *va_user_content_path(const char *fmt, const char *root_dir,
                                 const char *user_content_dir) {
  const char *original_path =
      utils::string::va(fmt, root_dir, user_content_dir);

  if (utils::io::directory_exists(original_path)) {
    return original_path;
  }

  return utils::string::va("%s/%s", root_dir, user_content_dir);
}

std::string get_mod_resized_name() {
  const std::string loaded_mod_id = game::ugc::UGC_ActiveMod_PublisherId();

  if (loaded_mod_id == "usermaps" || loaded_mod_id.empty()) {
    return loaded_mod_id;
  }

  std::string mod_name = loaded_mod_id;

  for (uint32_t i = 0; i < game::ugc::modsPool.count; ++i) {
    const game::ugc::UGCItem *mod_data = &game::ugc::modsPool.data[i];

    if (mod_data->publisherId == loaded_mod_id) {
      mod_name = mod_data->title;
      break;
    }
  }

  if (mod_name.size() > 31) {
    mod_name.resize(31);
  }

  return mod_name;
}

std::string get_mod_publisher_id() {
  return game::ugc::UGC_ActiveMod_PublisherId();
}
inline constexpr frozen::string ZM_MAP_ARRAY[] = {
    "zm_asylum", "zm_castle",  "zm_cosmodrome", "zm_factory",    "zm_genesis",
    "zm_island", "zm_moon",    "zm_prototype",  "zm_stalingrad", "zm_sumpf",
    "zm_temple", "zm_theater", "zm_tomb",       "zm_zod",
};

inline constexpr frozen::unordered_set<frozen::string, std::size(ZM_MAP_ARRAY)>
    ZM_MAPS = frozen::make_unordered_set(ZM_MAP_ARRAY);

inline constexpr bool is_official_zm_map(const std::string_view mapname) {
  return ZM_MAPS.contains(mapname);
}

inline constexpr frozen::string MP_MAP_ARRAY[] = {
    "mp_aerospace",  "mp_apartments",    "mp_arena",      "mp_array",
    "mp_banzai",     "mp_biodome",       "mp_chinatown",  "mp_city",
    "mp_conduit",    "mp_crucible",      "mp_cryogen",    "mp_ethiopia",
    "mp_freerun_01", "mp_freerun_02",    "mp_freerun_03", "mp_freerun_04",
    "mp_havoc",      "mp_infection",     "mp_kung_fu",    "mp_metro",
    "mp_miniature",  "mp_nuketown_x",    "mp_redwood",    "mp_redwood_ice",
    "mp_rise",       "mp_rome",          "mp_ruins",      "mp_sector",
    "mp_shrine",     "mp_skyjacked",     "mp_spire",      "mp_stronghold",
    "mp_veiled",     "mp_veiled_heyday", "mp_waterpark",  "mp_western",
};

inline constexpr frozen::unordered_set<frozen::string, std::size(MP_MAP_ARRAY)>
    MP_MAPS = frozen::make_unordered_set(MP_MAP_ARRAY);

inline constexpr bool is_official_mp_map(const std::string_view mapname) {
  return MP_MAPS.contains(mapname);
}

inline constexpr frozen::string CP_MAP_ARRAY[] = {
    "cp_doa_bo3",
    "cp_mi_cairo_aquifer",
    "cp_mi_cairo_infection",
    "cp_mi_cairo_infection2",
    "cp_mi_cairo_infection3",
    "cp_mi_cairo_lotus",
    "cp_mi_cairo_lotus2",
    "cp_mi_cairo_lotus3",
    "cp_mi_cairo_ramses",
    "cp_mi_cairo_ramses2",
    "cp_mi_eth_prologue",
    "cp_mi_sing_biodomes",
    "cp_mi_sing_biodomes2",
    "cp_mi_sing_blackstation",
    "cp_mi_sing_sgen",
    "cp_mi_sing_vengeance",
    "cp_mi_zurich_coalescence",
    "cp_mi_zurich_newworld",
    "cp_mrg_cairo_lotus",
    "cp_mrg_cairo_ramses",
    "cp_mrg_sing_biodomes",
    "cp_sh_cairo",
    "cp_sh_mobile",
    "cp_sh_singapore",
};

inline constexpr frozen::unordered_set<frozen::string, std::size(CP_MAP_ARRAY)>
    CP_MAPS = frozen::make_unordered_set(CP_MAP_ARRAY);

inline constexpr bool is_official_cp_map(const std::string_view mapname) {
  return CP_MAPS.contains(mapname);
}

inline constexpr bool is_official_map(const std::string_view mapname) {
  return CP_MAPS.contains(mapname) || MP_MAPS.contains(mapname) ||
         ZM_MAPS.contains(mapname);
}

uint64_t compute_folder_size_bytes(const std::filesystem::path &folder) {
  std::error_code ec;

  uint64_t total = 0;

  const std::filesystem::path resolved_directory = path::resolve(folder, ec);
  if (!ec && std::filesystem::is_directory(resolved_directory)) {
    for (const std::filesystem::directory_entry &entry :
         std::filesystem::recursive_directory_iterator(
             resolved_directory,
             std::filesystem::directory_options::skip_permission_denied |
                 std::filesystem::directory_options::follow_directory_symlink,
             ec)) {
      if (ec) {
        break;
      }

      std::filesystem::path resolved_entry = path::resolve(entry.path(), ec);

      if (!ec && std::filesystem::is_regular_file(resolved_entry, ec) && !ec) {
        total += static_cast<uint64_t>(
            std::filesystem::file_size(resolved_entry, ec));
        if (ec) {
          break;
        }
      }
    }
  }
  return total;
}

namespace {
const char *kind_name(const game::ZoneType type) {
  return type == game::ZoneType::MOD ? "mod" : "map";
}

// The message may hold names a host sent, so callers pass them through
// utils::content_id::display first
void refuse_join(const std::string &message) {
  printf("Connect failed: %s\n", message.c_str());
  scheduler::once(
      [message] {
        game::ui::UI_OpenErrorPopupWithMessage(
            game::LOCAL_CLIENT_0, game::errorCode::UI, message.c_str());
      },
      scheduler::pipeline::main);
}

void refuse_invalid_name(const game::ZoneType type,
                         const std::string_view &name) {
  refuse_join(std::format("The host is running a {} with a name this game "
                          "doesn't accept: '{}'",
                          kind_name(type), utils::content_id::display(name)));
}

// Whether our copy is the one the host runs. This catches different versions,
// not tampering: a host can send whatever hash it likes
bool check_same_version(const game::ZoneType type, const std::string_view &name,
                        const content_info &local, const content_info &host) {
  if (local.hash == host.hash) {
    return true;
  }

  const std::string what =
      std::format("{} '{}'", kind_name(type), utils::content_id::display(name));
  std::string reason;
  if (host.hash.empty()) {
    reason = std::format("The host did not say which version of the {} it "
                         "runs. Both of you need the same version of BOIII.",
                         what);
  } else if (local.built && host.built > local.built) {
    reason = std::format("The host runs a newer version of the {}. Update "
                         "yours, or copy the host's files, then join again.",
                         what);
  } else if (host.built && local.built > host.built) {
    reason = std::format("The host runs an older version of the {}. The host "
                         "needs to update it, or you need a copy of the "
                         "host's files.",
                         what);
  } else {
    reason = std::format("Your files for the {} are not the same as the "
                         "host's. Copy the host's files, then join again.",
                         what);
  }
  refuse_join(reason);
  return false;
}
} // namespace

void report_missing(const game::ZoneType type, const std::string_view &name,
                    const std::string_view &workshop_id) {
  const std::string id =
      workshop_id != name && utils::string::is_numeric(workshop_id)
          ? std::format(" (Workshop ID {})",
                        utils::content_id::display(workshop_id))
          : std::string{};
  refuse_join(std::format(
      "You don't have the {} '{}'{} that the host is running.\n\nSubscribe to "
      "it in the Steam client, or copy the host's files into your '{}' folder, "
      "then join again.",
      kind_name(type), utils::content_id::display(name), id,
      game::dirname(type)));
}

bool check_valid_usermap_id(const std::string_view &mapname,
                            const std::string_view &workshop_id,
                            const content_info &host) {
  if (!utils::content_id::is_valid(mapname)) {
    refuse_invalid_name(game::ZoneType::USERMAP, mapname);
    return false;
  }

  if (is_official_map(mapname)) {
    if (!DB_ValidFastFile(std::string(mapname).c_str(), 0)) {
      refuse_join(std::format("You don't have the map '{}' that the host is "
                              "running.\n\nIt belongs to a DLC. Install it, "
                              "then join again.",
                              mapname));
      return false;
    }
    return true;
  }

  std::optional<content_info> local = usermap_content(mapname);
  if (!local) {
    // It may have been installed after the game last looked
    game::ugc::UGC_LoadPools_Impl();
    local = usermap_content(mapname);
  }
  if (!local) {
    report_missing(game::ZoneType::USERMAP, mapname, workshop_id);
    return false;
  }
  return check_same_version(game::ZoneType::USERMAP, mapname, *local, host);
}

bool check_valid_mod_id(const std::string_view &mod, const content_info &host) {
  if (mod.empty() || mod == "usermaps") {
    return true;
  }
  if (!utils::content_id::is_valid(mod)) {
    refuse_invalid_name(game::ZoneType::MOD, mod);
    return false;
  }

  std::optional<content_info> local = mod_content(mod);
  if (!local) {
    game::ugc::UGC_LoadPools_Impl();
    local = mod_content(mod);
  }
  if (!local) {
    report_missing(game::ZoneType::MOD, mod, mod);
    return false;
  }
  return check_same_version(game::ZoneType::MOD, mod, *local, host);
}

bool mod_load_requires_fs_reinitialization(const std::string_view &mod_name) {
  return !mod_name.empty() && mod_name != "usermaps";
}

bool mod_switch_requires_fs_reinitialization(
    const std::string_view &current_mod, const std::string_view &new_mod) {
  return mod_load_requires_fs_reinitialization(current_mod) ||
         mod_load_requires_fs_reinitialization(new_mod);
}

void wait_for_mod_load() {
  while (game::ugc::active_mod->loadState == game::ugc::ModLoadState::LOADING) {
    std::this_thread::sleep_for(100ms);
  }
}

void setup_same_mod_as_host(game::LocalClientNum_t localClientNum,
                            const std::string_view &usermap,
                            const std::string_view &mod, bool force_fs_reinit) {
  const std::string loaded_mod = game::ugc::UGC_ActiveMod_PublisherId();
  // Dedicated servers always report usermaps, even on stock maps. Stock maps
  // don't need it, so keep whatever usermaps state we have instead of
  // reloading
  const std::string_view target =
      mod == "usermaps" && usermap.empty() && loaded_mod != "usermaps"
          ? std::string_view{}
          : mod;
  if (loaded_mod != target) {
    const bool fs_reinit_required =
        force_fs_reinit ||
        mod_switch_requires_fs_reinitialization(loaded_mod, target);
    const std::string target_str{target};
    game::ugc::UGC_LoadModByPublisherId_Impl(localClientNum, target_str.data(),
                                             fs_reinit_required);
    if (fs_reinit_required) {
      wait_for_mod_load();
    }
  }
}

void com_error_missing_map_stub(const char *file, int line,
                                game::errorParm code, const char *fmt, ...) {
  if (content_trust::load_refused()) {
    game::com::Com_Error_(file, line, code, "%s",
                          "This map is not trusted, and trusted code has "
                          "already run. Restart the game to play it.");
    return;
  }

  game::com::Com_Error_(file, line, code,
                        "You don't have the map '%s' that this match runs on. "
                        "Subscribe to it in the Steam client, or copy the "
                        "host's files, then join again.",
                        setup_map_name.c_str());
}

// The engine also calls these two itself, so the trust check belongs here
utils::hook::detour UGC_LoadMod_hook;
void UGC_LoadMod_CheckTrust(game::LocalClientNum_t localClientNum,
                            game::ugc::UGCItem *mod, bool reloadFS) {
#ifndef NDEBUG
  const std::string mod_str = mod ? mod->serialize() : "NULL";
  game::trace(
      "UGC_LoadMod called with localClientNum: {}, mod: {}, reloadFS: {}",
      serialize(localClientNum), mod_str.data(), reloadFS ? "true" : "false");
#endif

  if (content_trust::allow_load(game::ZoneType::MOD, mod)) {
    UGC_LoadMod_hook.invoke(localClientNum, mod, reloadFS);
  }
}

utils::hook::detour UGC_SetActiveUsermap_hook;
void UGC_SetActiveUsermap_CheckTrust(game::ugc::UGCItem *usermap) {
  const bool allowed =
      content_trust::allow_load(game::ZoneType::USERMAP, usermap);
  UGC_SetActiveUsermap_hook.invoke(allowed ? usermap : nullptr);
}

/*
  The hooks below re-implement and replace most UGC handling logic.
  They are modified from the base engine implementation to:
    - Increase max entry count of the usermaps and mods pools from 128 to
  8192
    - Handle UGC content stored in the game installation's mods and usermaps
  directories
    - Improve usermap internal ID handling and handle usermap directories
  labelled with internal ID of the usermap, as opposed to its publisher ID.
*/
void extend_ugc_pools() {
  utils::hook::jump(game::db::xzone::DB_CheckModXFile.get(),
                    game::db::xzone::DB_CheckModXFile_Impl);
  utils::hook::jump(game::ugc::UGC_GetByPublisherId.get(),
                    game::ugc::UGC_GetByPublisherId_Impl);
  utils::hook::jump(game::ugc::UGC_GetCount.get(),
                    game::ugc::UGC_GetCount_Impl);
  utils::hook::jump(game::ugc::UGC_VerifyVersion.get(),
                    UGC_VerifyVersion_HandleInternalName);
  utils::hook::jump(game::ugc::UGC_LoadPool.get(),
                    game::ugc::UGC_LoadPool_Impl);
  utils::hook::jump(game::ugc::UGC_LoadModsPool.get(),
                    game::ugc::UGC_LoadModsPool_Impl);
  utils::hook::jump(game::ugc::UGC_LoadUsermapsPool.get(),
                    game::ugc::UGC_LoadUsermapsPool_Impl);
  utils::hook::jump(game::ugc::UGC_LoadPools.get(),
                    game::ugc::UGC_LoadPools_Impl);
  utils::hook::jump(game::ugc::UGC_LoadModByPublisherId.get(),
                    game::ugc::UGC_LoadModByPublisherId_Impl);
  utils::hook::jump(game::ugc::UGC_SetMapPreviewImageByPublisherId.get(),
                    game::ugc::UGC_SetMapPreviewImageByPublisherId_Impl);
  utils::hook::jump(game::ugc::UGC_LoadManifest.get(),
                    game::ugc::UGC_LoadManifest_Impl);
  UGC_LoadUsermapByPublisherId_hook.create(
      game::ugc::UGC_LoadUsermapByPublisherId.get(),
      UGC_LoadUsermapByPublisherId_HandleInternalName);

  if (game::is_client()) {
    utils::hook::jump(game::lua::Mods_Lists_GetInfoEntries_Slice.get(),
                      game::lua::Mods_Lists_GetInfoEntries_Slice_Impl);

    utils::hook::jump(game::ugc::UGC_SetMapLoadingImage.get(),
                      game::ugc::UGC_SetMapLoadingImage_Impl);
  }

  UGC_LoadMod_hook.create(game::ugc::UGC_LoadMod, UGC_LoadMod_CheckTrust);
  UGC_SetActiveUsermap_hook.create(game::ugc::UGC_SetActiveUsermap,
                                   UGC_SetActiveUsermap_CheckTrust);
}

class component final : public generic_component {
  DEFINE_COMPONENT_NAME("workshop");

public:
  void post_unpack() override {
    extend_ugc_pools();

    if (game::is_client()) {
      command::add("userContentReload", [](const command::params &params) {
        game::ugc::UGC_LoadPools_Impl();
        if (!game::is_server())
          toast::info("Workshop", "User content reloaded");
      });
      command::add("loadmod", [](const command::params &params) {
        if (params.size() > 0) {
          std::string mod = params.get(1);
          for (size_t i = 0; i < game::ugc::modsPool.count; ++i) {
            const game::ugc::UGCItem *data = &game::ugc::modsPool.data[i];
            if (!mod.empty() && (std::string_view(data->internalName) == mod ||
                                 std::string_view(data->publisherId) == mod)) {
              mod = data->publisherId;
              break;
            }
          }

          const ui_scripting::table info{};
          info.set("ugcName", mod);
          info.set("ugcType", "mods");
          info.set("ugcVersion", 1);
          const ui_scripting::table globals{
              (*game::lua::hks::primary_luaVM)->globals.v.table};
          globals["Engine"]["LobbyVM_CallFunc"]("LoadMod", info);
        }
      });

      command::add("printmod", [](const command::params &params) {
        const auto print = [](const std::string_view &msg) -> void {
          fprintf(stdout, "%s\n", msg.data());
          fflush(stdout);

          game::com::Com_Printf(game::consoleChannel_e::CHANNEL_DONT_FILTER,
                                game::consoleLabel_e::DEFAULT, "%s\n",
                                msg.data());
          game::trace("[printmod] {}", msg.data());
        };

        if (params.size() > 0) {
          const std::string field = utils::string::to_lower(params.get(1));

          if (field == "publisherid" || field == "publisher_id" ||
              field == "ugcname" || field == "ugc_name") {
            print(game::ugc::active_mod->publisherId);
          } else if (field == "internal_name" || field == "internalname") {
            print(game::ugc::active_mod->internalName);
          } else if (field == "title") {
            print(game::ugc::active_mod->title);
          } else if (field == "description") {
            print(game::ugc::active_mod->description);
          }
        } else {
          print(game::ugc::active_mod->internalName);
        }
      });

      CL_SetupForNewServerMap_hook.create(
          game::cl::CL_SetupForNewServerMap.get(),
          CL_SetupForNewServerMap_stub);
      LobbyHost_SetMap_hook.create(game::lobby::host::LobbyHost_SetMap.get(),
                                   LobbyHost_SetMap_stub);

      utils::hook::call(game::cl::CL_SetupForNewServerMap.offset(0x81),
                        com_error_missing_map_stub);
    }
  }
};
} // namespace workshop

REGISTER_COMPONENT(workshop::component)

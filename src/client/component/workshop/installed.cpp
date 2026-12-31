#include <std_include.hpp>

#include "workshop.hpp"
#include <loader/component_loader.hpp>

#include <component/scheduler.hpp>
#include <component/toast.hpp>

#include <utils/io.hpp>
#include <utils/string.hpp>

#include <rapidjson/document.h>

#include <RestartManager.h>

#pragma comment(lib, "rstrtmgr.lib")

namespace workshop {
namespace {
constexpr std::chrono::seconds CACHE_TTL = 3s;

std::mutex cache_mutex;
std::vector<installed_item> cache;
std::chrono::steady_clock::time_point cache_time{};
bool cache_valid = false;

std::mutex reload_mutex;
std::vector<std::string> finished_in_match;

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

void invalidate_cache() {
  std::scoped_lock lock(cache_mutex);
  cache_valid = false;
}

bool is_loaded_by_game(const installed_item &item) {
  const game::ugc::UGCItem *active = item.type == game::ZoneType::MOD
                                         ? game::ugc::active_mod.get()
                                         : game::ugc::active_usermap.get();
  return (active->publisherId[0] && (item.id == active->publisherId ||
                                     item.folder == active->publisherId)) ||
         (active->internalName[0] && item.folder == active->internalName);
}

bool is_in_match() {
  return game::com::Com_IsInGame() && !game::com::Com_IsRunningUILevel();
}

void reload_now() {
  invalidate_cache();
  game::cbuf::Cbuf_AddText(game::LOCAL_CLIENT_0, "userContentReload\n");
}
} // namespace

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

std::vector<installed_item> list_installed() {
  std::scoped_lock lock(cache_mutex);
  if (!cache_valid ||
      std::chrono::steady_clock::now() - cache_time > CACHE_TTL) {
    cache.clear();
    recover_misplaced();
    scan_root(root_for(game::ZoneType::MOD), game::ZoneType::MOD, cache);
    scan_root(root_for(game::ZoneType::USERMAP), game::ZoneType::USERMAP,
              cache);
    scan_root(steam_root(), std::nullopt, cache);
    cache_time = std::chrono::steady_clock::now();
    cache_valid = true;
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

  // Called for every catalog row, so stop at the first KB instead of sizing
  // the whole folder
  const auto has_content = [](const std::filesystem::path &folder) {
    std::error_code ec;
    std::uintmax_t total = 0;
    for (std::filesystem::recursive_directory_iterator it(
             folder,
             std::filesystem::directory_options::skip_permission_denied |
                 std::filesystem::directory_options::follow_directory_symlink,
             ec),
         end;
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

namespace {
std::string processes_using(const std::filesystem::path &folder) {
  std::vector<std::wstring> files;
  std::error_code ec;
  for (std::filesystem::recursive_directory_iterator
           it(folder,
              std::filesystem::directory_options::skip_permission_denied, ec),
       end;
       !ec && it != end && files.size() < 1000; it.increment(ec)) {
    std::error_code file_ec;
    if (it->is_regular_file(file_ec))
      files.push_back(it->path().wstring());
  }
  if (files.empty())
    return {};

  DWORD session = 0;
  wchar_t key[CCH_RM_SESSION_KEY + 1]{};
  if (RmStartSession(&session, 0, key) != ERROR_SUCCESS)
    return {};

  std::vector<LPCWSTR> names;
  names.reserve(files.size());
  for (const std::wstring &file : files)
    names.push_back(file.c_str());

  std::string result;
  UINT needed = 0;
  UINT count = 0;
  DWORD reasons = 0;
  if (RmRegisterResources(session, static_cast<UINT>(names.size()),
                          names.data(), 0, nullptr, 0,
                          nullptr) == ERROR_SUCCESS &&
      RmGetList(session, &needed, &count, nullptr, &reasons) ==
          ERROR_MORE_DATA &&
      needed) {
    std::vector<RM_PROCESS_INFO> processes(needed);
    count = needed;
    if (RmGetList(session, &needed, &count, processes.data(), &reasons) ==
        ERROR_SUCCESS) {
      for (UINT i = 0; i < count; ++i) {
        if (!result.empty())
          result += ", ";
        result += std::format("{} (PID {})",
                              utils::string::convert(processes[i].strAppName),
                              processes[i].Process.dwProcessId);
      }
    }
  }
  RmEndSession(session);
  return result;
}
} // namespace

std::filesystem::path install_folder(const std::filesystem::path &download,
                                     const std::string_view &id,
                                     game::ZoneType type) {
  const std::filesystem::path existing = find_installed(id);
  const bool replaces_map =
      existing.parent_path() == root_for(game::ZoneType::USERMAP);
  const bool replaces =
      replaces_map || existing.parent_path() == root_for(game::ZoneType::MOD);

  std::optional<game::ZoneType> kind;
  if (type == game::ZoneType::MOD || type == game::ZoneType::USERMAP) {
    kind = type;
  } else if (const std::optional<game::ZoneType> detected =
                 detect_kind(download)) {
    kind = detected;
  } else if (replaces) {
    kind = replaces_map ? game::ZoneType::USERMAP : game::ZoneType::MOD;
  }
  if (!kind) {
    game::println("[ Workshop ] Could not tell whether {} is a mod or a map",
                  id.data());
    return {};
  }

  const std::filesystem::path root = root_for(*kind);
  const std::filesystem::path target =
      root / (replaces ? existing.filename() : std::filesystem::path(id));
  const std::filesystem::path previous = replaces ? existing : target;
  std::filesystem::path backup = previous;
  backup += ".deleting";

  std::error_code ec;
  std::filesystem::remove_all(backup, ec);
  bool backed_up = false;
  for (int attempt = 0; attempt < 5 && !backed_up; ++attempt) {
    if (attempt)
      std::this_thread::sleep_for(1s);
    ec.clear();
    std::filesystem::rename(previous, backup, ec);
    backed_up = !ec;
    if (!backed_up && !std::filesystem::exists(previous))
      break;
  }
  if (!backed_up && std::filesystem::exists(previous, ec)) {
    const std::string users = processes_using(previous);
    if (users.empty())
      game::println("[ Workshop ] Could not replace {}: a file or folder in "
                    "{} is open in another program",
                    id.data(), previous.string());
    else
      game::println("[ Workshop ] Could not replace {}: its files are in use "
                    "by {}. Close it and try again.",
                    id.data(), users);
    return {};
  }

  std::filesystem::create_directories(root, ec);
  ec.clear();
  std::filesystem::rename(download, target, ec);
  if (ec) {
    ec.clear();
    std::filesystem::copy(download, target,
                          std::filesystem::copy_options::recursive, ec);
    if (ec) {
      game::println("[ Workshop ] Could not install {}: {}", id.data(),
                    ec.message());
      std::error_code restore_ec;
      std::filesystem::remove_all(target, restore_ec);
      if (backed_up)
        std::filesystem::rename(backup, previous, restore_ec);
      invalidate_cache();
      return {};
    }
    std::filesystem::remove_all(download, ec);
  }
  if (backed_up)
    std::filesystem::remove_all(backup, ec);

  const std::filesystem::file_time_type::clock::time_point now =
      std::filesystem::file_time_type::clock::now();
  std::filesystem::last_write_time(target, now, ec);
  invalidate_cache();
  return target;
}

bool delete_installed(const std::string_view &id, std::string &error) {
  if (is_any_download_active() &&
      (queue::current_id().empty() || queue::current_id() == id)) {
    error = "Wait for the current download to finish.";
    return false;
  }

  invalidate_cache();
  bool found = false;
  for (const installed_item &item : list_installed()) {
    if (item.id != id && item.folder != id)
      continue;
    found = true;
    if (is_loaded_by_game(item)) {
      error = "Unload the mod/map before deleting it.";
      return false;
    }

    std::error_code ec;
    std::filesystem::path trash = std::filesystem::path(item.path);
    trash += ".deleting";
    std::filesystem::remove_all(trash, ec);
    std::filesystem::rename(item.path, trash, ec);
    if (ec) {
      error = "Files are in use. Restart the game and try again.";
      return false;
    }
    std::filesystem::remove_all(trash, ec);
  }

  if (!found) {
    error = "Item is not installed.";
    return false;
  }
  scheduler::once(reload_now, scheduler::pipeline::main);
  return true;
}

void request_content_reload(const std::string_view &finished_title) {
  invalidate_cache();
  scheduler::once(
      [finished_title = std::string(finished_title)] {
        if (!is_in_match()) {
          reload_now();
          return;
        }
        std::scoped_lock lock(reload_mutex);
        finished_in_match.push_back(std::string(finished_title));
      },
      scheduler::pipeline::main);
}

class installed final : public client_component {
  DEFINE_COMPONENT_NAME("workshop_installed");

public:
  void post_unpack() override {
    scheduler::loop(
        [] {
          if (is_in_match())
            return;
          std::vector<std::string> titles;
          {
            std::scoped_lock lock(reload_mutex);
            titles.swap(finished_in_match);
          }
          if (titles.empty())
            return;
          reload_now();
          toast::success("Workshop",
                         titles.size() == 1
                             ? titles[0] + " is now available."
                             : std::to_string(titles.size()) +
                                   " downloaded items are now available.");
        },
        scheduler::pipeline::main, 2s);
  }
};
} // namespace workshop

REGISTER_COMPONENT(workshop::installed)

#include <std_include.hpp>

#include "content_trust.hpp"

#include <game/impl/ugc/ugc.hpp>

#include <component/lua/lua_state.hpp>
#include <component/scheduler.hpp>
#include <loader/component_loader.hpp>

#include <utils/io.hpp>
#include <utils/string.hpp>
#include <utils/trust_file.hpp>

namespace content_trust {
namespace {
enum class verdict { nothing_on_disk, trusted, untrusted };

struct content {
  std::string id;
  std::vector<std::filesystem::path> folders;
};

std::mutex trust_mutex;
// Content that matched the trust file in this session, by its folders
std::map<std::vector<std::filesystem::path>,
         std::vector<utils::folder_hash::folder>>
    trusted_content;
// Untrusted code shares its Lua state, loaded files and memory with whatever is
// loaded after it, so neither of these is ever reset
bool blocked = false;
bool powers_used = false;
std::atomic<bool> last_load_refused = false;

std::filesystem::path content_root(std::filesystem::path folder) {
  if (!folder.has_filename()) {
    folder = folder.parent_path();
  }
  return folder.filename() == "zone" ? folder.parent_path() : folder;
}

// Every folder the engine may read this mod or map from
content describe(const game::ZoneType type, const game::ugc::UGCItem &item) {
  content result{.id = std::string(item.publisherId), .folders = {}};
  if (result.id.empty()) {
    return result;
  }

  const auto add = [&](const std::filesystem::path &folder) {
    std::error_code ec;
    // A folder that can't be checked counts as present, and is refused later
    if ((std::filesystem::exists(folder, ec) || ec) &&
        !std::ranges::contains(result.folders, folder)) {
      result.folders.push_back(folder);
    }
  };
  if (item.absolutePathZoneFiles[0]) {
    add(content_root(std::string_view(item.absolutePathZoneFiles)));
  }
  const game::ugc::UGCItem *listed =
      game::ugc::UGC_GetByPublisherId_Impl(type, result.id.c_str());
  if (listed && listed->absolutePathZoneFiles[0]) {
    add(content_root(std::string_view(listed->absolutePathZoneFiles)));
  }
  add(std::filesystem::path(game::sys::Sys_Cwd()) /
      (type == game::ZoneType::MOD ? "mods" : "usermaps") / result.id);
  return result;
}

std::array<content, 2> loaded_content() {
  return {describe(game::ZoneType::MOD, *game::ugc::active_mod),
          describe(game::ZoneType::USERMAP, *game::ugc::active_usermap)};
}

std::optional<std::vector<utils::trust_file::entry>>
read_trust_file(std::string &reason) {
  const std::filesystem::path path =
      game::get_appdata_path() / "trusted_mods.txt";
  std::string data;
  if (!utils::io::file_exists(path)) {
    reason = "there is no trust file";
    return std::nullopt;
  }
  if (utils::io::file_size(path) > utils::trust_file::MAX_SIZE ||
      !utils::io::read_file(path, &data)) {
    reason = "the trust file is too big or unreadable";
    return std::nullopt;
  }
  std::optional<std::vector<utils::trust_file::entry>> entries =
      utils::trust_file::parse(data);
  if (!entries) {
    reason = "the trust file is malformed";
  }
  return entries;
}

// Lua in <game>\boiii also runs inside the game, but no trust entry covers it
bool has_loose_lua(std::string &reason) {
  const std::filesystem::path &root = game::get_boiii_dir_path();
  std::error_code ec;
  if (!std::filesystem::exists(root, ec) && !ec) {
    return false;
  }
  const std::optional<utils::folder_hash::folder> listing =
      utils::folder_hash::list(root, reason);
  if (!listing) {
    reason = "the game's boiii folder cannot be checked: " + reason;
    return true;
  }
  for (const utils::folder_hash::file_entry &file : listing->files) {
    if (utils::string::to_lower(file.path).find(".lua") != std::string::npos) {
      reason = "the game's boiii folder holds Lua files, such as " + file.path;
      return true;
    }
  }
  return false;
}

bool matches_trust_file(const content &target,
                        std::vector<utils::folder_hash::folder> &folders,
                        std::string &reason) {
  const std::optional<std::vector<utils::trust_file::entry>> entries =
      read_trust_file(reason);
  if (!entries) {
    return false;
  }

  for (const std::filesystem::path &root : target.folders) {
    std::optional<utils::folder_hash::folder> folder =
        utils::folder_hash::list(root, reason);
    if (!folder) {
      return false;
    }
    // Hashing takes a while, so skip it when no entry has the right size
    if (!std::ranges::contains(*entries, folder->total_size,
                               &utils::trust_file::entry::size)) {
      reason = "its files match no entry in the trust file";
      return false;
    }
    if (!utils::folder_hash::compute(*folder, reason)) {
      return false;
    }
    const std::string hash = utils::folder_hash::to_hex(folder->hash);
    if (!std::ranges::any_of(
            *entries, [&](const utils::trust_file::entry &entry) {
              return entry.hash == hash && entry.size == folder->total_size;
            })) {
      reason = "its files match no entry in the trust file";
      return false;
    }
    folders.push_back(std::move(*folder));
  }
  return !has_loose_lua(reason);
}

// Compares names, sizes and dates only, which is quick enough to repeat
bool still_unchanged(const std::vector<utils::folder_hash::folder> &folders,
                     std::string &reason) {
  for (const utils::folder_hash::folder &folder : folders) {
    const std::optional<utils::folder_hash::folder> now =
        utils::folder_hash::list(folder.root, reason);
    if (!now) {
      return false;
    }
    if (!std::ranges::equal(now->files, folder.files,
                            [](const utils::folder_hash::file_entry &a,
                               const utils::folder_hash::file_entry &b) {
                              return a.same_listing(b);
                            })) {
      reason = "its files changed while the game was running";
      return false;
    }
  }
  return !has_loose_lua(reason);
}

void block(const content &target, const std::string &reason) {
  if (blocked) {
    return;
  }
  blocked = true;
  game::com::Com_Printf(
      game::consoleChannel_e::CHANNEL_DONT_FILTER,
      game::consoleLabel_e::DEFAULT,
      "[Lua] '%s' is not trusted: %s. File access, web requests, programs and "
      "DLLs stay blocked for all mods and maps until the game restarts.\n",
      target.id.c_str(), reason.c_str());
}

// Blocks everything if the content is not trusted. `recheck` looks at the disk
// again even if the content was found trusted before.
verdict judge(const content &target, const bool recheck) {
  if (target.folders.empty()) {
    return verdict::nothing_on_disk;
  }
  if (blocked) {
    return verdict::untrusted; // Nothing can unlock any more, so don't hash
  }

  std::string reason;
  const auto known = trusted_content.find(target.folders);
  if (known != trusted_content.end()) {
    if (!recheck || still_unchanged(known->second, reason)) {
      return verdict::trusted;
    }
    trusted_content.erase(known);
  } else {
    std::vector<utils::folder_hash::folder> folders;
    if (matches_trust_file(target, folders, reason)) {
      trusted_content.emplace(target.folders, std::move(folders));
      return verdict::trusted;
    }
  }
  block(target, reason);
  return verdict::untrusted;
}

bool loaded_content_is_trusted(const bool recheck) {
  bool any = false;
  for (const content &target : loaded_content()) {
    if (target.id.empty()) {
      continue;
    }
    switch (judge(target, recheck)) {
    case verdict::trusted:
      any = true;
      break;
    case verdict::nothing_on_disk:
      // The placeholder mod that is active while a custom map runs without one
      if (target.id != "usermaps") {
        return false;
      }
      break;
    default:
      return false;
    }
  }
  return any && !blocked;
}

void check_before_scripts_run(game::lua::hks::lua_State *) {
  std::scoped_lock lock(trust_mutex);
  if (!blocked) {
    loaded_content_is_trusted(true);
  }
}

void announce_refusal(const std::string &id) {
  const std::string message =
      "'" + id +
      "' was not loaded. Trusted code has already run, and something that is "
      "not trusted must not run after it. Restart the game to play it.";
  game::com::Com_Printf(game::consoleChannel_e::CHANNEL_DONT_FILTER,
                        game::consoleLabel_e::DEFAULT, "[Lua] %s\n",
                        message.c_str());
  if (game::is_client()) {
    scheduler::once(
        [message] {
          game::ui::UI_OpenErrorPopupWithMessage(
              game::LOCAL_CLIENT_0, game::errorCode::UI, message.c_str());
        },
        scheduler::pipeline::main);
  }
}
} // namespace

bool allow_load(const game::ZoneType type, const game::ugc::UGCItem *item) {
  last_load_refused = false;
  if (!item || !item->publisherId[0]) {
    return true;
  }

  std::scoped_lock lock(trust_mutex);
  const content target = describe(type, *item);
  if (judge(target, true) != verdict::untrusted || !powers_used) {
    return true;
  }
  last_load_refused = true;
  announce_refusal(target.id);
  return false;
}

bool load_refused() { return last_load_refused; }

bool lua_unlocked() {
  std::scoped_lock lock(trust_mutex);
  if (blocked || !loaded_content_is_trusted(false)) {
    return false;
  }
  powers_used = true;
  return true;
}

std::optional<approved_dll> approve_dll(const std::filesystem::path &path,
                                        std::string &error) {
  if (!lua_unlocked()) {
    error = "the loaded mod or map is not trusted";
    return std::nullopt;
  }
  // Windows would add ".dll" to a bare name and load a different file
  if (!path.has_extension()) {
    error = "the name has no extension";
    return std::nullopt;
  }

  std::scoped_lock lock(trust_mutex);
  for (const content &target : loaded_content()) {
    const auto known = trusted_content.find(target.folders);
    if (known == trusted_content.end()) {
      continue;
    }
    for (const utils::folder_hash::folder &folder : known->second) {
      for (const utils::folder_hash::file_entry &entry : folder.files) {
        const std::filesystem::path candidate =
            folder.root / std::filesystem::path(std::u8string(
                              entry.path.begin(), entry.path.end()));
        std::error_code ec;
        if (_wcsicmp(candidate.filename().c_str(), path.filename().c_str()) !=
                0 ||
            !std::filesystem::equivalent(candidate, path, ec) || ec) {
          continue;
        }

        std::optional<utils::folder_hash::locked_file> file =
            utils::folder_hash::locked_file::open(candidate, error);
        if (!file) {
          return std::nullopt;
        }
        const std::optional<utils::folder_hash::digest> hash =
            file->hash(entry.size, error);
        const std::optional<std::filesystem::path> location =
            file->final_path();
        if (!hash || *hash != entry.hash || !location) {
          error = "the file changed after it was checked";
          return std::nullopt;
        }
        return approved_dll{.path = *location, .file = std::move(*file)};
      }
    }
  }
  error = "it is not a file of the trusted mod or map";
  return std::nullopt;
}

class component final : public generic_component {
  DEFINE_COMPONENT_NAME("content_trust");

public:
  void post_unpack() override {
    lua_state::on_state_init(check_before_scripts_run);
  }
};
} // namespace content_trust

REGISTER_COMPONENT(content_trust::component)

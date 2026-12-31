#include <std_include.hpp>

#include "error_help.hpp"
#include "getinfo.hpp"
#include "lua/ui_scripting.hpp"
#include "scheduler.hpp"
#include "script.hpp"

#include <loader/component_loader.hpp>

#include <utils/hook.hpp>
#include <utils/nt.hpp>
#include <utils/string.hpp>
#include <utils/thread.hpp>

#include <rapidjson/document.h>

namespace error_help {
namespace {
constexpr const char *VERIFY_FILES =
    "Verify the game files in Steam (Black Ops III > Properties > Installed "
    "Files > Verify integrity of game files).";

constexpr const char *REDOWNLOAD_FILES =
    "Find and download the missing or damaged files again. In Steam, "
    "'Verify integrity of game files' (Black Ops III > Properties > "
    "Installed Files) finds and re-downloads them. 'Verify files' in the "
    "BOIII launcher shows which files are missing or damaged, so you can "
    "download those again.";

constexpr const char *GPU_FIX =
    "Update or clean-reinstall your graphics driver, remove GPU "
    "overclocks/undervolts and close overlays that hook DirectX (MSI "
    "Afterburner/RTSS, Discord, GeForce Experience).";

const std::unordered_set<std::string> LANGUAGE_PREFIXES{
    "en", "fr", "de", "it", "es", "ea", "ru", "pl", "po",
    "br", "pt", "ja", "ko", "tc", "sc", "cz", "ar"};

const std::unordered_map<std::string, std::string> OVERLAYS{
    {"gameoverlayrenderer64.dll", "the Steam overlay"},
    {"discordhook64.dll", "the Discord overlay"},
    {"rtsshooks64.dll", "RivaTuner Statistics Server (MSI Afterburner)"},
    {"graphics-hook64.dll", "OBS game capture"},
    {"nvspcap64.dll", "the GeForce Experience overlay"},
    {"ow-graphics-hook64.dll", "the Overwolf overlay"}};

const std::unordered_set<std::string> PROXY_DLLS{
    "dxgi.dll",    "d3d11.dll", "d3d9.dll",      "dinput8.dll",
    "version.dll", "winmm.dll", "xinput1_3.dll", "dsound.dll"};

struct manifest_zone {
  std::string component;
  bool required{};
  std::vector<std::string> missing;
};

std::string zone_mode(std::string name) {
  name = utils::string::to_lower(name);
  if (const size_t separator = name.find('_');
      separator != std::string::npos &&
      LANGUAGE_PREFIXES.contains(name.substr(0, separator))) {
    name = name.substr(separator + 1);
  }
  for (const char *mode : {"zm", "mp", "cp", "core"}) {
    if (name.starts_with(std::string(mode) + "_")) {
      return mode;
    }
  }
  return {};
}

std::string mode_label(const std::string &mode) {
  if (mode == "zm") {
    return "Zombies";
  }
  if (mode == "mp") {
    return "Multiplayer";
  }
  if (mode == "cp") {
    return "Campaign";
  }
  if (mode == "core") {
    return "all modes";
  }
  return {};
}

std::optional<manifest_zone> find_manifest_zone(const std::string &zone) {
  std::ifstream stream(game::get_data_path() / "launcher" / "verification.json",
                       std::ios::binary);
  const std::string text((std::istreambuf_iterator<char>(stream)),
                         std::istreambuf_iterator<char>());
  rapidjson::Document manifest;
  if (manifest.Parse(text.c_str()).HasParseError() || !manifest.IsObject() ||
      !manifest.HasMember("files") || !manifest["files"].IsArray()) {
    return std::nullopt;
  }

  const auto entry_path = [](const rapidjson::Value &entry) -> std::string {
    return entry.IsArray() && entry.Size() >= 4 && entry[0].IsString() &&
                   entry[3].IsString()
               ? utils::string::to_lower(entry[0].GetString())
               : std::string{};
  };

  const std::string wanted = "zone/" + utils::string::to_lower(zone) + ".ff";
  const auto &files = manifest["files"].GetArray();
  const auto found = std::ranges::find_if(
      files, [&](const auto &entry) { return entry_path(entry) == wanted; });
  if (found == files.end()) {
    return std::nullopt;
  }

  manifest_zone result;
  result.component = (*found)[3].GetString();
  if (manifest.HasMember("components") && manifest["components"].IsObject() &&
      manifest["components"].HasMember(result.component.c_str())) {
    const rapidjson::Value &info =
        manifest["components"][result.component.c_str()];
    if (info.HasMember("displayName") && info["displayName"].IsString()) {
      result.component = info["displayName"].GetString();
    }
    result.required = info.HasMember("required") && info["required"].IsBool() &&
                      info["required"].GetBool();
  }
  if (!result.required) {
    return result;
  }

  const std::string &component = (*found)[3].GetString();
  const std::string mode = zone_mode(zone);
  for (const auto &entry : files) {
    const std::string path = entry_path(entry);
    if (!path.starts_with("zone/") || !path.ends_with(".ff") ||
        component != entry[3].GetString()) {
      continue;
    }
    const std::string other_mode = zone_mode(path.substr(5));
    if (other_mode == mode || other_mode == "core") {
      std::error_code ec;
      if (!std::filesystem::exists(game::get_game_path() / path, ec)) {
        result.missing.push_back(path.substr(5, path.size() - 8));
      }
    }
  }
  return result;
}

std::string list_missing(const std::vector<std::string> &missing,
                         const std::string &zone) {
  std::vector<std::string> others;
  for (const std::string &name : missing) {
    if (name != utils::string::to_lower(zone)) {
      others.push_back(name);
    }
  }
  if (others.empty()) {
    return {};
  }
  std::string list;
  for (size_t i = 0; i < others.size() && i < 5; ++i) {
    list += (i ? ", " : "") + others[i];
  }
  if (others.size() > 5) {
    list += std::format(" and {} more", others.size() - 5);
  }
  return std::format("\n^7Also missing: {}.", list);
}

std::string explain_zone(const std::string &zone) {
  const size_t separator = zone.find('_');
  const bool language = separator != std::string::npos &&
                        LANGUAGE_PREFIXES.contains(zone.substr(0, separator));
  if (const std::optional<manifest_zone> official = find_manifest_zone(zone)) {
    const std::string language_hint =
        language ? " If you changed the game language, make sure that "
                   "language is installed."
                 : "";
    const std::string mode = mode_label(zone_mode(zone));
    const std::string used_by =
        mode.empty() ? "" : std::format(", used by {}", mode);
    if (official->required) {
      return std::format(
          "^1A game file is missing or damaged: zone '{}' is part of the "
          "{}{}.{}\n^3Fix: ^7{}{}",
          zone, official->component, used_by,
          list_missing(official->missing, zone), REDOWNLOAD_FILES,
          language_hint);
    }
    return std::format(
        "^1A game file is missing or damaged: zone '{}' is part of {}{}, "
        "which is not installed or is incomplete.\n^3Fix: ^7Install {}. If "
        "it is already installed: {}{}",
        zone, official->component, used_by, official->component,
        REDOWNLOAD_FILES, language_hint);
  }
  if (language) {
    return std::format(
        "^1The game's '{}' language files are missing or damaged "
        "(zone '{}' was not found).\n^3Fix: ^7{} If you changed the "
        "game language, make sure that language is installed.",
        zone.substr(0, separator), zone, VERIFY_FILES);
  }
  return std::format(
      "^1A map or mod file is missing or damaged (zone '{}' was not "
      "found). It is not part of the base game, so it most likely comes from "
      "a Workshop map or mod.\n^3Fix: ^7Re-download the map or mod you were "
      "loading. If it keeps happening: {}",
      zone, VERIFY_FILES);
}

std::string explain_missing_level_zone(const std::string &level) {
  const std::string name = utils::string::to_lower(level);
  const std::string mode = zone_mode(name);
  if (mode.empty() || mode == "core") {
    return {};
  }
  for (const std::string &zone : {mode + "_common", mode + "_patch", name}) {
    std::error_code ec;
    if (std::filesystem::exists(game::get_game_path() / "zone" / (zone + ".ff"),
                                ec) ||
        (zone == name && !find_manifest_zone(zone))) {
      continue;
    }
    return explain_zone(zone);
  }
  return {};
}

utils::hook::detour switch_mode_hook;
void switch_mode_stub(const int local_client_num, const game::eModes from_mode,
                      const game::eModes to_mode, const uint32_t flags) {
  static constexpr const char *prefixes[] = {"zm_", "mp_", "cp_"};
  if (to_mode != from_mode && to_mode < game::eModes::COUNT &&
      refuse_missing_mode(prefixes[static_cast<uint32_t>(to_mode)])) {
    return;
  }
  switch_mode_hook.invoke(local_client_num, from_mode, to_mode, flags);
}

void sys_out_of_memory_stub(const char *, int) {
  utils::thread::suspend_other_threads();
  game::show_error(
      "Black Ops III ran out of memory and has to close.\n\nThis usually "
      "happens with very large custom maps, most often together with big "
      "mods. Try the map with fewer or no mods, and close other programs.",
      "Out of memory");
  TerminateProcess(GetCurrentProcess(), 0xFFFFFFFF);
}

std::string gpu_vendor(const std::string &name) {
  if (name.starts_with("nv")) {
    return "NVIDIA ";
  }
  if (name.starts_with("ati") || name.starts_with("amd")) {
    return "AMD ";
  }
  if (name.starts_with("ig")) {
    return "Intel ";
  }
  return {};
}

std::string unprefixed(const char *fmt) {
  return fmt[0] == '\x15' ? fmt + 1 : fmt;
}

template <typename... Args>
void Com_Error_Explained(const char *file, const int32_t line,
                         const game::errorParm code, const std::string &help,
                         const char *fmt, const Args... args) {
  game::com::Com_Error_(file, line, code, "\x15%s\n\n^7Error: %s", help.c_str(),
                        utils::string::va(unprefixed(fmt).c_str(), args...));
}

template <typename... Args>
void Sys_Error_Explained(const std::string &help, const char *fmt,
                         const Args... args) {
  game::sys::Sys_Error("%s\n\nError: %s", help.c_str(),
                       utils::string::va(fmt, args...));
}

std::string explain_default_asset(const char *asset, const char *type) {
  return std::format(
      "^1The game is missing a file it needs: '{}' ({}).\n^3Fix: ^7If you are "
      "playing a Workshop map or mod, re-download or update it. Otherwise: {}",
      asset, std::string_view(asset).ends_with(".lua") ? "a UI script" : type,
      VERIFY_FILES);
}

constexpr const char *LUI_OUT_OF_MEMORY_HELP =
    "^1The menu/HUD system (LUI) ran out of memory.\n^3Fix: ^7Restart the "
    "game. Mods with custom UI scripts are the most common cause, so try "
    "without them. If it happens without mods, please report it.";

void Com_Error_ZoneNotFound(const char *file, const int32_t line,
                            const game::errorParm code, const char *fmt,
                            const char *zone) {
  Com_Error_Explained(file, line, code, explain_zone(zone), fmt, zone);
}

void Com_Error_MissingConfig(const char *file, const int32_t line,
                             const game::errorParm code, const char *fmt,
                             const char *config) {
  Com_Error_Explained(
      file, line, code,
      std::format("^1A required game file is missing or damaged (config file "
                  "'{}' was not found).\n^3Fix: ^7{}",
                  config, VERIFY_FILES),
      fmt, config);
}

void Com_Error_DirectX(const char *file, const int32_t line,
                       const game::errorParm code, const char *fmt,
                       const char *error, const uint32_t result) {
  const std::string_view name(error);
  if (!name.starts_with("DXGI_ERROR_DEVICE_") &&
      name != "DXGI_ERROR_DRIVER_INTERNAL_ERROR") {
    game::com::Com_Error_(file, line, code, fmt, error, result);
    return;
  }
  Com_Error_Explained(
      file, line, code,
      std::format("^1Your graphics card stopped responding (DirectX reported "
                  "{}). This is a graphics driver crash or timeout, not a "
                  "problem with the game files.\n^3Fix: ^7{}",
                  error, GPU_FIX),
      fmt, error, result);
}

void Com_Error_AssetLimit(const char *file, const int32_t line,
                          const game::errorParm code, const char *fmt,
                          const int32_t limit, const char *type) {
  Com_Error_Explained(
      file, line, code,
      std::format(
          "^1The map or mods loaded more '{}' assets than the game allows "
          "(limit: {}){}.\n^3Fix: ^7Disable some mods, or ask the map/mod "
          "author to reduce the number of {} assets.",
          type, limit,
          std::string_view(type) == "scriptparsetree"
              ? " - these are GSC/CSC script files"
              : "",
          type),
      fmt, limit, type);
}

void Com_Error_DefaultAsset(const char *file, const int32_t line,
                            const game::errorParm code, const char *fmt,
                            const char *default_asset, const char *type,
                            const char *asset) {
  Com_Error_Explained(file, line, code, explain_default_asset(asset, type), fmt,
                      default_asset, type, asset);
}

void Sys_Error_DefaultAsset(const char *fmt, const char *type,
                            const char *asset) {
  Sys_Error_Explained(strip_colors(explain_default_asset(asset, type)), fmt,
                      type, asset);
}

void Com_Error_GameSettings(const char *file, const int32_t line,
                            const game::errorParm code, const char *fmt) {
  Com_Error_Explained(
      file, line, code,
      "^1The game settings could not be received from the server while "
      "connecting. This is a connection or server problem, not a problem "
      "with your game files.\n^3Fix: ^7Try connecting again or join a "
      "different server.",
      fmt);
}

constexpr char HELP_CONFIGSTRING_OVERFLOW[] =
    "^1The map or mods use more unique models, effects, sounds or text than "
    "the game can track.\n^3Fix: ^7This is a limit in the map or mod itself. "
    "Use fewer mods together, or report it to the map/mod author.";
constexpr char HELP_NO_FREE_ENTITIES[] =
    "^1The game ran out of entities (too many objects exist at once, such as "
    "zombies, pickups or effects).\n^3Fix: ^7This is a limit in the map or "
    "mod. Restart the match, and report it to the map/mod author if it keeps "
    "happening.";
constexpr char HELP_ITEM_LIMIT[] =
    "^1The map or mods loaded more items of one type than the game "
    "allows.\n^3Fix: ^7Disable some mods, or report it to the map/mod author.";
constexpr char HELP_SCRIPT_STACK_OVERFLOW[] =
    "^1A script called itself too many times (script stack overflow), usually "
    "endless recursion in a map or mod script.\n^3Fix: ^7Report it to the "
    "map/mod author, or play without that mod.";
constexpr char HELP_SCRIPT_STRINGS[] =
    "^1Scripts created more text values than the game can store.\n^3Fix: "
    "^7This is a problem in a map or mod script. Report it to the map/mod "
    "author, or play without that mod.";
constexpr char HELP_MISSING_SCRIPT_FUNCTION[] =
    "^1A script calls a function that does not exist. The map or mod scripts "
    "are incomplete, or a mod does not match the map.\n^3Fix: ^7Update or "
    "re-download the map and mods, and only combine mods made to work "
    "together.";
constexpr char HELP_GAME_MISMATCH[] =
    "^1Your game and the server are not running the same mod or "
    "version.\n^3Fix: ^7Load the same mod as the server (or none), and make "
    "sure both are up to date.";
constexpr char HELP_CONFIGSTRING_MISMATCH[] =
    "^1Your game and the server disagree about the match data (models, "
    "effects or settings).\n^3Fix: ^7Your game and the server are probably "
    "not on the same BOIII version or mod files. Update BOIII, load the same "
    "mod as the server, or join another server.";
constexpr char HELP_RELIABLE_CYCLED_OUT[] =
    "^1The server sent updates faster than your game could confirm them, so "
    "the connection fell out of sync.\n^3Fix: ^7This is usually a lag spike or "
    "a server script/mod sending too many updates at once. Join again. If it "
    "keeps happening on this server, the server or its mods are the cause.";
constexpr char HELP_MISSING_MAP[] =
    "^1You do not have the map this server is running.\n^3Fix: ^7Download it "
    "from the Steam Workshop or the launcher's Workshop tab, then join again.";
constexpr char HELP_MISSING_MOD[] =
    "^1This server uses a mod you do not have installed.\n^3Fix: ^7Download it "
    "from the Steam Workshop or the launcher's Workshop tab, then join again.";
constexpr char HELP_ZONE_LIMIT[] =
    "^1Too many map and mod files are loaded at once.\n^3Fix: ^7Unload the "
    "current mod or use fewer mods together.";
constexpr char HELP_INVALID_FILE[] =
    "^1A game file is missing or damaged.\n^3Fix: ^7If it belongs to a "
    "Workshop map or mod, re-download it. Otherwise: Verify the game files in "
    "Steam (Black Ops III > Properties > Installed Files > Verify integrity of "
    "game files).";
constexpr char HELP_DAMAGED_FASTFILE[] =
    "^1A game data file (fast file) is damaged or incomplete.\n^3Fix: ^7If it "
    "belongs to a Workshop map or mod, re-download it. Otherwise: Verify the "
    "game files in Steam (Black Ops III > Properties > Installed Files > "
    "Verify integrity of game files).";
constexpr char HELP_OUT_OF_MEMORY[] =
    "^1The game ran out of memory while loading the map.\n^3Fix: ^7Close other "
    "programs and restart the game. Very large custom maps can need more "
    "memory than the game is able to use.";
constexpr char HELP_LOCAL_ENTITY_LIMIT[] =
    "^1The map uses more client-side entities than the game allows.\n^3Fix: "
    "^7This is a limit in the map itself. Report it to the map author.";

template <const char *Help, typename... Args>
void Com_Error_WithHelp(const char *file, const int32_t line,
                        const game::errorParm code, const char *fmt,
                        const Args... args) {
  Com_Error_Explained(file, line, code, Help, fmt, args...);
}

template <const char *Help, typename... Args>
void Sys_Error_WithHelp(const char *fmt, const Args... args) {
  Sys_Error_Explained(strip_colors(Help), fmt, args...);
}

template <typename Stub>
void hook_calls(const std::initializer_list<uintptr_t> client_sites,
                const std::initializer_list<uintptr_t> server_sites,
                Stub *stub) {
  for (const uintptr_t site : game::is_server() ? server_sites : client_sites) {
    utils::hook::call(game::relocate(site), stub);
  }
}

std::string explain_server_timeout() {
  if (!getinfo::is_host()) {
    return "^1The server stopped sending updates to your game.\n^3Fix: ^7The "
           "server froze or crashed, or your connection dropped. Check your "
           "internet connection and join again, or try another server.";
  }
  using namespace game::scr;
  std::unordered_map<std::string, int32_t> seen;
  for (int32_t sample = 0; sample < 40; ++sample) {
    if (vm::gScrVmPub->server.function_count > 0) {
      std::string chain;
      for (const script::script_frame &frame :
           script::get_script_frames(scriptInstance_t::SERVER)) {
        if (!frame.file.empty()) {
          chain += std::format("\n  {} ({}:{})", frame.function, frame.file,
                               frame.line);
        }
      }
      if (!chain.empty()) {
        ++seen[chain];
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
  }
  if (!seen.empty()) {
    const auto hottest = std::ranges::max_element(
        seen, {}, [](const auto &entry) { return entry.second; });
    for (const auto &[chain, count] : seen) {
      game::println("Server script samples {}/40:{}", count, chain);
    }
    return std::format(
        "^1Your game's server froze while running a script, so it "
        "stopped sending updates.\n^3Scripts:^7{}\n^3Fix: ^7This script "
        "runs without waiting, usually a loop without a wait. Report it to "
        "the map/mod author with this location, or play without that mod.",
        hottest->first);
  }
  return "^1Your game's server stopped responding, so it stopped sending "
         "updates.\n^3Fix: ^7This is usually a map or mod script doing too "
         "much at once. Try without mods, or start the game with -scr-debug "
         "to find the script that does not wait.";
}

void Com_Error_ServerTimeout(const char *file, const int32_t line,
                             const game::errorParm code, const char *fmt) {
  Com_Error_Explained(file, line, code, explain_server_timeout(), fmt);
}

std::string clientfield_report;

std::string loose_script_file(const std::string &name) {
  std::string relative = script::script_path(name);
  for (const std::filesystem::path &root :
       {game::get_boiii_dir_path(), game::get_data_path()}) {
    std::error_code ec;
    if (std::filesystem::exists(root / relative, ec)) {
      return (root / relative).generic_string();
    }
  }
  return relative;
}

bool script_contains(const game::scr::ScriptParseTree *tree,
                     const std::string &needle) {
  return tree && tree->name && tree->buffer &&
         std::string_view(reinterpret_cast<const char *>(tree->buffer),
                          tree->len)
                 .find(needle) != std::string_view::npos;
}

std::vector<std::string> scripts_registering(const std::string &field) {
  struct search {
    std::string needle;
    std::vector<std::string> files;
  } data{.needle = field + '\0', .files = {}};

  script::for_each_loaded_script([&](const game::scr::ScriptParseTree &tree) {
    if (script_contains(&tree, data.needle)) {
      data.files.push_back(loose_script_file(tree.name));
    }
  });

  game::db::xasset::DB_EnumXAssets(
      game::db::xasset::XAssetType::SCRIPTPARSETREE,
      [](const game::db::xasset::XAssetHeader header, void *context) {
        search &data = *static_cast<search *>(context);
        const game::scr::ScriptParseTree *tree = header.scriptParseTree;
        if (!script_contains(tree, data.needle)) {
          return;
        }
        std::string file = tree->name;
        if (const game::scr::ScriptParseTree *loose =
                script::get_loaded_script(tree->name);
            loose && loose != tree) {
          file += ", replaced by " + loose_script_file(tree->name);
        }
        data.files.push_back(std::move(file));
      },
      &data, true);

  return data.files;
}

void clientfield_mismatches_printf(game::consoleChannel_e, game::consoleLabel_e,
                                   const char *, const char *mismatches) {
  clientfield_report.clear();
  std::vector<std::string> fields;
  for (const std::string &line :
       utils::string::split(std::string(mismatches), '\n')) {
    const size_t end = line.rfind('\'');
    const size_t start =
        end == std::string::npos || end == 0 ? end : line.rfind('\'', end - 1);
    if (start == std::string::npos) {
      continue;
    }
    std::string field = line.substr(start + 1, end - start - 1);
    if (std::ranges::find(fields, field) != fields.end()) {
      continue;
    }
    clientfield_report += line + "\n";
    for (const std::string &file : scripts_registering(field)) {
      clientfield_report += "  " + file + "\n";
    }
    fields.push_back(std::move(field));
  }
}

utils::hook::detour cl_check_clientfield_checksum_hook;
void cl_check_clientfield_checksum_stub(const int32_t server_checksum) {
  game::EngineDependentDvarMut debug = *game::com_clientfieldsdebug;
  if (server_checksum != *game::cl::cl_clientFieldChecksum &&
      !debug.get_bool()) {
    debug.set(true);
    scheduler::once([] { (*game::com_clientfieldsdebug).set(false); },
                    scheduler::pipeline::main);
  }
  cl_check_clientfield_checksum_hook.invoke<void>(server_checksum);
}

utils::hook::detour ui_error_popup_hook;
void ui_error_popup_stub(const game::LocalClientNum_t local_client,
                         const game::errorCode error_code,
                         const char *message) {
  if (message && *message) {
    game::println("[Popup] {}", message);
  }
  ui_error_popup_hook.invoke<void>(local_client, error_code, message);
  scheduler::once(
      [] {
        ui_scripting::run_lua(
            "if FitMessageDialogs then FitMessageDialogs() end",
            "fit_message_dialogs");
      },
      scheduler::pipeline::renderer, 100ms);
}

void Com_Error_ServerDisconnected(const char *file, const int32_t line,
                                  const game::errorParm code, const char *fmt,
                                  const char *message) {
  if (!clientfield_report.empty()) {
    const std::string report = std::exchange(clientfield_report, {});
    Com_Error_Explained(
        file, line, code,
        "^1Your game and the server scripts register different clientfields:"
        "\n^7" +
            report +
            "^3Fix: ^7Remove or update the script that is replaced or only "
            "registers the field on one side.",
        fmt, message);
    return;
  }
  const std::string_view text(message);
  if (text.ends_with(" 57475")) {
    Com_Error_Explained(
        file, line, code,
        "^1The server rejected your player stats.\n^3Fix: ^7Your saved stats "
        "do not match what the server expects. Join again; if it keeps "
        "happening, reset your stats for this mode in Stats settings.",
        fmt, message);
    return;
  }
  if (text.ends_with(" 746")) {
    Com_Error_Explained(file, line, code,
                        "^1The server rejected your clan tag.\n^3Fix: ^7Change "
                        "or clear your clan tag, then join again.",
                        fmt, message);
    return;
  }
  game::com::Com_Error_(file, line, code, fmt, message);
}

void Com_Error_MissingBsp(const char *file, const int32_t line,
                          const game::errorParm code, const char *fmt,
                          const char *map) {
  if (std::string_view(map).find("core_frontend") == std::string_view::npos) {
    const std::string name = std::filesystem::path(map).stem().string();
    Com_Error_Explained(
        file, line, code,
        std::filesystem::exists(std::format("zone/{}.ff", name))
            ? std::format("^1The server changed to '{}' while you were "
                          "joining, so your game loaded the wrong map.\n^3Fix: "
                          "^7Join the server again.",
                          name)
            : std::format("^1You don't have the map '{}' installed.\n^3Fix: "
                          "^7Install the DLC or Workshop map it comes from, or "
                          "join another server.",
                          name),
        fmt, map);
    return;
  }

  game::println("[Com][Error] {}",
                utils::string::va(unprefixed(fmt).c_str(), map));
  scheduler::once(
      [] {
        game::ui::UI_OpenErrorPopupWithMessage(
            game::LOCAL_CLIENT_0, game::errorCode::NONE,
            "Missing map BSP detected.\nYou are probably in the main menu or "
            "not currently playing a map.");
      },
      scheduler::pipeline::main, 500ms);
}
} // namespace

bool refuse_missing_mode(const std::string &level) {
  const std::string help = explain_missing_level_zone(level);
  if (help.empty()) {
    return false;
  }
  scheduler::once(
      [help] {
        game::ui::UI_OpenErrorPopupWithMessage(
            game::LOCAL_CLIENT_0, game::errorCode::NONE, help.c_str());
      },
      scheduler::pipeline::main);
  return true;
}

void Com_Error_LuiOutOfMemory(const char *file, const int32_t line,
                              const game::errorParm code, const char *fmt) {
  Com_Error_Explained(file, line, code, LUI_OUT_OF_MEMORY_HELP, fmt);
}

void Sys_Error_LuiOutOfMemory(const char *fmt) {
  Sys_Error_Explained(strip_colors(LUI_OUT_OF_MEMORY_HELP), fmt);
}

std::string strip_colors(const std::string &text) {
  std::string plain;
  plain.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\x15') {
      continue;
    }
    if (text[i] == '^' && i + 1 < text.size() && text[i + 1] >= '0' &&
        text[i + 1] <= '9') {
      ++i;
      continue;
    }
    plain += text[i];
  }
  return plain;
}

std::string explain_module(const std::filesystem::path &module_path) {
  const std::string name =
      utils::string::to_lower(module_path.filename().string());
  const std::string path = utils::string::to_lower(module_path.string());

  if (const auto overlay = OVERLAYS.find(name); overlay != OVERLAYS.end()) {
    return std::format(
        "^1The crash happened inside {} ({}).\n^3Fix: ^7Disable {} "
        "for this game and try again.",
        overlay->second, name, overlay->second);
  }

  if (path.find("\\driverstore\\") != std::string::npos) {
    return std::format("^1The crash happened inside your {}graphics driver "
                       "({}).\n^3Fix: ^7{}",
                       gpu_vendor(name), name, GPU_FIX);
  }

  std::error_code error;
  if (std::filesystem::equivalent(module_path.parent_path(),
                                  game::get_game_path(), error)) {
    if (PROXY_DLLS.contains(name)) {
      return std::format(
          "^1The crash happened inside '{}' in the game folder, which is not "
          "part of the game (for example ReShade or another mod "
          "loader).\n^3Fix: ^7"
          "Remove or update '{}' in the game folder.",
          name, name);
    }
    return {};
  }

  char windows[MAX_PATH]{};
  GetWindowsDirectoryA(windows, MAX_PATH);
  if (path.starts_with(utils::string::to_lower(windows))) {
    if (name == "d3d11.dll" || name == "dxgi.dll" || name == "d3d9.dll") {
      return std::format("^1The crash happened inside DirectX ({}), which is "
                         "usually caused by the graphics driver or an "
                         "overlay.\n^3Fix: ^7{}",
                         name, GPU_FIX);
    }
    return {};
  }

  return std::format(
      "^1The crash happened inside '{}' ({}), which is not part of the game. "
      "It was loaded into the game by other software, such as an overlay, "
      "recorder, monitoring/RGB tool or antivirus.\n^3Fix: ^7Close or "
      "uninstall "
      "that software, or add the game folder to its exclusions.",
      name, module_path.string());
}

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("error_help");

  void post_unpack() override {
    if (game::is_client()) {
      utils::hook::set<uint8_t>(0x1420EBA93_g, 0xEB);
      utils::hook::jump(0x14135CAB9_g, Com_Error_ServerTimeout);
      utils::hook::jump(0x142245108_g,
                        static_cast<void (*)(const char *, int32_t,
                                             game::errorParm, const char *)>(
                            Com_Error_WithHelp<HELP_CONFIGSTRING_MISMATCH>));
      hook_calls({0x14131FCBD}, {},
                 Com_Error_WithHelp<HELP_RELIABLE_CYCLED_OUT>);
      hook_calls({0x14134CAE2}, {}, Com_Error_ServerDisconnected);
      ui_error_popup_hook.create(game::ui::UI_OpenErrorPopupWithMessage,
                                 ui_error_popup_stub);
      cl_check_clientfield_checksum_hook.create(
          game::cl::CL_CheckClientFieldChecksum.get(),
          cl_check_clientfield_checksum_stub);
      utils::hook::call(
          game::bg::BG_PrintClientFieldMismatches_PrintfCall.get(),
          clientfield_mismatches_printf);
    }

    hook_calls({0x1414251A9}, {0x1401DA2BE}, Com_Error_ZoneNotFound);
    hook_calls({0x141C46B19}, {0x140338B8E}, Com_Error_DirectX);
    hook_calls({0x14141F84B}, {0x1401D48E0}, Com_Error_AssetLimit);
    hook_calls({0x14141FF0A}, {0x1401D4FC2}, Com_Error_DefaultAsset);
    hook_calls({0x141425CA3}, {0x1401DAE9C}, Sys_Error_DefaultAsset);
    hook_calls({0x1413653DD}, {0x140195DD7}, Com_Error_GameSettings);
    hook_calls({0x1420E08C5}, {}, Com_Error_MissingConfig);
    hook_calls({0x14141FEC2}, {}, Com_Error_MissingBsp);
    hook_calls(
        {0x141B68E31, 0x141B755A3, 0x141B75A53, 0x141B75C53},
        {0x140305CDE, 0x140308AB6, 0x140308F76, 0x140309176},
        Com_Error_WithHelp<HELP_CONFIGSTRING_OVERFLOW, int32_t, const char *>);
    hook_calls({0x141B750D2}, {0x1403085F7},
               Com_Error_WithHelp<HELP_NO_FREE_ENTITIES>);
    hook_calls({0x141B752B5}, {0x1403087D8},
               Com_Error_WithHelp<HELP_NO_FREE_ENTITIES>);
    hook_calls({0x141062C74}, {0x14012422A},
               Com_Error_WithHelp<HELP_NO_FREE_ENTITIES>);
    hook_calls({0x1420F561B, 0x1420F5C26}, {0x1405087A1, 0x140508D7B},
               Com_Error_WithHelp<HELP_NO_FREE_ENTITIES>);
    hook_calls({0x1400A482C, 0x1400A493C, 0x1400A4A5A, 0x1400A4B5C, 0x1400A4C6C,
                0x1400A4D7C, 0x1400A4E8C, 0x1400A4F9C, 0x1400A50AC, 0x1400A6419,
                0x1400A6569, 0x1400A66B9, 0x1400A6809, 0x1400A6959, 0x1400A6AA9,
                0x1400A6BF9, 0x1400A6D49, 0x1400A6F43},
               {0x1400431EF, 0x1400432F5, 0x14004377E, 0x140043988},
               Com_Error_WithHelp<HELP_ITEM_LIMIT, const char *, int32_t,
                                  const char *>);
    hook_calls({0x1412E953F, 0x1412E9691, 0x1412E9711, 0x1412E97C2, 0x1412E9842,
                0x1412E98D1, 0x1412E9A12, 0x1412E9A92, 0x1412E9D82, 0x1412E9DFA,
                0x1412E9E6C, 0x1412E9FE4, 0x1412EA07C, 0x1412EC8A4},
               {0x14016ED9F, 0x14016EEF1, 0x14016F092, 0x14016F112, 0x14016F1A1,
                0x14016F2E2, 0x14016F362, 0x14016F652, 0x14016F6CA, 0x14016F73C,
                0x14016F8B4, 0x14016F94C, 0x140172254},
               Sys_Error_WithHelp<HELP_SCRIPT_STACK_OVERFLOW>);
    hook_calls({0x1412D8A82, 0x1412D8B7A}, {0x140164EDE, 0x140164FDC},
               Com_Error_WithHelp<HELP_SCRIPT_STRINGS>);
    hook_calls(
        {0x140093DF6, 0x141AA144B, 0x141AA1563, 0x141AA15E4, 0x141AA1665,
         0x141AA16E6, 0x141AA1767, 0x141AA17E8, 0x141AA1869, 0x141AA18EA,
         0x141AA196B, 0x141AA19EC, 0x141AA1A6D, 0x141AA1AEE, 0x141AA1B6F,
         0x141AA1BF0, 0x141AA1C71, 0x141AA1CF2, 0x141AA1D73, 0x141AA1DF4,
         0x141AA1EBD, 0x141AA1F3E, 0x141AA2513, 0x141AA25EF, 0x141AA2683,
         0x141AA2717, 0x141AA27AB, 0x141AA285B, 0x141AA28F6, 0x141AA2993,
         0x141AA2A27, 0x141AA2ABB, 0x141AA2B4F, 0x141AA2BE3, 0x141AA2C77,
         0x141AA2D0B, 0x141AA2D9F, 0x141AA2E33, 0x141AA2EC7, 0x141AA2F5B,
         0x141AA359E},
        {0x140039219, 0x1402D710E, 0x1402D7226, 0x1402D72AA, 0x1402D732E,
         0x1402D73B2, 0x1402D7436, 0x1402D74BA, 0x1402D753E, 0x1402D75C2,
         0x1402D7646, 0x1402D76CA, 0x1402D774E, 0x1402D77D2, 0x1402D7856,
         0x1402D78DA, 0x1402D795E, 0x1402D79E2, 0x1402D7A66, 0x1402D7AEA,
         0x1402D7BB6, 0x1402D81A6, 0x1402D8292, 0x1402D8329, 0x1402D83C0,
         0x1402D8457, 0x1402D850A, 0x1402D85A8, 0x1402D8648, 0x1402D86DF,
         0x1402D8776, 0x1402D880D, 0x1402D88A4, 0x1402D893B, 0x1402D89D2,
         0x1402D8A69, 0x1402D8B00, 0x1402D8B97, 0x1402D8C2E, 0x1402D9261},
        Com_Error_WithHelp<HELP_MISSING_SCRIPT_FUNCTION, const char *,
                           const char *>);
    hook_calls({0x1416466F2}, {0x14026CCA7},
               Com_Error_WithHelp<HELP_MISSING_SCRIPT_FUNCTION, const char *,
                                  const char *>);
    hook_calls(
        {0x1408F2BF4}, {0x1400E2AD9},
        Com_Error_WithHelp<HELP_GAME_MISMATCH, const char *, const char *>);
    hook_calls({0x14135A241, 0x1421E9AA1}, {0x14017D7B4, 0x14052BCF6},
               Com_Error_WithHelp<HELP_MISSING_MAP>);
    hook_calls({0x14135CDC1}, {0x140191907},
               Com_Error_WithHelp<HELP_MISSING_MOD>);
    hook_calls({0x141423AA5}, {0x1401D8B2E},
               Com_Error_WithHelp<HELP_ZONE_LIMIT>);
    hook_calls({0x1425F2F25, 0x1425F3049, 0x1425F3455, 0x1425F357E, 0x1425F3BFA,
                0x1426705E7},
               {0x1406EAFFC},
               Com_Error_WithHelp<HELP_INVALID_FILE, const char *>);
    hook_calls(
        {0x1420F2DF7}, {0x140507AE7},
        Sys_Error_WithHelp<HELP_DAMAGED_FASTFILE, const char *, const char *>);
    hook_calls({0x1413F0009, 0x1413F05C5}, {0x1401A5340, 0x1401A58D7},
               Com_Error_WithHelp<HELP_DAMAGED_FASTFILE, const char *>);
    if (game::is_client()) {
      switch_mode_hook.create(game::com::Com_SwitchMode, switch_mode_stub);
      utils::hook::jump(game::sys::Sys_OutOfMemErrorInternal.get(),
                        sys_out_of_memory_stub);
    }
    hook_calls({0x14224F266}, {},
               Com_Error_WithHelp<HELP_OUT_OF_MEMORY, int64_t, int64_t, int64_t,
                                  int64_t>);
    hook_calls({0x14224F400}, {},
               Com_Error_WithHelp<HELP_OUT_OF_MEMORY, int64_t, int64_t, int64_t,
                                  int64_t>);
    hook_calls(
        {0x1408F321B}, {0x1400E3185},
        Com_Error_WithHelp<HELP_LOCAL_ENTITY_LIMIT, int32_t, int32_t, int32_t>);
  }
};
} // namespace error_help

REGISTER_COMPONENT(error_help::component)

#pragma once

#include <game/game.hpp>

#include <utils/folder_hash.hpp>

// Decides whether Lua may use files, web requests, programs and DLLs. Only
// content listed in %LOCALAPPDATA%\boiii\trusted_mods.txt may, and only the
// owner edits that file: see docs/trusting-mods.md.
namespace content_trust {
// Call before a mod or custom map is loaded; nullptr means none. False means it
// must not be loaded: trusted code has already used its extra powers and what
// it changed can only be undone by restarting the game.
bool allow_load(game::ZoneType type, const game::ugc::UGCItem *item);

// True after allow_load last refused something
bool load_refused();

// True if every loaded mod and custom map is trusted, and at least one is.
// Call it each time a restricted function runs, just before it runs.
bool lua_unlocked();

struct approved_dll {
  std::filesystem::path path;
  // Keeps the file from being changed, so hold it until the DLL is loaded
  utils::folder_hash::locked_file file;
};

// Finds a DLL among the hashed files of the loaded, trusted content and checks
// that it is still the file that was hashed
std::optional<approved_dll> approve_dll(const std::filesystem::path &path,
                                        std::string &error);
} // namespace content_trust

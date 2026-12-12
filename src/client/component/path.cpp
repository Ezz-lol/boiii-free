#include <std_include.hpp>

#include "path.hpp"

#ifndef NDEBUG
#include <utils/string.hpp>
#endif

namespace path {

std::filesystem::path resolve(std::filesystem::path path, std::error_code &ec) {
  while (!ec && std::filesystem::exists(path, ec) && !ec &&
         std::filesystem::is_symlink(path, ec) && !ec) {
    path = std::filesystem::weakly_canonical(path, ec);
  }

  return path;
}

const std::filesystem::path &cwd() {
  static const std::filesystem::path path = std::filesystem::current_path();
  return path;
}

const std::filesystem::path &root() {
  static const std::filesystem::path path = cwd().root_path();
  return path;
}

const std::filesystem::path &players_directory() {
  static const std::filesystem::path path =
      std::filesystem::weakly_canonical(cwd() / "players");
  return path;
}

const std::filesystem::path &boiii_players_directory() {
  static const std::filesystem::path path =
      std::filesystem::weakly_canonical(cwd() / "boiii_players");
  return path;
}

const std::filesystem::path &steam_workshop_content_directory() {
  static const std::filesystem::path path = std::filesystem::weakly_canonical(
      cwd() / "../../workshop/content" / game::APP_ID_STR);
  return path;
}

bool have_steam_workshop_content_directory() {
  static const bool result =
      std::filesystem::exists(steam_workshop_content_directory());
  return result;
}

const std::filesystem::path &usermaps_directory() {
  static const std::filesystem::path path =
      std::filesystem::weakly_canonical(cwd() / "usermaps");
  return path;
}

const std::filesystem::path &mods_directory() {
  static const std::filesystem::path path =
      std::filesystem::weakly_canonical(cwd() / "mods");
  return path;
}

const std::filesystem::path &lpc_directory() {
  static const std::filesystem::path path =
      std::filesystem::weakly_canonical(cwd() / "LPC");
  return path;
}

bool reparent(std::filesystem::path &path, const std::filesystem::path &current,
              const std::filesystem::path &replacement) {
  if (path == current) {
    path = replacement;
    return true;
  }

  std::error_code ec;
  const std::filesystem::path rel = relative(path, current, ec);
  if (!rel.empty() && rel.native()[0] != '.') {
    path = replacement / std::move(rel);
    return true;
  }
  return false;
}

std::filesystem::path strip_parts(const std::filesystem::path &p,
                                  size_t count) {
  if (p.empty() || p.begin() == p.end()) {
    return {};
  }

  std::filesystem::path::iterator it = p.begin();
  std::advance(it, count);

  std::filesystem::path result;
  for (; it != p.end(); ++it) {
    result /= *it; // Append each subsequent part
  }

  return result;
}

bool try_replace_workshop_root(std::filesystem::path &path) {
  if (!have_steam_workshop_content_directory()) {

    // Calculate relative path once to avoid duplicate reparent overhead
    std::error_code ec;
    const std::filesystem::path rel = std::filesystem::relative(
        path, steam_workshop_content_directory(), ec);
    // Check if path is a child of the Steam workshop content directory
    if (!rel.empty() && rel.native()[0] != '.') {
      const std::filesystem::path rel_zone_parented =
          part_count(rel) == 1 ? std::move(rel) / "zone"
                               : part(rel, 0) / "zone" / strip_parts(rel, 1);
      const std::filesystem::path in_usermaps_tree =
          usermaps_directory() / rel_zone_parented;

      if (std::filesystem::exists(in_usermaps_tree)) {
        path = in_usermaps_tree;
        return true;
      }

      const std::filesystem::path in_mods_tree =
          mods_directory() / std::move(rel_zone_parented);
      path = in_mods_tree;
      return true;
    }
  }
  return false;
}

std::filesystem::path normalize(const std::filesystem::path &path) {
  static const ParentMatch parent_replacements[] = {
      {.parent = players_directory(), .replacement = boiii_players_directory()},
      {.parent = root() / "LPC", .replacement = lpc_directory()},
      {.parent = "\\LPC", .replacement = lpc_directory()}};

  std::error_code ec;
  std::filesystem::path canonicalized =
      std::filesystem::weakly_canonical(path, ec);
  if (ec) {
    return path;
  }

  if (!try_replace_workshop_root(canonicalized)) {
    for (size_t i = 0; i < std::size(parent_replacements) &&
                       !reparent(canonicalized, parent_replacements[i]);
         ++i) {
    }
  }

#ifndef NDEBUG
  const std::string path_str = utils::string::convert(path.native());
  const std::string canonicalized_str =
      utils::string::convert(canonicalized.native());
  game::trace(R"([Path] Normalized "{}" -> "{}")", path_str, canonicalized_str);
#endif

  return canonicalized;
}

} // namespace path

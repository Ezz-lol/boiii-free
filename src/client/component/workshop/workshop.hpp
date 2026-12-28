#pragma once

#include <cstdint>
#include <filesystem>
#include <game/game.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace workshop {
bool is_xzone_loaded(const char *zone_name);
bool are_xzones_loading();

std::string get_mod_publisher_id();
std::string get_mod_resized_name();

// What tells two versions of the same map or mod apart. Compares samples of
// the files, so it is no protection against someone changing them on purpose
struct content_info {
  std::string hash;
  uint64_t built{};
};
// Nothing if we don't have it. The hash is empty if there are no files to
// compare
std::optional<content_info> mod_content(const std::string_view &id);
std::optional<content_info> usermap_content(const std::string_view &id);

// Whether we have the same content as the host, by the name, ID and hash the
// host sent. If not, tells the player what is missing or different
bool check_valid_usermap_id(const std::string_view &mapname,
                            const std::string_view &workshop_id,
                            const content_info &host);
bool check_valid_mod_id(const std::string_view &mod, const content_info &host);
void report_missing(game::ZoneType type, const std::string_view &name,
                    const std::string_view &workshop_id);

bool mod_switch_requires_fs_reinitialization(
    const std::string_view &current_mod, const std::string_view &new_mod);
bool mod_load_requires_fs_reinitialization(std::string_view &mod_name);
void setup_same_mod_as_host(game::LocalClientNum_t localClientNum,
                            const std::string_view &usermap,
                            const std::string_view &mod,
                            bool force_fs_reinit = false);

std::uint64_t compute_folder_size_bytes(const std::filesystem::path &folder);

void load_workshop_data(game::ugc::UGCItem *item);
void supplement_mods_from_disk();
void supplement_usermaps_from_disk();
void supplement_ugc_from_workshop(game::ZoneType zoneType);

const char *va_mods_path(const char *fmt, const char *root_dir,
                         const char *mods_dir, const char *dir_name);

const char *va_user_content_path(const char *fmt, const char *root_dir,
                                 const char *user_content_dir);

std::string clean_description(const std::string_view &text);

struct installed_item {
  std::string id;
  std::string folder;
  std::string title;
  std::string description;
  game::ZoneType type;
  std::string path;
  std::uint64_t file_size{};
};
std::vector<installed_item> list_installed();
std::filesystem::path find_installed(const std::string_view &id);
} // namespace workshop

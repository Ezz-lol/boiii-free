#pragma once

namespace steam_account {
bool is_enabled();
void set_enabled(bool enabled);
bool is_available();
bool owns_game();
uint64_t get_steam_id();
std::string get_persona_name();
std::optional<std::string> cloud_read(const std::string &name);
bool cloud_write(const std::string &name, const std::string &data);
} // namespace steam_account

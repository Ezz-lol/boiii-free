#pragma once

namespace updater {
void update(bool force = false);
std::string get_last_error();
} // namespace updater

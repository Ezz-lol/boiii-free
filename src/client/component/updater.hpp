#pragma once

namespace updater {
void update(bool force = false);

/// Sets up the data folder from the files in this executable if it's missing or
/// was set up by another build. Needs no internet.
void install_embedded_files(bool quiet = true);

std::string get_last_error();
} // namespace updater

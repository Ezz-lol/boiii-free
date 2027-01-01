#pragma once

#include "file_info.hpp"

#include <string>
#include <vector>

/// The data files that were built into this executable, so that it can set
/// itself up without an internet connection.
namespace updater::embedded_data {
const std::vector<file_info> &get_files();
std::string read_file(const file_info &file);

/// Identifies the contents of the embedded files. Builds that carry the same
/// files share the same ID.
const std::string &get_id();
} // namespace updater::embedded_data

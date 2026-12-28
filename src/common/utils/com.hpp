#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace utils::com {
// Returns nothing if the user cancelled
std::optional<std::filesystem::path> select_folder(const std::wstring &title);
} // namespace utils::com

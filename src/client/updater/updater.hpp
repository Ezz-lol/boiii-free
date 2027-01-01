#pragma once

#include "update_cancelled.hpp"

namespace updater {
void run(const std::filesystem::path &base);
void install_embedded(const std::filesystem::path &base);
std::optional<std::string>
download(std::string url, const std::function<void(size_t)> &callback = {},
         uint32_t retries = 2);
} // namespace updater

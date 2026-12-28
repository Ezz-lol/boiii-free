#pragma once

#include <string>
namespace console {
void set_title(const std::string &title);
void print(const std::string &message);
bool is_ready();
} // namespace console

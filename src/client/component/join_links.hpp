#pragma once

#include <string>

namespace join_links {
std::string get_secret();
int get_party_size();
void queue(const std::string &secret);
} // namespace join_links

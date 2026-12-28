#pragma once
#include <functional>
#include <string>

namespace imgui_overlay {
void show_confirmation(const std::string &title, const std::string &message,
                       std::function<void()> on_yes,
                       std::function<void()> on_no = {});
bool confirmation_active();
} // namespace imgui_overlay

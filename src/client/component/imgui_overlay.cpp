#include <game/utils.hpp>
#include <std_include.hpp>

#include <launcher/console_settings.hpp>
#include <loader/component_loader.hpp>
#include <resource.hpp>

#include "console.hpp"
#include "error_help.hpp"
#include "gpu.hpp"
#include "imgui_overlay.hpp"
#include "scheduler.hpp"
#include "workshop/workshop.hpp"

#include <utils/concurrency.hpp>
#include <utils/nt.hpp>
#include <utils/properties.hpp>

#include <array>
#include <deque>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#if __has_include("version.hpp")
#include "version.hpp"
#endif
#include "../release_version.hpp"

// Declared in imgui_impl_win32.cpp but guarded by #if 0 in the header
extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg,
                                              WPARAM wParam, LPARAM lParam);

namespace imgui_overlay {
namespace {
utils::concurrency::container<download_state> state_{};
bool imgui_initialized{false};
std::atomic<bool> shutting_down{false};
HWND game_hwnd{nullptr};
ID3D11Device *imgui_device{nullptr};
WNDPROC original_wndproc{nullptr};

struct console_suggestion {
  std::string name;
  std::optional<std::string> value;
};

struct console_snapshot {
  std::string query;
  std::vector<console_suggestion> suggestions;
  std::string output;
};

std::atomic_bool console_open{false};
std::atomic_bool console_log_open{false};
std::atomic_bool console_focus{false};
utils::concurrency::container<std::string> console_query{};
utils::concurrency::container<console_snapshot> console_data{};
std::array<char, 512> console_input{};
std::deque<std::string> console_history{};
std::string console_draft;
std::size_t console_history_offset{};
std::string last_console_output;
CComPtr<ID3D11ShaderResourceView> console_logo;
bool console_logo_loaded{};

constexpr ImVec4 console_muted{0.60f, 0.62f, 0.67f, 1.0f};

game::EngineDependentDvarMut console_accent_dvar;

ImVec4 load_console_accent() {
  const auto saved = utils::properties::load(console_settings::accent_property);
  const auto accent = console_settings::parse_accent(
      console_accent_dvar
          ? console_accent_dvar.get_string().value_or(
                console_settings::default_accent)
          : std::string_view(saved.value_or(console_settings::default_accent)));
  const auto rgb = accent.value_or(
      *console_settings::parse_accent(console_settings::default_accent));
  return ImVec4(static_cast<float>((rgb >> 16) & 0xff) / 255.0f,
                static_cast<float>((rgb >> 8) & 0xff) / 255.0f,
                static_cast<float>(rgb & 0xff) / 255.0f, 1.0f);
}

void refresh_console_data() {
  if (!console_open)
    return;

  console_snapshot next = console_data.copy();
  const std::string query = console_query.copy();
  if (query != next.query) {
    next.query = query;
    next.suggestions.clear();
    if (!query.empty() && query.find_first_of(" \t;") == std::string::npos) {
      const auto add_match = [&](const char *name,
                                 game::EngineDependentDvar dvar) {
        if (!name || _strnicmp(name, query.c_str(), query.size()) != 0)
          return;
        const auto duplicate = std::ranges::find_if(
            next.suggestions, [name](const console_suggestion &item) {
              return _stricmp(item.name.c_str(), name) == 0;
            });
        if (duplicate == next.suggestions.end()) {
          next.suggestions.push_back(
              {name, dvar ? std::optional(dvar.to_string()) : std::nullopt});
        }
      };

      for (const auto *cmd = *game::cmd::cmd_functions; cmd; cmd = cmd->next)
        add_match(cmd->name, {});

      const auto pool = game::dvar_pool();
      for (std::size_t i = 0;
           i < std::min<std::size_t>(*game::g_dvarCount, game::DVAR_POOL_LEN);
           ++i) {
        const auto dvar = pool[i];
        if (dvar)
          add_match(dvar.debugName(), dvar);
      }

      std::ranges::sort(next.suggestions, [&](const auto &a, const auto &b) {
        const bool a_exact = _stricmp(a.name.c_str(), query.c_str()) == 0;
        const bool b_exact = _stricmp(b.name.c_str(), query.c_str()) == 0;
        return a_exact != b_exact
                   ? a_exact
                   : _stricmp(a.name.c_str(), b.name.c_str()) < 0;
      });
      if (next.suggestions.size() > 8)
        next.suggestions.resize(8);
    }
  }

  if (console_log_open) {
    std::array<char, 0x4000> output{};
    game::con::Con_GetTextCopy(output.data(), static_cast<int>(output.size()));
    output.back() = '\0';
    next.output =
        console::hide_addresses(error_help::strip_colors(output.data()));
  }

  console_data.access([&](console_snapshot &data) { data = std::move(next); });
}

void load_console_logo(ID3D11Device *device) {
  console_logo_loaded = true;
  constexpr int size = 32;
  const auto module = utils::nt::library::get_by_address(load_console_logo);
  HICON icon = static_cast<HICON>(
      LoadImageW(module.get_handle(), MAKEINTRESOURCEW(ID_ICON), IMAGE_ICON,
                 size, size, LR_DEFAULTCOLOR));
  if (!icon)
    return;

  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = size;
  info.bmiHeader.biHeight = -size;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  void *pixels = nullptr;
  HDC dc = CreateCompatibleDC(nullptr);
  HBITMAP bitmap =
      dc ? CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0)
         : nullptr;
  if (bitmap) {
    const HGDIOBJ previous = SelectObject(dc, bitmap);
    std::memset(pixels, 0, size * size * 4);
    if (DrawIconEx(dc, 0, 0, icon, size, size, 0, nullptr, DI_NORMAL)) {
      D3D11_TEXTURE2D_DESC description{};
      description.Width = size;
      description.Height = size;
      description.MipLevels = 1;
      description.ArraySize = 1;
      description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      description.SampleDesc.Count = 1;
      description.Usage = D3D11_USAGE_IMMUTABLE;
      description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      D3D11_SUBRESOURCE_DATA source{};
      source.pSysMem = pixels;
      source.SysMemPitch = size * 4;
      CComPtr<ID3D11Texture2D> texture;
      if (SUCCEEDED(device->CreateTexture2D(&description, &source, &texture)))
        device->CreateShaderResourceView(texture, nullptr, &console_logo);
    }
    SelectObject(dc, previous);
    DeleteObject(bitmap);
  }
  if (dc)
    DeleteDC(dc);
  DestroyIcon(icon);
}

int console_input_callback(ImGuiInputTextCallbackData *edit) {
  std::string replacement;
  if (edit->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
    const auto &snapshot =
        *static_cast<const console_snapshot *>(edit->UserData);
    const std::string_view current(edit->Buf, edit->BufTextLen);
    const bool prefixed =
        !current.empty() && (current.front() == '/' || current.front() == '\\');
    if (snapshot.query != current.substr(prefixed ? 1 : 0) ||
        snapshot.suggestions.empty())
      return 0;
    if (prefixed)
      replacement.push_back(current.front());
    replacement += snapshot.suggestions.front().name;
    replacement.push_back(' ');
  } else if (!console_history.empty()) {
    if (edit->EventKey == ImGuiKey_UpArrow) {
      if (console_history_offset == 0)
        console_draft.assign(edit->Buf, edit->BufTextLen);
      console_history_offset =
          std::min(console_history_offset + 1, console_history.size());
    } else if (console_history_offset > 0) {
      --console_history_offset;
    } else {
      return 0;
    }
    replacement =
        console_history_offset == 0
            ? console_draft
            : console_history[console_history.size() - console_history_offset];
  } else {
    return 0;
  }
  edit->DeleteChars(0, edit->BufTextLen);
  edit->InsertChars(0, replacement.c_str());
  return 0;
}

void render_console(ID3D11Device *device) {
  if (!console_open)
    return;
  if (!console_logo_loaded)
    load_console_logo(device);

  const ImVec4 console_accent = load_console_accent();
  const ImVec4 accent_text(0.35f + console_accent.x * 0.65f,
                           0.35f + console_accent.y * 0.65f,
                           0.35f + console_accent.z * 0.65f, 1.0f);
  const ImVec2 display = ImGui::GetIO().DisplaySize;
  constexpr ImVec2 origin(8.0f, 8.0f);
  const float width = std::max(1.0f, display.x - origin.x * 2.0f);
  ImGui::SetNextWindowPos(origin);
  ImGui::SetNextWindowSize(ImVec2(width, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(9, 4));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 2.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 3));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(3, 3));
  ImGui::PushStyleColor(ImGuiCol_WindowBg,
                        ImVec4(0.045f, 0.048f, 0.056f, 0.98f));
  ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.22f, 0.23f, 0.26f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0, 0, 0, 0));
  constexpr auto flags =
      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
      ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;
  if (console_focus.load())
    ImGui::SetNextWindowFocus();
  ImGui::Begin("Ezz BOIII Console", nullptr, flags);
  ImDrawList *bar = ImGui::GetWindowDrawList();
  const float row_top = ImGui::GetCursorScreenPos().y;
  const float row_height = ImGui::GetFrameHeight();
  bar->AddRectFilled(ImVec2(origin.x, row_top),
                     ImVec2(origin.x + 2.0f, row_top + row_height),
                     ImGui::GetColorU32(console_accent));

  if (console_logo) {
    ImGui::Image(reinterpret_cast<ImTextureID>(console_logo.p),
                 ImVec2(row_height, row_height));
    ImGui::SameLine();
  }
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("EZZ BOIII");
#ifdef SHORTVERSION
  ImGui::SameLine();
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(console_muted, "%s", SHORTVERSION);
#endif

  console_snapshot snapshot = console_data.copy();
  ImGui::SameLine(0, 16.0f);
  const float divider_x = ImGui::GetCursorScreenPos().x - 9.0f;
  bar->AddLine(ImVec2(divider_x, row_top + 3.0f),
               ImVec2(divider_x, row_top + row_height - 3.0f),
               IM_COL32(62, 64, 72, 255));
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(accent_text, ">");
  ImGui::SameLine(0, 4.0f);
  const float input_x = ImGui::GetCursorScreenPos().x;
  ImGui::SetNextItemWidth(-1.0f);
  if (console_focus.exchange(false))
    ImGui::SetKeyboardFocusHere();
  constexpr auto input_flags = ImGuiInputTextFlags_EnterReturnsTrue |
                               ImGuiInputTextFlags_CallbackCompletion |
                               ImGuiInputTextFlags_CallbackHistory;
  if (ImGui::InputText("##boiii-command", console_input.data(),
                       console_input.size(), input_flags,
                       console_input_callback, &snapshot)) {
    std::string command(console_input.data());
    const auto first = command.find_first_not_of(" \t");
    if (first != std::string::npos) {
      command.erase(0, first);
      if (console_history.empty() || console_history.back() != command) {
        if (console_history.size() == 64)
          console_history.pop_front();
        console_history.push_back(command);
      }
      if (command.front() == '/' || command.front() == '\\')
        command.erase(0, 1);
      if (!command.empty()) {
        command.push_back('\n');
        scheduler::once(
            [command = std::move(command)] {
              game::cbuf::Cbuf_AddText(game::LOCAL_CLIENT_0, command.c_str());
            },
            scheduler::pipeline::main);
      }
    }
    console_input.fill('\0');
    console_history_offset = 0;
    console_focus = true;
  }
  if (!ImGui::IsItemActive() && !confirmation_active())
    console_focus = true;
  float panel_y = row_top + row_height + 8.0f;
  ImGui::End();

  std::string query(console_input.data());
  if (!query.empty() && (query.front() == '/' || query.front() == '\\'))
    query.erase(0, 1);
  console_query.access([&](std::string &value) { value = query; });

  if (!query.empty() && query == snapshot.query &&
      !snapshot.suggestions.empty()) {
    const float panel_x = std::min(input_x - 5.0f, origin.x + width * 0.4f);
    const float panel_width = std::max(1.0f, origin.x + width - panel_x);
    ImGui::SetNextWindowPos(ImVec2(panel_x, panel_y));
    ImGui::SetNextWindowSize(ImVec2(panel_width, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg,
                          ImVec4(0.081f, 0.087f, 0.104f, 0.98f));
    ImGui::Begin("##boiii-suggestions", nullptr,
                 flags | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoFocusOnAppearing);
    for (const auto &item : snapshot.suggestions) {
      const bool first = &item == &snapshot.suggestions.front();
      if (first) {
        const ImVec2 row = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(row.x - 4, row.y - 2),
            ImVec2(row.x + ImGui::GetContentRegionAvail().x + 4,
                   row.y + ImGui::GetTextLineHeight() + 2),
            ImGui::GetColorU32(ImVec4(0.10f + console_accent.x * 0.13f,
                                      0.10f + console_accent.y * 0.13f,
                                      0.12f + console_accent.z * 0.13f, 1.0f)),
            2.0f);
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(row.x - 4, row.y - 2),
            ImVec2(row.x - 2, row.y + ImGui::GetTextLineHeight() + 2),
            ImGui::GetColorU32(console_accent));
      }
      const auto name_color =
          item.value ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : accent_text;
      ImGui::TextColored(name_color, "%s", item.name.c_str());
      if (item.value) {
        const float value_column = std::min(440.0f, panel_width * 0.58f);
        if (ImGui::GetItemRectMax().x + 8.0f < panel_x + value_column) {
          ImGui::SameLine(value_column);
          ImGui::TextColored(console_muted, "%.48s",
                             console::hide_addresses(*item.value).c_str());
        }
      }
    }
    panel_y = ImGui::GetCursorScreenPos().y + 5.0f;
    ImGui::End();
    ImGui::PopStyleColor();
  }

  if (console_log_open) {
    ImGui::SetNextWindowPos(ImVec2(origin.x, panel_y));
    ImGui::SetNextWindowSize(ImVec2(width, 0));
    ImGui::Begin("##boiii-scrollback", nullptr,
                 flags | ImGuiWindowFlags_NoFocusOnAppearing);
    const float log_height = std::min(270.0f, display.y * 0.30f);
    if (ImGui::BeginChild("##boiii-log", ImVec2(0, log_height),
                          ImGuiChildFlags_None,
                          ImGuiWindowFlags_HorizontalScrollbar)) {
      const bool at_bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1;
      ImGui::TextUnformatted(snapshot.output.c_str());
      if (at_bottom && snapshot.output != last_console_output)
        ImGui::SetScrollHereY(1.0f);
      last_console_output = std::move(snapshot.output);
    }
    ImGui::EndChild();
    ImGui::End();
  }
  ImGui::PopStyleColor(5);
  ImGui::PopStyleVar(4);
}

// Confirmation dialog state
struct confirm_state {
  bool active{false};
  std::string title;
  std::string message;
  std::function<void()> on_yes;
  std::function<void()> on_no;
};
utils::concurrency::container<confirm_state> confirm_{};

// Forward declaration
LRESULT CALLBACK wndproc_stub(HWND hwnd, UINT msg, WPARAM wparam,
                              LPARAM lparam);

void apply_cod_theme() {
  auto &style = ImGui::GetStyle();

  // Rounding & spacing
  style.WindowRounding = 4.0f;
  style.FrameRounding = 3.0f;
  style.GrabRounding = 2.0f;
  style.WindowPadding = ImVec2(16.f, 12.f);
  style.FramePadding = ImVec2(8.f, 5.f);
  style.ItemSpacing = ImVec2(10.f, 8.f);
  style.WindowBorderSize = 1.0f;
  style.FrameBorderSize = 0.0f;
  style.WindowTitleAlign = ImVec2(0.5f, 0.5f);

  // BO3-inspired orange palette
  constexpr auto orange_hi = ImVec4(0.91f, 0.46f, 0.07f, 1.00f); // #E87512
  constexpr auto orange_mid = ImVec4(0.80f, 0.40f, 0.05f, 1.00f);
  constexpr auto orange_lo = ImVec4(0.65f, 0.32f, 0.04f, 1.00f);
  constexpr auto orange_dim = ImVec4(0.40f, 0.20f, 0.03f, 1.00f);

  constexpr auto bg_dark = ImVec4(0.06f, 0.06f, 0.07f, 0.94f);
  constexpr auto bg_panel = ImVec4(0.09f, 0.09f, 0.10f, 1.00f);
  constexpr auto bg_frame = ImVec4(0.12f, 0.12f, 0.14f, 1.00f);
  constexpr auto border_col = ImVec4(0.30f, 0.18f, 0.06f, 0.60f);

  constexpr auto text_main = ImVec4(0.93f, 0.93f, 0.93f, 1.00f);
  constexpr auto text_dim = ImVec4(0.55f, 0.55f, 0.55f, 1.00f);

  auto *c = style.Colors;

  // Backgrounds
  c[ImGuiCol_WindowBg] = bg_dark;
  c[ImGuiCol_PopupBg] = bg_panel;
  c[ImGuiCol_ChildBg] = ImVec4(0.f, 0.f, 0.f, 0.f);

  // Title bar
  c[ImGuiCol_TitleBg] = ImVec4(0.10f, 0.08f, 0.06f, 1.00f);
  c[ImGuiCol_TitleBgActive] = ImVec4(0.18f, 0.12f, 0.05f, 1.00f);
  c[ImGuiCol_TitleBgCollapsed] = ImVec4(0.06f, 0.06f, 0.06f, 0.80f);

  // Borders
  c[ImGuiCol_Border] = border_col;
  c[ImGuiCol_BorderShadow] = ImVec4(0.f, 0.f, 0.f, 0.f);

  // Text
  c[ImGuiCol_Text] = text_main;
  c[ImGuiCol_TextDisabled] = text_dim;

  // Frames (input boxes, progress bar bg)
  c[ImGuiCol_FrameBg] = bg_frame;
  c[ImGuiCol_FrameBgHovered] = ImVec4(0.16f, 0.14f, 0.12f, 1.00f);
  c[ImGuiCol_FrameBgActive] = ImVec4(0.20f, 0.16f, 0.10f, 1.00f);

  // Buttons
  c[ImGuiCol_Button] = orange_lo;
  c[ImGuiCol_ButtonHovered] = orange_mid;
  c[ImGuiCol_ButtonActive] = orange_hi;

  // Headers (collapsing, selectable)
  c[ImGuiCol_Header] = orange_dim;
  c[ImGuiCol_HeaderHovered] = orange_lo;
  c[ImGuiCol_HeaderActive] = orange_mid;

  // Scroll bar
  c[ImGuiCol_ScrollbarBg] = ImVec4(0.05f, 0.05f, 0.05f, 0.60f);
  c[ImGuiCol_ScrollbarGrab] = orange_dim;
  c[ImGuiCol_ScrollbarGrabHovered] = orange_lo;
  c[ImGuiCol_ScrollbarGrabActive] = orange_mid;

  // Separator
  c[ImGuiCol_Separator] = ImVec4(0.30f, 0.20f, 0.08f, 0.50f);
  c[ImGuiCol_SeparatorHovered] = orange_lo;
  c[ImGuiCol_SeparatorActive] = orange_mid;

  // Check / slider
  c[ImGuiCol_CheckMark] = orange_hi;
  c[ImGuiCol_SliderGrab] = orange_mid;
  c[ImGuiCol_SliderGrabActive] = orange_hi;

  // Progress bar fill uses PlotHistogram
  c[ImGuiCol_PlotHistogram] = orange_hi;
  c[ImGuiCol_PlotHistogramHovered] = ImVec4(1.00f, 0.55f, 0.10f, 1.00f);

  // Resize grip
  c[ImGuiCol_ResizeGrip] = orange_dim;
  c[ImGuiCol_ResizeGripHovered] = orange_lo;
  c[ImGuiCol_ResizeGripActive] = orange_mid;

  // Tabs (override default blue)
  c[ImGuiCol_Tab] = ImVec4(0.14f, 0.11f, 0.08f, 1.00f);
  c[ImGuiCol_TabHovered] = orange_mid;
  c[ImGuiCol_TabSelected] = orange_lo;
  c[ImGuiCol_TabDimmed] = ImVec4(0.10f, 0.08f, 0.06f, 1.00f);
  c[ImGuiCol_TabDimmedSelected] = ImVec4(0.16f, 0.12f, 0.08f, 1.00f);

  // Nav / selection highlight
  c[ImGuiCol_NavHighlight] = orange_hi;
  c[ImGuiCol_NavWindowingHighlight] = ImVec4(1.00f, 1.00f, 1.00f, 0.70f);
  c[ImGuiCol_NavWindowingDimBg] = ImVec4(0.80f, 0.80f, 0.80f, 0.20f);

  // Modal dim
  c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.00f, 0.00f, 0.00f, 0.55f);

  // Plot lines
  c[ImGuiCol_PlotLines] = orange_mid;
  c[ImGuiCol_PlotLinesHovered] = orange_hi;

  // Drag/drop target
  c[ImGuiCol_DragDropTarget] = orange_hi;
  c[ImGuiCol_TextSelectedBg] = ImVec4(0.91f, 0.46f, 0.07f, 0.35f);
}

void render_confirmation() {
  const auto cstate = confirm_.copy();
  if (!cstate.active)
    return;

  const auto &io = ImGui::GetIO();
  if (io.DisplaySize.x <= 0.f || io.DisplaySize.y <= 0.f)
    return;

  ImGui::SetNextWindowPos(
      ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
      ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(560.f, 0.f), ImGuiCond_Always);

  constexpr ImGuiWindowFlags flags =
      ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
      ImGuiWindowFlags_AlwaysAutoResize;

  if (!ImGui::Begin(cstate.title.c_str(), nullptr, flags)) {
    ImGui::End();
    return;
  }

  ImGui::TextWrapped("%s", cstate.message.c_str());
  ImGui::Spacing();
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  ImGui::Spacing();

  const float button_width =
      (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) *
      0.5f;
  const float btn_h = 32.f;

  // Yes — bright orange (action)
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.43f, 0.06f, 1.f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                        ImVec4(0.95f, 0.52f, 0.10f, 1.f));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                        ImVec4(0.70f, 0.35f, 0.04f, 1.f));
  if (ImGui::Button("Yes", ImVec2(button_width, btn_h))) {
    const auto cb = cstate.on_yes;
    confirm_.access([](confirm_state &s) { s = {}; });
    if (cb)
      cb();
  }
  ImGui::PopStyleColor(3);

  ImGui::SameLine();

  // No — muted dark gray (dismiss)
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.22f, 0.24f, 1.f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                        ImVec4(0.32f, 0.32f, 0.34f, 1.f));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                        ImVec4(0.16f, 0.16f, 0.18f, 1.f));
  if (ImGui::Button("No", ImVec2(button_width, btn_h))) {
    const auto no_cb = cstate.on_no;
    confirm_.access([](confirm_state &s) { s = {}; });
    if (no_cb)
      no_cb();
  }
  ImGui::PopStyleColor(3);

  ImGui::End();
}

void render() {
  const auto s = state_.copy();
  if (!s.active || s.hidden)
    return;

  const auto &io = ImGui::GetIO();
  if (io.DisplaySize.x <= 0.f || io.DisplaySize.y <= 0.f)
    return;

  ImGui::SetNextWindowPos(
      ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
      ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(620.f, 0.f), ImGuiCond_Always);

  constexpr ImGuiWindowFlags flags =
      ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
      ImGuiWindowFlags_AlwaysAutoResize;

  if (!ImGui::Begin("Downloading Content", nullptr, flags)) {
    ImGui::End();
    return;
  }

  // Title line
  ImGui::TextUnformatted(s.item_name.c_str());

  // Secondary info (file name / file count)
  if (!s.status_line.empty()) {
    ImGui::TextDisabled("%s", s.status_line.c_str());
  }

  ImGui::Spacing();

  // Progress bar
  if (s.total_bytes > 0) {
    float pct = static_cast<float>(s.downloaded_bytes) /
                static_cast<float>(s.total_bytes);
    if (pct > 0.99f)
      pct = 0.99f;
    char overlay[32];
    snprintf(overlay, sizeof(overlay), "%.1f%%", pct * 100.f);
    ImGui::ProgressBar(pct, ImVec2(-1.f, 0.f), overlay);

    ImGui::Text("%.2f MB / %.2f MB", s.downloaded_bytes / 1048576.f,
                s.total_bytes / 1048576.f);
  } else if (s.downloaded_bytes > 0) {
    const double mb =
        static_cast<double>(s.downloaded_bytes) / (1024.0 * 1024.0);
    float pct = static_cast<float>((mb / (mb + 2000.0)) * 0.95);
    if (pct > 0.99f)
      pct = 0.99f;
    if (pct < 0.001f)
      pct = 0.001f;
    char overlay[32];
    snprintf(overlay, sizeof(overlay), "%.1f%%", pct * 100.f);
    ImGui::ProgressBar(pct, ImVec2(-1.f, 0.f), overlay);
    ImGui::Text("%.2f MB downloaded", s.downloaded_bytes / 1048576.f);
  } else {
    // Indeterminate — show "Preparing" or pulsing bar
    const float t = static_cast<float>(ImGui::GetTime());
    const char *label = s.status_line.find("Preparing") != std::string::npos
                            ? "Preparing..."
                            : "Starting download...";
    ImGui::ProgressBar(-1.f * (t - floorf(t)), ImVec2(-1.f, 0.f), label);
  }

  ImGui::Spacing();

  // Speed and ETA on same row when both available
  const bool has_speed = s.speed_bps > 1024.f;
  const bool has_eta = s.eta_seconds >= 0;

  if (has_speed) {
    const auto speed_str =
        workshop::human_readable_size(static_cast<std::uint64_t>(s.speed_bps)) +
        "/s";
    ImGui::Text("Speed: %s", speed_str.c_str());
    if (has_eta)
      ImGui::SameLine(0.f, 24.f);
  }
  if (has_eta) {
    if (s.eta_seconds >= 3600)
      ImGui::Text("ETA: %dh %dm", s.eta_seconds / 3600,
                  (s.eta_seconds % 3600) / 60);
    else if (s.eta_seconds >= 60)
      ImGui::Text("ETA: %dm %ds", s.eta_seconds / 60, s.eta_seconds % 60);
    else
      ImGui::Text("ETA: %ds", s.eta_seconds);
  }

  // Stop button
  if (s.on_cancel) {
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.12f, 0.12f, 1.f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                          ImVec4(0.72f, 0.18f, 0.18f, 1.f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                          ImVec4(0.42f, 0.08f, 0.08f, 1.f));
    if (ImGui::Button("Stop Download", ImVec2(-1.f, 30.f))) {
      const auto cb = s.on_cancel;
      clear();
      if (cb)
        cb();
    }
    ImGui::PopStyleColor(3);
  }

  ImGui::End();
}

LRESULT CALLBACK wndproc_stub(HWND hwnd, UINT msg, WPARAM wparam,
                              LPARAM lparam) {
  if (imgui_initialized) {
    const auto s = state_.copy();
    const auto c = confirm_.copy();

    const bool key_down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
    const bool key_up = msg == WM_KEYUP || msg == WM_SYSKEYUP;
    const bool character = msg == WM_CHAR || msg == WM_SYSCHAR ||
                           msg == WM_DEADCHAR || msg == WM_SYSDEADCHAR;
    const bool console_key = ((lparam >> 16) & 0xff) == 0x29;
    if ((key_down || key_up) && console_key && !c.active) {
      if (key_down && !(lparam & (1L << 30))) {
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (shift) {
          console_log_open = !console_open || !console_log_open;
          console_open = true;
        } else {
          console_open = !console_open;
        }
        console_focus = console_open.load();
      }
      return 0;
    }
    if (character && console_key && !c.active)
      return 0;

    if (!console_open && (key_up || msg == WM_SETFOCUS || msg == WM_KILLFOCUS))
      ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam);

    if (console_open && !c.active) {
      ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam);
      if (key_down && wparam == VK_ESCAPE) {
        console_open = false;
        return 0;
      }
      if (key_down || key_up || character ||
          (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST && msg != WM_MOUSEMOVE))
        return 0;
    }

    if ((s.active && !s.hidden) || c.active) {
      if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam)) {
        return TRUE;
      }
    }
  }
  return CallWindowProcA(original_wndproc, hwnd, msg, wparam, lparam);
}

void shutdown_overlay() {
  if (original_wndproc)
    SetWindowLongPtrA(game_hwnd, GWLP_WNDPROC,
                      reinterpret_cast<LONG_PTR>(original_wndproc));
  imgui_initialized = false;
  console_logo.Release();
  console_logo_loaded = false;
  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImGui::DestroyContext();
}

void render_to_back_buffer(IDXGISwapChain *swap_chain, ID3D11Device *device,
                           ID3D11DeviceContext *context) {
  ImDrawData *draw_data = ImGui::GetDrawData();
  if (draw_data->TotalVtxCount == 0)
    return;

  CComPtr<ID3D11Texture2D> buffer;
  CComPtr<ID3D11RenderTargetView> target;
  if (FAILED(swap_chain->GetBuffer(0, IID_PPV_ARGS(&buffer))) ||
      FAILED(device->CreateRenderTargetView(buffer, nullptr, &target))) {
    return;
  }

  ID3D11RenderTargetView *previous[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
  CComPtr<ID3D11DepthStencilView> depth;
  context->OMGetRenderTargets(std::size(previous), previous, &depth);
  context->OMSetRenderTargets(1, &target.p, nullptr);
  ImGui_ImplDX11_RenderDrawData(draw_data);
  context->OMSetRenderTargets(std::size(previous), previous, depth);
  for (auto *view : previous) {
    if (view)
      view->Release();
  }
}
} // namespace

void render_frame(IDXGISwapChain *swap_chain) {
  const bool visible = console_open || confirmation_active() ||
                       state_.access<bool>([](const auto &state) {
                         return state.active && !state.hidden;
                       });
  if (shutting_down || (imgui_initialized && !visible)) {
    return;
  }

  DXGI_SWAP_CHAIN_DESC desc{};
  CComPtr<ID3D11Device> device;
  if (FAILED(swap_chain->GetDesc(&desc)) ||
      FAILED(swap_chain->GetDevice(IID_PPV_ARGS(&device)))) {
    return;
  }
  CComPtr<ID3D11DeviceContext> context;
  device->GetImmediateContext(&context);

  if (imgui_initialized &&
      (game_hwnd != desc.OutputWindow || imgui_device != device.p)) {
    shutdown_overlay();
  }
  if (!imgui_initialized) {
    gpu::check_device(device);
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().LogFilename = nullptr;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    apply_cod_theme();

    if (!ImGui_ImplWin32_Init(desc.OutputWindow)) {
      ImGui::DestroyContext();
      return;
    }
    if (!ImGui_ImplDX11_Init(device, context)) {
      ImGui_ImplWin32_Shutdown();
      ImGui::DestroyContext();
      return;
    }

    game_hwnd = desc.OutputWindow;
    imgui_device = device;
    original_wndproc = reinterpret_cast<WNDPROC>(SetWindowLongPtrA(
        game_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(wndproc_stub)));
    if (!original_wndproc) {
      shutdown_overlay();
      return;
    }
    imgui_initialized = true;
    if (console_open)
      console_focus = true;
  }

  if (!visible)
    return;

  ImGui_ImplDX11_NewFrame();
  ImGui_ImplWin32_NewFrame();
  ImGui::GetIO().DisplaySize =
      ImVec2(static_cast<float>(desc.BufferDesc.Width),
             static_cast<float>(desc.BufferDesc.Height));
  ImGui::NewFrame();
  render_console(device);
  render_confirmation();
  render();
  ImGui::Render();
  render_to_back_buffer(swap_chain, device, context);
}

void update(const download_state &s) {
  state_.access([&](download_state &st) { st = s; });
}

void clear() {
  state_.access([](download_state &st) { st = {}; });
}

download_state get_state() { return state_.copy(); }

void show_confirmation(const std::string &title, const std::string &message,
                       std::function<void()> on_yes,
                       std::function<void()> on_no) {
  std::function<void()> replaced{};
  confirm_.access([&](confirm_state &cstate) {
    if (cstate.active) {
      replaced = std::move(cstate.on_no);
    }
    cstate.active = true;
    cstate.title = title;
    cstate.message = message;
    cstate.on_yes = std::move(on_yes);
    cstate.on_no = std::move(on_no);
  });
  if (replaced) {
    replaced();
  }
}

bool confirmation_active() {
  return confirm_.access<bool>(
      [](const confirm_state &cstate) { return cstate.active; });
}

struct component final : client_component {
  DEFINE_COMPONENT_NAME("imgui_overlay");

  void post_unpack() override {
    scheduler::once(
        [] {
          const auto saved =
              utils::properties::load(console_settings::accent_property)
                  .value_or(console_settings::default_accent);
          console_accent_dvar = game::register_dvar_string(
              "boiii_consoleAccent", saved.c_str(), game::dvarFlags_e::NONE,
              "Console accent HEX colour");
        },
        scheduler::pipeline::main);
    scheduler::loop(refresh_console_data, scheduler::pipeline::main, 80ms);
  }

  void pre_destroy() override {
    shutting_down = true;
    if (imgui_initialized)
      shutdown_overlay();
  }
};
} // namespace imgui_overlay

REGISTER_COMPONENT(imgui_overlay::component)

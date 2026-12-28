#include <std_include.hpp>

#include "launcher.hpp"
#include "launcher_model.hpp"
#include "resource.hpp"

#include <utils/flags.hpp>
#include <utils/nt.hpp>
#include <utils/properties.hpp>

// In case of clangd compilation
#if __has_include(<version.h>)
#include "version.h"
#else
#ifndef SHORTVERSION
#define SHORTVERSION "0"
#endif
#endif

#include <format>
#include <set>

#include <commctrl.h>
#include <tlhelp32.h>

#pragma comment(lib, "comctl32.lib")

namespace launcher {
namespace {
constexpr uintmax_t MAX_CONFIG_SIZE = 1024 * 1024;

struct option_checkbox {
  int32_t control;
  option id;
};

constexpr option_checkbox OPTION_CHECKBOXES[] = {
    {LAUNCHER_NOINTRO, option::nointro},
    {LAUNCHER_NOCINEMATICS, option::nocinematics},
    {LAUNCHER_NOFORESTCINEMATIC, option::noforestcinematic},
    {LAUNCHER_ULTRAWIDE, option::ultrawide},
    {LAUNCHER_NOUISCRIPTS, option::nouiscripts},
    {LAUNCHER_SAFE, option::safe},
    {LAUNCHER_NOSTEAM, option::nosteam},
    {LAUNCHER_NOCONSOLE, option::noconsole},
    {LAUNCHER_FULLLOGS, option::fulllogs},
    {LAUNCHER_CONSOLE, option::console},
    {LAUNCHER_CHEATS, option::cheats},
    {LAUNCHER_KEEP_LAUNCHER, option::keep_launcher},
};

enum class control_type { text, list, checkbox };

struct setting_control {
  int32_t control;
  setting id;
  control_type type;
};

constexpr setting_control SETTING_CONTROLS[] = {
    {LAUNCHER_DISPLAY_MODE, setting::display_mode, control_type::list},
    {LAUNCHER_RESOLUTION, setting::resolution, control_type::text},
    {LAUNCHER_REFRESH_RATE, setting::refresh_rate, control_type::text},
    {LAUNCHER_FRAME_RATE_LIMIT, setting::frame_rate_limit, control_type::text},
    {LAUNCHER_FIELD_OF_VIEW, setting::field_of_view, control_type::text},
    {LAUNCHER_VSYNC, setting::vsync, control_type::checkbox},
    {LAUNCHER_DRAW_FRAME_RATE, setting::draw_frame_rate,
     control_type::checkbox},
    {LAUNCHER_SMOOTH_FRAME_RATE, setting::smooth_frame_rate,
     control_type::checkbox},
};

struct dialog_state {
  option_set active_options;
  std::vector<installed_item> items;
  bool has_config{};
  // What each settings control showed at first, so only changes are saved
  std::array<std::string, std::size(SETTING_CONTROLS)> initial_settings;
};

std::wstring to_wide(const std::string_view text) {
  if (text.empty()) {
    return {};
  }
  const int32_t length = static_cast<int32_t>(text.size());
  std::wstring result(
      MultiByteToWideChar(CP_UTF8, 0, text.data(), length, nullptr, 0), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), length, result.data(),
                      static_cast<int32_t>(result.size()));
  return result;
}

std::string get_text(const HWND dialog, const int32_t control) {
  wchar_t text[256]{};
  const int32_t length = static_cast<int32_t>(GetDlgItemTextW(
      dialog, control, text, static_cast<int32_t>(std::size(text))));
  if (length == 0) {
    return {};
  }
  std::string result(WideCharToMultiByte(CP_UTF8, 0, text, length, nullptr, 0,
                                         nullptr, nullptr),
                     '\0');
  WideCharToMultiByte(CP_UTF8, 0, text, length, result.data(),
                      static_cast<int32_t>(result.size()), nullptr, nullptr);
  return result;
}

void show_message(const HWND dialog, const std::string_view message) {
  MessageBoxW(dialog, to_wide(message).c_str(), L"BOIII", MB_OK | MB_ICONERROR);
}

void reject_input(const HWND dialog, const int32_t control,
                  const std::string_view message) {
  show_message(dialog, message);
  SendMessageW(dialog, WM_NEXTDLGCTL,
               reinterpret_cast<WPARAM>(GetDlgItem(dialog, control)), TRUE);
}

void fill_list(const HWND dialog, const int32_t control,
               const std::initializer_list<const wchar_t *> entries,
               const int32_t selected) {
  for (const wchar_t *const entry : entries) {
    SendDlgItemMessageW(dialog, control, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(entry));
  }
  SendDlgItemMessageW(dialog, control, CB_SETCURSEL, selected, 0);
}

bool is_checked(const HWND dialog, const int32_t control) {
  return IsDlgButtonChecked(dialog, control) == BST_CHECKED;
}

int32_t get_selection(const HWND dialog, const int32_t control) {
  return static_cast<int32_t>(
      SendDlgItemMessageW(dialog, control, CB_GETCURSEL, 0, 0));
}

bool is_game_process_running() {
  const utils::nt::handle<-1> snapshot =
      CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (!snapshot) {
    return false;
  }

  PROCESSENTRY32W entry{};
  entry.dwSize = sizeof(entry);
  for (BOOL found = Process32FirstW(snapshot, &entry); found;
       found = Process32NextW(snapshot, &entry)) {
    if (entry.th32ProcessID != GetCurrentProcessId() &&
        (_wcsicmp(entry.szExeFile, L"BlackOps3.exe") == 0 ||
         _wcsicmp(entry.szExeFile, L"boiii.exe") == 0)) {
      return true;
    }
  }
  return false;
}

// Game settings

std::filesystem::path get_config_path() {
  return game::get_game_path() / "boiii_players" / "config.ini";
}

std::optional<std::string> read_config() {
  const std::filesystem::path path = get_config_path();
  std::error_code error;
  const uintmax_t size = std::filesystem::file_size(path, error);
  if (error || size > MAX_CONFIG_SIZE) {
    return std::nullopt;
  }
  std::string content(static_cast<size_t>(size), '\0');
  std::ifstream stream(path, std::ios::binary);
  if (!stream || !stream.read(content.data(),
                              static_cast<std::streamsize>(content.size()))) {
    return std::nullopt;
  }
  return content;
}

// Replaces the file in one step, so a crash can't leave half a config behind
bool write_config(const std::string &content) {
  const std::filesystem::path path = get_config_path();
  std::filesystem::path temporary = path;
  temporary += ".tmp";

  std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
  stream.write(content.data(), static_cast<std::streamsize>(content.size()));
  stream.close();
  if (stream &&
      MoveFileExW(temporary.c_str(), path.c_str(),
                  MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    return true;
  }

  std::error_code error;
  std::filesystem::remove(temporary, error);
  return false;
}

std::string get_setting_text(const HWND dialog,
                             const setting_control &control) {
  switch (control.type) {
  case control_type::list:
    return std::to_string(get_selection(dialog, control.control));
  case control_type::checkbox:
    return is_checked(dialog, control.control) ? "1" : "0";
  default:
    return get_text(dialog, control.control);
  }
}

void fill_resolutions(const HWND dialog) {
  std::set<std::pair<DWORD, DWORD>, std::greater<>> sizes;
  DEVMODEW mode{};
  mode.dmSize = sizeof(mode);
  for (DWORD i = 0; EnumDisplaySettingsW(nullptr, i, &mode); ++i) {
    sizes.emplace(mode.dmPelsWidth, mode.dmPelsHeight);
  }
  for (const auto &[width, height] : sizes) {
    if (const std::optional<std::string> size =
            parse_resolution(std::format("{}x{}", width, height))) {
      SendDlgItemMessageW(dialog, LAUNCHER_RESOLUTION, CB_ADDSTRING, 0,
                          reinterpret_cast<LPARAM>(to_wide(*size).c_str()));
    }
  }
}

void show_settings(const HWND dialog, dialog_state &state) {
  const std::optional<std::string> config = read_config();
  state.has_config = config.has_value();
  ShowWindow(GetDlgItem(dialog, LAUNCHER_SETTINGS_NOTE),
             state.has_config ? SW_HIDE : SW_SHOW);

  fill_list(dialog, LAUNCHER_DISPLAY_MODE,
            {L"Windowed", L"Fullscreen", L"Borderless window"}, -1);
  fill_resolutions(dialog);

  for (size_t i = 0; i < std::size(SETTING_CONTROLS); ++i) {
    const setting_control &control = SETTING_CONTROLS[i];
    EnableWindow(GetDlgItem(dialog, control.control), state.has_config);

    const std::string_view key = get_setting_info(control.id).key;
    const std::string value =
        config ? get_config_value(*config, key).value_or("") : "";
    const std::optional<std::string> valid =
        validate_setting(control.id, value);
    switch (control.type) {
    case control_type::list:
      if (valid) {
        SendDlgItemMessageW(dialog, control.control, CB_SETCURSEL,
                            std::stoi(*valid), 0);
      }
      break;
    case control_type::checkbox:
      CheckDlgButton(dialog, control.control,
                     valid == "1" ? BST_CHECKED : BST_UNCHECKED);
      break;
    default:
      SetDlgItemTextW(dialog, control.control,
                      to_wide(sanitize_display_text(value, 32)).c_str());
      break;
    }
    state.initial_settings[i] = get_setting_text(dialog, control);
  }
}

bool save_settings(const HWND dialog, dialog_state &state) {
  std::vector<std::pair<std::string_view, std::string>> changes;
  for (size_t i = 0; i < std::size(SETTING_CONTROLS); ++i) {
    const setting_control &control = SETTING_CONTROLS[i];
    const std::string text = get_setting_text(dialog, control);
    if (!state.has_config || text == state.initial_settings[i]) {
      continue;
    }

    const setting_info &info = get_setting_info(control.id);
    const std::optional<std::string> value = validate_setting(control.id, text);
    if (!value) {
      reject_input(dialog, control.control,
                   control.id == setting::resolution
                       ? "Resolution must look like 1920x1080 and be at least "
                         "640x480."
                       : std::format("{} must be a whole number from {} to {}.",
                                     info.label, info.minimum, info.maximum));
      return false;
    }
    changes.emplace_back(info.key, *value);
  }
  if (changes.empty()) {
    return true;
  }

  // The game writes this file too and would undo the changes
  if (is_game_process_running()) {
    show_message(dialog, "Close the game before you change its settings.");
    return false;
  }

  std::optional<std::string> config = read_config();
  if (config) {
    for (const auto &[key, value] : changes) {
      config = set_config_value(std::move(*config), key, value);
    }
  }
  if (!config || !write_config(*config)) {
    show_message(dialog, "Could not save the game settings to " +
                             to_utf8(get_config_path()) + ".");
    return false;
  }

  for (size_t i = 0; i < std::size(SETTING_CONTROLS); ++i) {
    state.initial_settings[i] = get_setting_text(dialog, SETTING_CONTROLS[i]);
  }
  return true;
}

// Installed maps and mods

void show_installed_items(const HWND dialog,
                          const std::vector<installed_item> &items) {
  const HWND list = GetDlgItem(dialog, LAUNCHER_CONTENT_LIST);
  SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
               LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);

  RECT area{};
  GetClientRect(list, &area);
  const int32_t width = area.right - GetSystemMetrics(SM_CXVSCROLL);

  struct column {
    const wchar_t *title;
    int32_t percent;
  };
  constexpr column COLUMNS[] = {
      {L"Name", 50}, {L"Type", 10}, {L"Source", 15}, {L"Folder", 25}};
  for (int32_t i = 0; i < static_cast<int32_t>(std::size(COLUMNS)); ++i) {
    std::wstring title = COLUMNS[i].title;
    LVCOLUMNW column{};
    column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    column.pszText = title.data();
    column.cx = width * COLUMNS[i].percent / 100;
    column.iSubItem = i;
    SendMessageW(list, LVM_INSERTCOLUMNW, i, reinterpret_cast<LPARAM>(&column));
  }

  for (int32_t row = 0; row < static_cast<int32_t>(items.size()); ++row) {
    const installed_item &item = items[row];
    std::wstring cells[] = {
        to_wide(item.name),
        item.is_map ? L"Map" : L"Mod",
        item.from_steam ? L"Steam" : L"Game folder",
        to_wide(item.folder),
    };
    for (int32_t i = 0; i < static_cast<int32_t>(std::size(cells)); ++i) {
      LVITEMW cell{};
      cell.mask = LVIF_TEXT;
      cell.iItem = row;
      cell.iSubItem = i;
      cell.pszText = cells[i].data();
      SendMessageW(list, i == 0 ? LVM_INSERTITEMW : LVM_SETITEMW, 0,
                   reinterpret_cast<LPARAM>(&cell));
    }
  }
}

// Launching

option_set get_active_options() {
  option_set result;
  for (const option_info &info : LAUNCH_OPTIONS) {
    set_option(result, info.id, utils::flags::has_flag(info.name));
  }
  return result;
}

option_set get_chosen_options(const HWND dialog) {
  option_set result;
  const int32_t window_mode = get_selection(dialog, LAUNCHER_WINDOW_MODE);
  set_option(result, option::windowed, window_mode == 1);
  set_option(result, option::borderless, window_mode == 2);
  for (const option_checkbox &checkbox : OPTION_CHECKBOXES) {
    set_option(result, checkbox.id, is_checked(dialog, checkbox.control));
  }
  return result;
}

std::vector<std::wstring> get_process_arguments() {
  std::vector<std::wstring> result;
  int32_t count = 0;
  LPWSTR *const arguments = CommandLineToArgvW(GetCommandLineW(), &count);
  if (arguments != nullptr) {
    result.assign(arguments + std::min(count, 1), arguments + count);
    LocalFree(arguments);
  }
  return result;
}

// Starts this same exe again, since most options are read before the game loads
bool start_process(const option_set &options) {
  const std::wstring exe = utils::nt::library::get_by_address(start_process)
                               .get_path()
                               .make_preferred()
                               .wstring();
  std::wstring command_line =
      build_command_line(exe, get_process_arguments(), options);
  std::wstring title = to_wide("EZZ BOIII V" SHORTVERSION);

  STARTUPINFOW startup_info{};
  startup_info.cb = sizeof(startup_info);
  startup_info.lpTitle = title.data();
  PROCESS_INFORMATION process_info{};
  if (!CreateProcessW(
          exe.c_str(), command_line.data(), nullptr, nullptr, FALSE,
          has_option(options, option::noconsole) ? 0 : CREATE_NEW_CONSOLE,
          nullptr, game::get_game_path().c_str(), &startup_info,
          &process_info)) {
    return false;
  }
  CloseHandle(process_info.hThread);
  CloseHandle(process_info.hProcess);
  return true;
}

void launch(const HWND dialog, dialog_state &state) {
  const std::optional<std::string> name =
      validate_player_name(get_text(dialog, LAUNCHER_PLAYER_NAME));
  if (!name) {
    reject_input(dialog, LAUNCHER_PLAYER_NAME,
                 "Player name must be 1 to 16 characters: unaccented letters, "
                 "digits, spaces and common punctuation.");
    return;
  }
  if (!save_settings(dialog, state)) {
    return;
  }

  const option_set options = get_chosen_options(dialog);
  utils::properties::store("playerName", *name);
  utils::properties::store("launchOptions", format_options(options));

  const bool keep_open = has_option(options, option::keep_launcher);
  if (!keep_open && options == state.active_options) {
    EndDialog(dialog, IDOK);
    return;
  }
  if (!start_process(options)) {
    show_message(dialog, std::format("Could not start BOIII (error {}).",
                                     GetLastError()));
    return;
  }
  if (!keep_open) {
    EndDialog(dialog, IDCANCEL);
  }
}

void initialize_dialog(const HWND dialog, dialog_state &state) {
  const HINSTANCE module = utils::nt::library::get_by_address(run);
  for (const auto &[type, metric] :
       {std::pair(ICON_SMALL, SM_CXSMICON), std::pair(ICON_BIG, SM_CXICON)}) {
    const int32_t size = GetSystemMetrics(metric);
    SendMessageW(dialog, WM_SETICON, type,
                 reinterpret_cast<LPARAM>(
                     LoadImageW(module, MAKEINTRESOURCEW(ID_ICON), IMAGE_ICON,
                                size, size, LR_SHARED)));
  }

  std::string name =
      sanitize_player_name(utils::properties::load("playerName").value_or(""));
  if (name.empty()) {
    name = sanitize_player_name(utils::nt::get_user_name());
  }
  if (name.empty()) {
    name = "Unknown Soldier";
  }
  SendDlgItemMessageW(dialog, LAUNCHER_PLAYER_NAME, EM_LIMITTEXT,
                      MAX_PLAYER_NAME_LENGTH, 0);
  SetDlgItemTextW(dialog, LAUNCHER_PLAYER_NAME, to_wide(name).c_str());

  const option_set options =
      parse_options(utils::properties::load("launchOptions").value_or("")) |
      state.active_options;
  fill_list(dialog, LAUNCHER_WINDOW_MODE,
            {L"Use the game setting", L"Windowed", L"Borderless window"},
            has_option(options, option::borderless) ? 2
            : has_option(options, option::windowed) ? 1
                                                    : 0);
  for (const option_checkbox &checkbox : OPTION_CHECKBOXES) {
    CheckDlgButton(dialog, checkbox.control,
                   has_option(options, checkbox.id) ? BST_CHECKED
                                                    : BST_UNCHECKED);
  }

  show_settings(dialog, state);
  show_installed_items(dialog, state.items);
  SetFocus(GetDlgItem(dialog, IDOK));
}

INT_PTR CALLBACK dialog_procedure(const HWND dialog, const UINT message,
                                  const WPARAM wparam, const LPARAM lparam) {
  // An exception must not leave a function that Windows calls
  try {
    if (message == WM_INITDIALOG) {
      SetWindowLongPtrW(dialog, DWLP_USER, lparam);
      initialize_dialog(dialog, *reinterpret_cast<dialog_state *>(lparam));
      return FALSE; // The focus is already set
    }
    if (message == WM_COMMAND && LOWORD(wparam) == IDOK) {
      launch(dialog, *reinterpret_cast<dialog_state *>(
                         GetWindowLongPtrW(dialog, DWLP_USER)));
      return TRUE;
    }
    if (message == WM_COMMAND && LOWORD(wparam) == IDCANCEL) {
      EndDialog(dialog, IDCANCEL);
      return TRUE;
    }
  } catch (const std::exception &error) {
    MessageBoxA(dialog, error.what(), "BOIII", MB_OK | MB_ICONERROR);
    EndDialog(dialog, IDCANCEL);
    return TRUE;
  }
  return FALSE;
}
} // namespace

bool run() {
  INITCOMMONCONTROLSEX controls{};
  controls.dwSize = sizeof(controls);
  controls.dwICC = ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES;
  InitCommonControlsEx(&controls);

  // Items subscribed to in Steam are next to the game in the same library
  const std::filesystem::path &game_path = game::get_game_path();
  dialog_state state{};
  state.active_options = get_active_options();
  state.items =
      list_installed_items(game_path / "usermaps", game_path / "mods",
                           game_path.parent_path().parent_path() / "workshop" /
                               "content" / game::APP_ID_STR);

  const INT_PTR result =
      DialogBoxParamW(utils::nt::library::get_by_address(run),
                      MAKEINTRESOURCEW(LAUNCHER_DIALOG), nullptr,
                      dialog_procedure, reinterpret_cast<LPARAM>(&state));
  if (result == -1) {
    throw std::runtime_error("Failed to open the launcher window");
  }
  return result == IDOK;
}
} // namespace launcher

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

#include <commctrl.h>

#pragma comment(lib, "comctl32.lib")

namespace launcher {
namespace {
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

struct dialog_state {
  option_set active_options;
  std::vector<installed_item> items;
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

bool is_checked(const HWND dialog, const int32_t control) {
  return IsDlgButtonChecked(dialog, control) == BST_CHECKED;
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
  std::wstring title = to_wide("BOIII Free Audited V" SHORTVERSION);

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
  for (const option_checkbox &checkbox : OPTION_CHECKBOXES) {
    CheckDlgButton(dialog, checkbox.control,
                   has_option(options, checkbox.id) ? BST_CHECKED
                                                    : BST_UNCHECKED);
  }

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

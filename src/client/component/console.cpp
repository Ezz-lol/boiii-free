#include <std_include.hpp>

#include "console.hpp"

#include <resource.hpp>

#include <game/utils.hpp>

#include <component/command.hpp>
#include <component/lua/lua_state.hpp>
#include <loader/component_loader.hpp>

#if __has_include("version.hpp")
#include "version.hpp" // IWYU pragma: keep
#else
#ifndef SHORTVERSION
#define SHORTVERSION "0"
#endif
#endif

#include <utils/concurrency.hpp>
#include <utils/flags.hpp>
#include <utils/hook.hpp>
#include <utils/image.hpp>
#include <utils/thread.hpp>

#include "scheduler.hpp"

#include <utils/io.hpp>
#include <utils/nt.hpp>

#include <dwmapi.h>
#include <richedit.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <sstream>
#include <unordered_set>
#include <vector>

#pragma comment(lib, "dwmapi.lib")

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif

#define CONSOLE_BUFFER_SIZE 16384
constexpr int32_t CONSOLE_MIN_WIDTH = 900;
constexpr int32_t CONSOLE_MIN_HEIGHT = 520;
constexpr int32_t CONSOLE_HEADER_HEIGHT = 36;
constexpr int32_t CONSOLE_INPUT_HEIGHT = 26;
constexpr int32_t CONSOLE_MARGIN = 8;
constexpr int32_t COMPLETION_HINT_HEIGHT = 40;
constexpr int32_t COMPLETION_HINT_MAX_HEIGHT = 8 + 14 * 11;

namespace console {
namespace {
std::atomic_bool started{false};
std::atomic_bool terminate_runner{false};
std::mutex pending_output_mutex;
std::condition_variable pending_output_cv;
std::string pending_output;
std::atomic_bool output_post_pending{false};
utils::concurrency::container<std::string> pending_title{};
std::vector<std::string> dvar_name_list{};
std::mutex dvar_list_mutex;
std::atomic_bool dvar_list_loaded{false};
std::atomic_bool dvar_list_loading{false};
std::atomic_size_t dynamic_name_count{0};
std::atomic_bool close_requested{false};
HWND completion_hint_hwnd{nullptr};
std::vector<std::string> tab_cycle_matches{};
std::string tab_cycle_partial{};
size_t tab_cycle_index{0};

bool hide_external_console() { return utils::flags::has_flag("noconsole"); }

// Whether the player may type commands. A dedicated server is managed from its
// console, so there it is always allowed.
bool accepts_commands() {
  static const bool result =
      game::is_server() || utils::flags::has_flag("console");
  return result;
}

std::vector<std::string> command_history{};
size_t history_index{0};
std::string history_draft{};

constexpr UINT WM_APPEND_CONSOLE_TEXT = WM_APP + 0x1337;
constexpr UINT WM_SET_CONSOLE_TITLE = WM_APP + 0x1338;
constexpr size_t MAX_CONSOLE_CHARS = 1'000'000;
constexpr size_t MAX_CONSOLE_LINES = 20'000;
constexpr int32_t COMPLETION_HINT_CONTROL_ID = 0x66;

COLORREF get_cod_color(const char code) {
  switch (code) {
  case '0':
    return RGB(0, 0, 0);
  case '1':
    return RGB(237, 92, 92);
  case '2':
    return RGB(96, 200, 120);
  case '3':
    return RGB(232, 209, 96);
  case '4':
    return RGB(96, 150, 237);
  case '5':
    return RGB(96, 210, 220);
  case '6':
    return RGB(220, 120, 220);
  case '7':
    return RGB(235, 235, 238);
  case '8':
    return RGB(235, 160, 90);
  case '9':
    return RGB(150, 150, 156);
  default:
    return RGB(228, 228, 231);
  }
}

COLORREF get_error_color() { return RGB(248, 113, 113); }
COLORREF get_warning_color() { return RGB(232, 194, 84); }
COLORREF get_info_color() { return RGB(161, 161, 170); }
COLORREF get_bracket_tag_color() { return RGB(96, 165, 250); }
COLORREF get_default_console_color() { return RGB(228, 228, 231); }
COLORREF get_background_color() { return RGB(24, 24, 27); }
COLORREF get_hint_background_color() { return RGB(38, 38, 46); }

void reset_tab_cycle() {
  tab_cycle_matches.clear();
  tab_cycle_partial.clear();
  tab_cycle_index = 0;
}

int compare_dvar_names_ci(const std::string &a, const std::string &b) {
  const size_t min_len = std::min(a.size(), b.size());
  const int32_t cmp = min_len ? _strnicmp(a.c_str(), b.c_str(), min_len) : 0;
  if (cmp != 0) {
    return cmp;
  }
  if (a.size() == b.size()) {
    return 0;
  }
  return a.size() < b.size() ? -1 : 1;
}

bool dvar_name_less(const std::string &a, const std::string &b) {
  const int32_t cmp = _stricmp(a.c_str(), b.c_str());
  if (cmp != 0) {
    return cmp < 0;
  }
  return a < b;
}

std::string to_lower_copy(const std::string_view s) {
  std::string out(s);
  for (char &c : out) {
    const uint8_t uc = static_cast<uint8_t>(c);
    c = static_cast<char>(std::tolower(uc));
  }
  return out;
}

constexpr std::string_view ERROR_KEYWORDS[] = {
    "error",
    "failed",
    "could not find",
    "stack traceback",
    "attempt to index a nil value",
    "function expected instead of nil",
    "invalid line",
    "missing asset",
    "couldn't exec",
    "tried to load asset",
    "could not load default asset",
};
constexpr std::string_view WARNING_KEYWORDS[] = {"warn", "unknown command"};
constexpr std::string_view INFO_KEYWORDS[] = {"loading", "loaded", "connecting",
                                              "connected"};

COLORREF get_line_base_color(const std::string_view line) {
  if (line.starts_with("[WARNING]")) {
    return get_warning_color();
  }

  if (!line.empty() && line[0] == '[' &&
      line.find('^') == std::string_view::npos) {
    return get_bracket_tag_color();
  }

  if (!line.empty() && line[0] == ']') {
    return RGB(245, 242, 240);
  }

  static std::string lowered;
  lowered.assign(line);
  for (char &c : lowered) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }

  const auto contains_any = [](const auto &keywords) {
    return std::ranges::any_of(keywords, [](const std::string_view keyword) {
      return lowered.find(keyword) != std::string::npos;
    });
  };

  if (contains_any(ERROR_KEYWORDS)) {
    return get_error_color();
  }
  if (contains_any(WARNING_KEYWORDS)) {
    return get_warning_color();
  }
  if (contains_any(INFO_KEYWORDS)) {
    return get_info_color();
  }
  return get_default_console_color();
}

void append_colored_text(const HWND richedit, const char *text, size_t len,
                         COLORREF color) {
  if (!richedit || !text || len == 0) {
    return;
  }

  const int32_t wlen = MultiByteToWideChar(
      CP_UTF8, 0, text, static_cast<int32_t>(len), nullptr, 0);
  if (wlen <= 0) {
    return;
  }

  // Reused across calls instead of a fresh vector every time. This function
  // only ever runs on the console UI thread (con_wnd_proc's thread), so a
  // plain static is safe without extra locking. Capacity grows to the
  // largest batch seen and is then reused indefinitely, avoiding a
  // heap alloc/free cycle on every color run under sustained print load.
  static std::vector<wchar_t> wbuf;
  wbuf.resize(static_cast<size_t>(wlen) + 1);
  MultiByteToWideChar(CP_UTF8, 0, text, static_cast<int32_t>(len), wbuf.data(),
                      wlen);
  wbuf[static_cast<size_t>(wlen)] = L'\0';

  CHARRANGE cr_end;
  cr_end.cpMin = -1;
  cr_end.cpMax = -1;
  SendMessageW(richedit, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&cr_end));

  CHARFORMAT2W cf{};
  cf.cbSize = sizeof(cf);
  cf.dwMask = CFM_COLOR;
  cf.crTextColor = color;
  cf.dwEffects = 0;
  SendMessageW(richedit, EM_SETCHARFORMAT, SCF_SELECTION,
               reinterpret_cast<LPARAM>(&cf));
  SendMessageW(richedit, EM_REPLACESEL, FALSE,
               reinterpret_cast<LPARAM>(wbuf.data()));
}

// RichEdit caches a wrap rectangle. Minimize or deleting from the start of
// the document can leave it stuck at a tiny width.
void refresh_richedit_layout(const HWND richedit) {
  if (!richedit || !IsWindow(richedit)) {
    return;
  }

  RECT rc{};
  GetClientRect(richedit, &rc);
  if ((rc.right - rc.left) <= 1 || (rc.bottom - rc.top) <= 1) {
    return;
  }

  SendMessageW(richedit, EM_SETRECT, 0, reinterpret_cast<LPARAM>(&rc));
}

LONG line_start_from_char(const HWND richedit, const LONG index) {
  const LONG line = static_cast<LONG>(
      SendMessageW(richedit, EM_LINEFROMCHAR, static_cast<WPARAM>(index), 0));
  return static_cast<LONG>(
      SendMessageW(richedit, EM_LINEINDEX, static_cast<WPARAM>(line), 0));
}

size_t tracked_lines = 0;
size_t tracked_chars = 0;

LONG trim_console_buffer(const HWND richedit, const size_t limit_scale) {
  if (game::full_logs() || (tracked_lines <= MAX_CONSOLE_LINES * limit_scale &&
                            tracked_chars <= MAX_CONSOLE_CHARS * limit_scale)) {
    return 0;
  }

  const LONG line_count =
      static_cast<LONG>(SendMessageW(richedit, EM_GETLINECOUNT, 0, 0));
  const LONG text_len =
      static_cast<LONG>(SendMessageW(richedit, WM_GETTEXTLENGTH, 0, 0));
  tracked_lines = static_cast<size_t>(line_count);
  tracked_chars = static_cast<size_t>(text_len);

  const bool too_many_lines =
      line_count > static_cast<LONG>(MAX_CONSOLE_LINES * limit_scale);
  const bool too_many_chars =
      text_len > static_cast<LONG>(MAX_CONSOLE_CHARS * limit_scale);

  if (!too_many_lines && !too_many_chars) {
    return 0;
  }

  LONG cut_at = 0;

  if (too_many_lines) {
    const LONG target_line =
        line_count - static_cast<LONG>(MAX_CONSOLE_LINES / 2);
    cut_at = (std::max)(cut_at, static_cast<LONG>(SendMessageW(
                                    richedit, EM_LINEINDEX, target_line, 0)));
  }

  if (too_many_chars) {
    const LONG char_cut = text_len - static_cast<LONG>(MAX_CONSOLE_CHARS / 2);
    cut_at = (std::max)(cut_at, line_start_from_char(richedit, char_cut));
  }

  if (cut_at <= 0 || cut_at >= text_len) {
    return 0;
  }

  CHARRANGE cr;
  cr.cpMin = 0;
  cr.cpMax = cut_at;
  SendMessageW(richedit, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&cr));
  SendMessageW(richedit, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(L""));

  tracked_lines =
      static_cast<size_t>(SendMessageW(richedit, EM_GETLINECOUNT, 0, 0));
  tracked_chars =
      static_cast<size_t>(SendMessageW(richedit, WM_GETTEXTLENGTH, 0, 0));

  refresh_richedit_layout(richedit);
  return cut_at;
}

struct run_accumulator {
  HWND richedit;
  std::string &buffer; // reused across calls, see append_text_with_severity
  COLORREF current_color{};
  bool has_color{false};

  run_accumulator(const HWND h, std::string &buf) : richedit(h), buffer(buf) {
    buffer.clear();
  }

  void add(const std::string_view text, const COLORREF color) {
    if (text.empty()) {
      return;
    }
    if (has_color && color != current_color) {
      flush();
    }
    current_color = color;
    has_color = true;
    buffer.append(text.data(), text.size());
  }

  void flush() {
    if (!buffer.empty()) {
      append_colored_text(richedit, buffer.data(), buffer.size(),
                          current_color);
      buffer.clear();
    }
    has_color = false;
  }
};

void append_line_colored(run_accumulator &acc, const std::string_view line,
                         COLORREF base_color) {
  size_t i = 0;
  while (i < line.size()) {
    if (i + 1 < line.size() && line[i] == '^' && line[i + 1] >= '0' &&
        line[i + 1] <= '9') {
      const COLORREF cod_color = get_cod_color(line[i + 1]);
      i += 2;
      const size_t start = i;
      while (i < line.size()) {
        if (i + 1 < line.size() && line[i] == '^' && line[i + 1] >= '0' &&
            line[i + 1] <= '9') {
          break;
        }
        if (line[i] == '\n') {
          break;
        }
        i++;
      }
      if (i > start) {
        acc.add(line.substr(start, i - start), cod_color);
      }
    } else {
      const size_t start = i;
      while (i < line.size()) {
        if (i + 1 < line.size() && line[i] == '^' && line[i + 1] >= '0' &&
            line[i + 1] <= '9') {
          break;
        }
        if (line[i] == '\n') {
          i++;
          break;
        }
        i++;
      }
      acc.add(line.substr(start, i - start), base_color);
    }
  }
}

void append_text_with_severity(const HWND richedit, const std::string &text) {
  if (!richedit || text.empty()) {
    return;
  }

  static std::string run_buffer;

  // Read scroll state before WM_SETREDRAW; RichEdit can report nPage == 0
  // while redraw is off, which looks like the user scrolled up.
  SCROLLINFO scroll_info{};
  scroll_info.cbSize = sizeof(scroll_info);
  scroll_info.fMask = SIF_ALL;
  GetScrollInfo(richedit, SB_VERT, &scroll_info);
  const bool was_at_bottom =
      scroll_info.nMax <= 0 ||
      (scroll_info.nPos + static_cast<int32_t>(scroll_info.nPage) + 32 >=
       scroll_info.nMax);

  CHARRANGE selection{};
  SendMessageW(richedit, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&selection));
  POINT scroll_pos{};
  SendMessageW(richedit, EM_GETSCROLLPOS, 0,
               reinterpret_cast<LPARAM>(&scroll_pos));

  SendMessageW(richedit, WM_SETREDRAW, FALSE, 0);

  tracked_lines += static_cast<size_t>(std::ranges::count(text, '\n'));
  tracked_chars += text.size();
  const LONG removed = trim_console_buffer(richedit, was_at_bottom ? 1 : 2);
  selection.cpMin = (std::max)(0L, selection.cpMin - removed);
  selection.cpMax = (std::max)(0L, selection.cpMax - removed);

  run_accumulator acc(richedit, run_buffer);

  std::string_view remaining(text);
  while (!remaining.empty()) {
    const size_t nl = remaining.find('\n');
    std::string_view line_view;
    if (nl != std::string_view::npos) {
      line_view = remaining.substr(0, nl + 1);
      remaining.remove_prefix(nl + 1);
    } else {
      line_view = remaining;
      remaining = {};
    }

    const COLORREF base_color = get_line_base_color(line_view);
    append_line_colored(acc, line_view, base_color);
  }

  acc.flush();

  if (!was_at_bottom || selection.cpMin != selection.cpMax) {
    SendMessageW(richedit, EM_EXSETSEL, 0,
                 reinterpret_cast<LPARAM>(&selection));
  }

  if (was_at_bottom) {
    SendMessageW(richedit, WM_VSCROLL, SB_BOTTOM, 0);
  } else {
    SendMessageW(richedit, EM_SETSCROLLPOS, 0,
                 reinterpret_cast<LPARAM>(&scroll_pos));
  }

  SendMessageW(richedit, WM_SETREDRAW, TRUE, 0);
  InvalidateRect(richedit, nullptr, FALSE);
}

std::string get_window_text_safe(const HWND hwnd) {
  if (!hwnd) {
    return {};
  }

  const int32_t len = GetWindowTextLengthA(hwnd);
  if (len <= 0) {
    return {};
  }

  std::string text(static_cast<size_t>(len), '\0');
  GetWindowTextA(hwnd, text.data(), len + 1);
  text.resize(static_cast<size_t>(len));
  return text;
}

void restore_input_caret() {
  if (!*game::s_wcd::hwndInputLine || !IsWindow(*game::s_wcd::hwndInputLine)) {
    return;
  }

  if (GetFocus() != *game::s_wcd::hwndInputLine) {
    return;
  }

  DWORD sel_start = 0;
  DWORD sel_end = 0;
  SendMessageA(*game::s_wcd::hwndInputLine, EM_GETSEL,
               reinterpret_cast<WPARAM>(&sel_start),
               reinterpret_cast<LPARAM>(&sel_end));
  SendMessageA(*game::s_wcd::hwndInputLine, EM_SETSEL, sel_start, sel_end);

  CreateCaret(*game::s_wcd::hwndInputLine, nullptr, 0,
              CONSOLE_INPUT_HEIGHT - 6);
  ShowCaret(*game::s_wcd::hwndInputLine);
}

std::string format_hint_text(const std::string &text) {
  std::string formatted;
  formatted.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\n' && (i == 0 || text[i - 1] != '\r')) {
      formatted += '\r';
    }
    formatted += text[i];
  }
  return formatted;
}

void reposition_completion_hint(const int32_t popup_height_requested) {
  if (!completion_hint_hwnd || !*game::s_wcd::hwndInputLine ||
      !*game::s_wcd::hWnd) {
    return;
  }

  const int32_t popup_height =
      (std::min)(popup_height_requested, COMPLETION_HINT_MAX_HEIGHT);

  RECT console_rect{};
  GetClientRect(*game::s_wcd::hWnd, &console_rect);
  const int32_t client_width =
      (std::max)(0,
                 static_cast<int32_t>(console_rect.right - console_rect.left));
  const int32_t client_height =
      (std::max)(0,
                 static_cast<int32_t>(console_rect.bottom - console_rect.top));
  const int32_t input_y = client_height - CONSOLE_INPUT_HEIGHT - CONSOLE_MARGIN;
  const int32_t hint_y = (std::max)(CONSOLE_MARGIN, input_y - popup_height - 4);
  const int32_t popup_width =
      (std::max)(320, client_width - CONSOLE_MARGIN * 2);

  SetWindowPos(completion_hint_hwnd, HWND_TOP, CONSOLE_MARGIN, hint_y,
               popup_width, popup_height, SWP_SHOWWINDOW | SWP_NOACTIVATE);
  InvalidateRect(completion_hint_hwnd, nullptr, TRUE);
}

void update_completion_hint(const std::string &text) {
  if (!completion_hint_hwnd) {
    return;
  }

  if (text.empty()) {
    SetWindowTextA(completion_hint_hwnd, "");
    ShowWindow(completion_hint_hwnd, SW_HIDE);
    return;
  }

  const std::string formatted = format_hint_text(text);
  SetWindowTextA(completion_hint_hwnd, formatted.c_str());

  const size_t line_count =
      1 + std::count(formatted.begin(), formatted.end(), '\n');
  const int32_t popup_height =
      (std::max)(COMPLETION_HINT_HEIGHT,
                 static_cast<int32_t>(line_count * 14 + 8));
  reposition_completion_hint(popup_height);
  ShowWindow(completion_hint_hwnd, SW_SHOW);
  InvalidateRect(completion_hint_hwnd, nullptr, TRUE);
}

void collect_registered_commands(std::vector<std::string> &out) {
  const game::cmd::cmd_function_s *current_function = *game::cmd::cmd_functions;
  while (current_function) {
    if (current_function->name && current_function->name[0]) {
      out.emplace_back(current_function->name);
    }
    current_function = current_function->next;
  }
}

void load_dvar_list() {
  if (dvar_list_loaded || dvar_list_loading.exchange(true)) {
    return;
  }

  try {
    std::vector<std::string> loaded;
    std::string data;

    const std::filesystem::path path =
        game::get_data_path() / "lookup_tables/dvar_list.txt";
    if (utils::io::read_file(path.string(), &data)) {
      std::istringstream iss(data);
      std::string line;
      std::unordered_set<std::string> seen;
      while (std::getline(iss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
          line.pop_back();
        if (!line.empty() && seen.insert(line).second)
          loaded.push_back(line);
      }
    }

    collect_registered_commands(loaded);

    if (!loaded.empty()) {
      std::sort(loaded.begin(), loaded.end(), dvar_name_less);
      loaded.erase(std::unique(loaded.begin(), loaded.end(),
                               [](const std::string &a, const std::string &b) {
                                 return _stricmp(a.c_str(), b.c_str()) == 0;
                               }),
                   loaded.end());
      {
        std::lock_guard lock(dvar_list_mutex);
        dvar_name_list = std::move(loaded);
      }
      dvar_list_loaded = true;
    }
  } catch (...) {
  }

  dvar_list_loading = false;
}

void merge_dynamic_names() {
  const size_t total = game::get_registered_dvar_name_count() +
                       command::get_registered_command_count();

  if (total == dynamic_name_count && dvar_list_loaded) {
    return;
  }

  const std::vector<std::string> &custom_dvars =
      game::get_registered_dvar_names();
  std::vector<std::string> custom_commands =
      command::get_registered_command_names();

  std::vector<std::string> merged;
  {
    std::lock_guard lock(dvar_list_mutex);
    merged = dvar_name_list;
  }

  merged.reserve(merged.size() + custom_dvars.size() + custom_commands.size());
  for (const std::string &name : custom_dvars) {
    merged.push_back(name);
  }
  for (std::string &name : custom_commands) {
    merged.push_back(std::move(name));
  }

  std::sort(merged.begin(), merged.end(), dvar_name_less);
  merged.erase(std::unique(merged.begin(), merged.end(),
                           [](const std::string &a, const std::string &b) {
                             return _stricmp(a.c_str(), b.c_str()) == 0;
                           }),
               merged.end());

  {
    std::lock_guard lock(dvar_list_mutex);
    dvar_name_list = std::move(merged);
  }

  dvar_list_loaded = true;
  dynamic_name_count = total;
}

// The name list covers every build and mode, so only suggest names that
// exist right now; the rest would just print "Unknown command"
bool is_registered_name(const std::string &name,
                        const std::unordered_set<std::string> &commands) {
  if (commands.contains(to_lower_copy(name))) {
    return true;
  }
  game::EngineDependentDvarMut dvar = game::Dvar_FindVar(name.c_str());
  return static_cast<bool>(dvar);
}

bool starts_with_ci(const std::string &s, const std::string &prefix) {
  if (s.size() < prefix.size()) {
    return false;
  }
  return _strnicmp(s.c_str(), prefix.c_str(), prefix.size()) == 0;
}

bool collect_dvar_matches(const std::string &current,
                          std::vector<std::string> &matches,
                          std::string &prefix, std::string &partial) {
  if (current.empty()) {
    return false;
  }

  const size_t last_semicolon = current.find_last_of(';');
  const std::string command_part = (last_semicolon == std::string::npos)
                                       ? current
                                       : current.substr(last_semicolon + 1);

  size_t first_non_space = command_part.find_first_not_of(" \t");
  if (first_non_space == std::string::npos) {
    return false;
  }
  const std::string trimmed_command = command_part.substr(first_non_space);

  if (trimmed_command.find_first_of(" \t") != std::string::npos) {
    return false;
  }

  prefix = (last_semicolon == std::string::npos)
               ? ""
               : current.substr(0, last_semicolon + 1);
  prefix += command_part.substr(0, first_non_space);

  partial = trimmed_command;
  if (partial.empty()) {
    return false;
  }

  std::vector<std::string> snapshot;
  {
    std::lock_guard lock(dvar_list_mutex);
    snapshot = dvar_name_list;
  }

  if (snapshot.empty()) {
    return false;
  }

  constexpr size_t max_matches = 50;
  matches.clear();

  std::vector<std::string> command_names;
  collect_registered_commands(command_names);
  std::unordered_set<std::string> commands;
  for (const std::string &name : command_names) {
    commands.insert(to_lower_copy(name));
  }

  const std::_Vector_iterator<
      std::_Vector_val<std::_Simple_types<std::basic_string<char>>>>
      begin_it =
          std::lower_bound(snapshot.begin(), snapshot.end(), partial,
                           [](const std::string &s, const std::string &p) {
                             return compare_dvar_names_ci(s, p) < 0;
                           });

  std::_Vector_iterator<
      std::_Vector_val<std::_Simple_types<std::basic_string<char>>>>
      end_it = begin_it;
  while (end_it != snapshot.end() && starts_with_ci(*end_it, partial)) {
    ++end_it;
  }

  std::unordered_set<std::string> added_ci;
  for (std::_Vector_iterator<
           std::_Vector_val<std::_Simple_types<std::basic_string<char>>>>
           it = begin_it;
       it != end_it && matches.size() < max_matches; ++it) {
    if (!is_registered_name(*it, commands)) {
      continue;
    }
    matches.push_back(*it);
    added_ci.insert(to_lower_copy(*it));
  }

  if (matches.size() < max_matches) {
    const std::string partial_lower = to_lower_copy(partial);

    typedef std::pair<size_t, const std::string *> substring_hit_t;
    std::vector<substring_hit_t> substring_hits;
    substring_hits.reserve(snapshot.size());

    for (const std::string &name : snapshot) {
      const std::string name_lower = to_lower_copy(name);
      if (added_ci.contains(name_lower)) {
        continue;
      }

      const size_t pos = name_lower.find(partial_lower);
      if (pos != std::string::npos && is_registered_name(name, commands)) {
        substring_hits.emplace_back(pos, &name);
      }
    }

    std::sort(substring_hits.begin(), substring_hits.end(),
              [](substring_hit_t &a, substring_hit_t &b) {
                if (a.first != b.first) {
                  return a.first < b.first;
                }
                return dvar_name_less(*a.second, *b.second);
              });

    for (const substring_hit_t &hit : substring_hits) {
      if (matches.size() >= max_matches) {
        break;
      }
      matches.push_back(*hit.second);
    }
  }

  return !matches.empty();
}

std::string build_match_hint(const std::string &partial,
                             const std::vector<std::string> &matches) {
  std::string hint;
  for (size_t i = 0; i < matches.size() && i < 10; ++i) {
    hint += matches[i] + "\n";
  }
  if (matches.size() > 10) {
    hint += "+" + std::to_string(matches.size() - 10) + " more";
  }
  return hint;
}

void preview_completion_hint(const HWND input_hwnd) {
  if (!dvar_list_loaded) {
    load_dvar_list();
  }
  merge_dynamic_names();

  if (!dvar_list_loaded || !completion_hint_hwnd) {
    update_completion_hint("");
    return;
  }

  const std::string current = get_window_text_safe(input_hwnd);
  if (current.find_first_not_of(" \t") == std::string::npos) {
    reset_tab_cycle();
    update_completion_hint("");
    return;
  }

  std::string prefix;
  std::string partial;
  std::vector<std::string> matches;
  if (!collect_dvar_matches(current, matches, prefix, partial)) {
    reset_tab_cycle();
    update_completion_hint("");
    return;
  }

  if (partial != tab_cycle_partial) {
    reset_tab_cycle();
  }

  const std::string hint = build_match_hint(partial, matches);
  update_completion_hint(hint);
}

bool try_autocomplete_dvar(const HWND input_hwnd) {
  if (!dvar_list_loaded) {
    load_dvar_list();
  }
  merge_dynamic_names();

  if (!dvar_list_loaded) {
    return false;
  }

  const std::string current = get_window_text_safe(input_hwnd);
  if (current.find_first_not_of(" \t") == std::string::npos) {
    return false;
  }

  std::string prefix;
  std::string partial;
  std::vector<std::string> matches;
  if (!collect_dvar_matches(current, matches, prefix, partial)) {
    update_completion_hint("");
    reset_tab_cycle();
    return false;
  }

  if (partial != tab_cycle_partial ||
      tab_cycle_matches.size() != matches.size() ||
      !std::equal(matches.begin(), matches.end(), tab_cycle_matches.begin(),
                  [](const std::string &a, const std::string &b) {
                    return _stricmp(a.c_str(), b.c_str()) == 0;
                  })) {
    tab_cycle_partial = partial;
    tab_cycle_matches = matches;
    tab_cycle_index = 0;
  }

  if (matches.size() == 1) {
    const std::string completed = prefix + matches[0];
    SetWindowTextA(input_hwnd, completed.c_str());
    SendMessageA(input_hwnd, EM_SETSEL, completed.size(),
                 static_cast<LPARAM>(completed.size()));
    update_completion_hint("");
    reset_tab_cycle();
    restore_input_caret();
    return true;
  }

  const bool all_prefix_matches =
      std::all_of(matches.begin(), matches.end(), [&](const std::string &m) {
        return starts_with_ci(m, partial);
      });

  if (all_prefix_matches) {
    size_t common_len = partial.size();
    for (; common_len < matches[0].size(); ++common_len) {
      const char c = matches[0][common_len];
      bool all_match = true;
      for (size_t i = 1; i < matches.size(); ++i) {
        if (common_len >= matches[i].size() ||
            static_cast<char>(
                std::tolower(static_cast<uint8_t>(matches[i][common_len]))) !=
                static_cast<char>(std::tolower(static_cast<uint8_t>(c)))) {
          all_match = false;
          break;
        }
      }
      if (!all_match) {
        break;
      }
    }

    if (common_len > partial.size()) {
      const std::string completed = prefix + matches[0].substr(0, common_len);
      SetWindowTextA(input_hwnd, completed.c_str());
      SendMessageA(input_hwnd, EM_SETSEL, completed.size(),
                   static_cast<LPARAM>(completed.size()));
      tab_cycle_partial = matches[0].substr(0, common_len);
      tab_cycle_index = 0;
      update_completion_hint(build_match_hint(tab_cycle_partial, matches));
      restore_input_caret();
      return true;
    }
  }

  const std::string &choice =
      tab_cycle_matches[tab_cycle_index % tab_cycle_matches.size()];
  const std::string completed = prefix + choice;
  SetWindowTextA(input_hwnd, completed.c_str());
  SendMessageA(input_hwnd, EM_SETSEL, completed.size(),
               static_cast<LPARAM>(completed.size()));
  ++tab_cycle_index;

  update_completion_hint(build_match_hint(partial, tab_cycle_matches));
  restore_input_caret();

  return true;
}

void print_message(const char *message) {
#ifndef NDEBUG
  OutputDebugStringA(message);
#endif

#ifndef NDEBUG
  game::trace("[printf] {}", message);
#endif

  if (started.load(std::memory_order_seq_cst) && !terminate_runner) {
    game::com::Com_Printf(game::consoleChannel_e::CHANNEL_DONT_FILTER,
                          game::consoleLabel_e::DEFAULT, "%s", message);
  }
}

constexpr std::string_view DEVELOPER_ONLY_MESSAGES[] = {
    "failed to find path to goal", " unknown weapon '"};

bool is_hidden_developer_message(const std::string_view message) {
  return std::ranges::any_of(DEVELOPER_ONLY_MESSAGES,
                             [&](const std::string_view text) {
                               return message.find(text) !=
                                      std::string_view::npos;
                             }) &&
         game::get_dvar_int("developer").value_or(0) < 1;
}

void queue_message(const char *message) {
  if (!message || !message[0] || is_hidden_developer_message(message)) {
    return;
  }

  {
    std::scoped_lock lock(pending_output_mutex);
    pending_output.append(message);
  }
  pending_output_cv.notify_one();
}

void take_pending_output(std::string &out) {
  out.clear();
  std::scoped_lock lock(pending_output_mutex);
  out.swap(pending_output);
}

void print_stub(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);

  va_list ap_copy;
  va_copy(ap_copy, ap);
  const int32_t needed = _vscprintf(fmt, ap_copy);
  va_end(ap_copy);

  if (needed > 0) {
    constexpr size_t max_print_len = 1 << 20;
    const size_t len = (std::min)(static_cast<size_t>(needed), max_print_len);
    std::string buffer(len + 1, '\0');
    vsnprintf_s(buffer.data(), buffer.size(), _TRUNCATE, fmt, ap);
    buffer.resize(len);
    print_message(buffer.c_str());
  }

  va_end(ap);
}

INT_PTR get_gray_brush() {
  static utils::image::object b(CreateSolidBrush(get_background_color()));
  return reinterpret_cast<INT_PTR>(b.get());
}

INT_PTR get_hint_brush() {
  static utils::image::object b(CreateSolidBrush(get_hint_background_color()));
  return reinterpret_cast<INT_PTR>(b.get());
}

bool font_family_exists(const std::wstring &name) {
  bool found = false;

  LOGFONTW lf{};
  lf.lfCharSet = DEFAULT_CHARSET;
  wcsncpy_s(lf.lfFaceName, name.c_str(), LF_FACESIZE - 1);

  const HDC dc = GetDC(nullptr);
  EnumFontFamiliesExW(
      dc, &lf,
      [](const LOGFONTW *, const TEXTMETRICW *, DWORD,
         LPARAM lparam) -> int32_t {
        *reinterpret_cast<bool *>(lparam) = true;
        return 0;
      },
      reinterpret_cast<LPARAM>(&found), 0);
  ReleaseDC(nullptr, dc);

  return found;
}

std::wstring pick_console_font() {
  if (font_family_exists(L"Cascadia Mono")) {
    return L"Cascadia Mono";
  }
  if (font_family_exists(L"Cascadia Code")) {
    return L"Cascadia Code";
  }
  if (font_family_exists(L"Consolas")) {
    return L"Consolas";
  }
  return L"Courier New";
}

void apply_modern_window_style(const HWND hwnd) {
  if (!hwnd) {
    return;
  }

  BOOL dark_mode = TRUE;
  DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark_mode,
                        sizeof(dark_mode));

  DWORD corner_preference = DWMWCP_ROUND;
  DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE,
                        &corner_preference, sizeof(corner_preference));
}

void force_exit_after(const DWORD grace_ms) {
  std::thread([grace_ms] {
    std::this_thread::sleep_for(std::chrono::milliseconds(grace_ms));
    TerminateProcess(GetCurrentProcess(), 1);
  }).detach();
}

void resize_console_controls(const HWND hwnd) {
  if (!hwnd || !*game::s_wcd::hwndBuffer || !*game::s_wcd::hwndInputLine) {
    return;
  }

  if (IsIconic(hwnd)) {
    return;
  }

  RECT rect{};
  GetClientRect(hwnd, &rect);

  constexpr int32_t margin = CONSOLE_MARGIN;
  constexpr int32_t input_height = CONSOLE_INPUT_HEIGHT;
  const int32_t client_width =
      (std::max)(0,
                 static_cast<int32_t>((rect.right - rect.left) - margin * 2));
  const int32_t client_height =
      (std::max)(0, static_cast<int32_t>((rect.bottom - rect.top)));

  if (client_width <= 0 || client_height <= 0) {
    return;
  }

  int32_t logo_width = 0;
  int32_t logo_height = 0;
  HBITMAP logo_bmp = nullptr;
  if (*game::s_wcd::codLogo) {
    logo_bmp = reinterpret_cast<HBITMAP>(
        SendMessageA(*game::s_wcd::codLogo, STM_GETIMAGE, IMAGE_BITMAP, 0));
    BITMAP bm{};
    if (logo_bmp && GetObjectA(logo_bmp, sizeof(bm), &bm) == sizeof(bm)) {
      logo_width = bm.bmWidth;
      logo_height = bm.bmHeight;
    }
  }

  const int32_t top_offset =
      (std::max)(CONSOLE_HEADER_HEIGHT, logo_height + 12);

  const int32_t buffer_height =
      (std::max)(0, client_height - top_offset - input_height - margin * 2);
  const int32_t input_y = client_height - input_height - margin;

  MoveWindow(*game::s_wcd::hwndBuffer, margin, top_offset, client_width,
             buffer_height, TRUE);
  MoveWindow(*game::s_wcd::hwndInputLine, margin, input_y, client_width,
             input_height, TRUE);
  refresh_richedit_layout(*game::s_wcd::hwndBuffer);

  if (completion_hint_hwnd && IsWindowVisible(completion_hint_hwnd)) {
    char hint_text[2048]{};
    GetWindowTextA(completion_hint_hwnd, hint_text, sizeof(hint_text));
    const size_t line_count =
        hint_text[0] == '\0'
            ? 0
            : 1 + std::count(std::begin(hint_text), std::end(hint_text), '\n');
    const int32_t popup_height =
        (std::max)(COMPLETION_HINT_HEIGHT,
                   static_cast<int32_t>((std::max)(line_count, size_t{4}) * 14 +
                                        8));
    reposition_completion_hint(popup_height);
  }

  if (*game::s_wcd::codLogo && logo_width > 0) {
    const int32_t x =
        (std::max)(margin, margin + (client_width - logo_width) / 2);
    constexpr int32_t y = 6;
    SetWindowPos(*game::s_wcd::codLogo, HWND_TOP, x, y, logo_width, logo_height,
                 SWP_NOACTIVATE);
  }

  restore_input_caret();
}

LRESULT con_wnd_proc(const HWND hwnd, const UINT msg, const WPARAM wparam,
                     const LPARAM lparam) {
  switch (msg) {
  case WM_CTLCOLOREDIT:
  case WM_CTLCOLORSTATIC:
    if (reinterpret_cast<HWND>(lparam) == completion_hint_hwnd) {
      SetBkColor(reinterpret_cast<HDC>(wparam), get_hint_background_color());
      SetTextColor(reinterpret_cast<HDC>(wparam), RGB(96, 165, 250));
      return get_hint_brush();
    }
    SetBkColor(reinterpret_cast<HDC>(wparam), get_background_color());
    SetTextColor(reinterpret_cast<HDC>(wparam), get_default_console_color());
    return get_gray_brush();
  case WM_SIZE:
    if (wparam != SIZE_MINIMIZED) {
      resize_console_controls(hwnd);
    }
    return 0;
  case WM_VSCROLL:
  case WM_MOUSEWHEEL:

    if (completion_hint_hwnd && IsWindowVisible(completion_hint_hwnd)) {
      SetWindowPos(completion_hint_hwnd, HWND_TOP, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    break;
  case WM_ACTIVATE:
    if (LOWORD(wparam) != WA_INACTIVE && *game::s_wcd::hwndInputLine) {
      preview_completion_hint(*game::s_wcd::hwndInputLine);
    }
    break;
  case WM_SET_CONSOLE_TITLE: {
    const std::string title = pending_title.access<std::string>(
        [](const std::string &value) { return value; });
    SetWindowTextA(hwnd, title.c_str());
    return 0;
  }
  case WM_APPEND_CONSOLE_TEXT: {
    static std::string text;
    output_post_pending = false;
    take_pending_output(text);
    if (!text.empty()) {
      append_text_with_severity(*game::s_wcd::hwndBuffer, text);
    }

    if (completion_hint_hwnd && IsWindowVisible(completion_hint_hwnd)) {
      SetWindowPos(completion_hint_hwnd, HWND_TOP, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    restore_input_caret();
    return 0;
  }
  case WM_CLOSE:
    if (!close_requested.exchange(true)) {
      ShowWindow(hwnd, SW_HIDE);
      force_exit_after(3000);
      game::cbuf::Cbuf_AddText(game::LOCAL_CLIENT_0, "quit\n");
    }
    [[fallthrough]];
  default:
    return utils::hook::invoke<LRESULT>(game::select(0x1422B97F0, 0x1405973E0),
                                        hwnd, msg, wparam, lparam);
  }

  return utils::hook::invoke<LRESULT>(game::select(0x1422B97F0, 0x1405973E0),
                                      hwnd, msg, wparam, lparam);
}

LRESULT input_line_wnd_proc(const HWND hwnd, const UINT msg,
                            const WPARAM wparam, const LPARAM lparam) {
  // The line is disabled too, but a program can still send it messages
  if (!accepts_commands() &&
      (msg == WM_KEYDOWN || msg == WM_CHAR || msg == WM_PASTE)) {
    return 0;
  }

  if ((msg == WM_KEYDOWN && wparam == VK_TAB) ||
      (msg == WM_CHAR && wparam == '\t')) {
    try_autocomplete_dvar(hwnd);
    return 0;
  }

  if (msg == WM_KEYDOWN && wparam == VK_UP) {
    if (!command_history.empty()) {
      if (history_index == command_history.size()) {
        history_draft = get_window_text_safe(hwnd);
      }
      if (history_index > 0) {
        --history_index;
      }
      const std::string &entry = command_history[history_index];
      SetWindowTextA(hwnd, entry.c_str());
      SendMessageA(hwnd, EM_SETSEL, entry.size(),
                   static_cast<LPARAM>(entry.size()));
      reset_tab_cycle();
      preview_completion_hint(hwnd);
      restore_input_caret();
    }
    return 0;
  }

  if (msg == WM_KEYDOWN && wparam == VK_DOWN) {
    if (!command_history.empty() && history_index < command_history.size()) {
      ++history_index;
      if (history_index == command_history.size()) {
        SetWindowTextA(hwnd, history_draft.c_str());
        SendMessageA(hwnd, EM_SETSEL, history_draft.size(),
                     static_cast<LPARAM>(history_draft.size()));
      } else {
        const std::string &entry = command_history[history_index];
        SetWindowTextA(hwnd, entry.c_str());
        SendMessageA(hwnd, EM_SETSEL, entry.size(),
                     static_cast<LPARAM>(entry.size()));
      }
      reset_tab_cycle();
      preview_completion_hint(hwnd);
      restore_input_caret();
    }
    return 0;
  }

  if (msg == WM_KEYDOWN && wparam == VK_RETURN) {
    const std::string entry = get_window_text_safe(hwnd);
    if (!entry.empty() &&
        (command_history.empty() || command_history.back() != entry)) {
      command_history.push_back(entry);
    }
    history_index = command_history.size();
    history_draft.clear();
  }

  const LRESULT result = utils::hook::invoke<LRESULT>(
      game::select(0x1422B9AF0, 0x1405976E0), hwnd, msg, wparam, lparam);

  if (msg == WM_SETFOCUS) {
    restore_input_caret();
    return result;
  }

  if (msg == WM_CHAR || msg == WM_KEYDOWN || msg == WM_PASTE) {
    if (msg == WM_KEYDOWN &&
        (wparam == VK_RETURN || wparam == VK_ESCAPE || wparam == VK_UP ||
         wparam == VK_DOWN || wparam == VK_LEFT || wparam == VK_RIGHT)) {
      restore_input_caret();
      return result;
    }
    preview_completion_hint(hwnd);
    restore_input_caret();
  }

  return result;
}

utils::hook::detour sys_show_console_hook;
std::atomic_bool console_shown_once{false};

void sys_show_console_stub() {
  if (!console_shown_once.exchange(true)) {
    sys_show_console_hook.invoke<void>();
    if (hide_external_console() && *game::s_wcd::hWnd) {
      ShowWindow(*game::s_wcd::hWnd, SW_HIDE);
    }
    reset_tab_cycle();
    update_completion_hint("");
    restore_input_caret();
    return;
  }

  if (hide_external_console()) {
    if (*game::s_wcd::hWnd) {
      ShowWindow(*game::s_wcd::hWnd, SW_HIDE);
    }
    return;
  }

  if (*game::s_wcd::hWnd) {
    ShowWindow(*game::s_wcd::hWnd, SW_SHOW);
    SetForegroundWindow(*game::s_wcd::hWnd);
    if (*game::s_wcd::hwndInputLine)
      SetFocus(*game::s_wcd::hwndInputLine);
    reset_tab_cycle();
    update_completion_hint("");
    restore_input_caret();
  }
}

utils::hook::detour cl_key_event_hook;

// The engine opens its console with this key
void cl_key_event_stub(const game::LocalClientNum_t local_client_num,
                       const int32_t key, const int32_t down,
                       const uint32_t time) {
  if (key == '`' || key == '~') {
    return;
  }
  cl_key_event_hook.invoke<void>(local_client_num, key, down, time);
}

// In case something other than that key opens it
void close_ingame_console() {
  constexpr int32_t KEYCATCH_CONSOLE = 1;
  for (game::cg::clientUIActive_t &active :
       game::cg::clientUIActives->actives) {
    active.keyCatchers &= ~KEYCATCH_CONSOLE;
  }
}

void block_ingame_console() {
  cl_key_event_hook.create(game::cl::CL_KeyEvent.get(), cl_key_event_stub);
  scheduler::loop(close_ingame_console, scheduler::pipeline::main);
}

void sys_create_console_stub(const HINSTANCE h_instance) {
  if (game::is_headless()) {
    return;
  }

  LoadLibraryA("Msftedit.dll");

  char text[CONSOLE_BUFFER_SIZE]{0};

  const char *class_name = "BOIII WinConsole";
  const char *window_name = game::is_server()
                                ? "BOIII V" SHORTVERSION " - Server"
                                : "BOIII V" SHORTVERSION " - Console";

  WNDCLASSA wnd_class{};
  wnd_class.style = 0;
  wnd_class.lpfnWndProc = con_wnd_proc;
  wnd_class.cbClsExtra = 0;
  wnd_class.cbWndExtra = 0;
  wnd_class.hInstance = h_instance;
  wnd_class.hIcon = LoadIconA(h_instance, reinterpret_cast<LPCSTR>(1));
  wnd_class.hCursor = LoadCursorA(nullptr, reinterpret_cast<LPCSTR>(0x7F00));
  wnd_class.hbrBackground = CreateSolidBrush(get_background_color());
  wnd_class.lpszMenuName = nullptr;
  wnd_class.lpszClassName = class_name;

  if (!RegisterClassA(&wnd_class)) {
    return;
  }

  RECT rect{};
  rect.left = 0;
  rect.right = 1200;
  rect.top = 0;
  rect.bottom = 720;
  constexpr DWORD window_style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
  AdjustWindowRect(&rect, window_style, FALSE);

  HDC dc = GetDC(GetDesktopWindow());
  const int32_t swidth = GetDeviceCaps(dc, 8);
  const int32_t sheight = GetDeviceCaps(dc, 10);
  ReleaseDC(GetDesktopWindow(), dc);

  const int32_t window_width =
      (std::min)(std::max(CONSOLE_MIN_WIDTH, swidth * 3 / 4), 1400);
  const int32_t window_height =
      (std::min)(std::max(CONSOLE_MIN_HEIGHT, sheight * 3 / 4), 900);
  const int32_t window_x = (swidth - window_width) / 2;
  const int32_t window_y = (sheight - window_height) / 2;

  utils::hook::set<int32_t>(game::s_wcd::windowWidth, window_width);
  utils::hook::set<int32_t>(game::s_wcd::windowHeight, window_height);

  utils::hook::set<HWND>(game::s_wcd::hWnd,
                         CreateWindowExA(0, class_name, window_name,
                                         window_style, window_x, window_y,
                                         window_width, window_height, nullptr,
                                         nullptr, h_instance, nullptr));

  if (!*game::s_wcd::hWnd) {
    return;
  }

  apply_modern_window_style(*game::s_wcd::hWnd);

  dc = GetDC(*game::s_wcd::hWnd);
  const int32_t n_height = MulDiv(10, GetDeviceCaps(dc, 90), 72);

  const std::wstring font_name = pick_console_font();
  utils::hook::set<HFONT>(
      game::s_wcd::hfBufferFont,
      CreateFontW(-n_height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                  CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN,
                  font_name.c_str()));

  ReleaseDC(*game::s_wcd::hWnd, dc);

  utils::hook::set<HWND>(
      game::s_wcd::hwndInputLine,
      CreateWindowExA(0, "edit", nullptr, 0x50800080u, CONSOLE_MARGIN, 500, 0,
                      CONSOLE_INPUT_HEIGHT, *game::s_wcd::hWnd,
                      reinterpret_cast<HMENU>(0x65), h_instance, nullptr));

  completion_hint_hwnd = CreateWindowExA(
      0, "EDIT", "",
      WS_CHILD | WS_BORDER | WS_CLIPSIBLINGS | ES_READONLY | ES_MULTILINE,
      CONSOLE_MARGIN, 0, 0, COMPLETION_HINT_HEIGHT, *game::s_wcd::hWnd,
      reinterpret_cast<HMENU>(COMPLETION_HINT_CONTROL_ID), h_instance, nullptr);
  if (completion_hint_hwnd) {
    SendMessageA(completion_hint_hwnd, WM_SETFONT,
                 reinterpret_cast<WPARAM>(*game::s_wcd::hfBufferFont), 0);
    SendMessageA(completion_hint_hwnd, EM_SETBKGNDCOLOR, 0,
                 get_hint_background_color());
    SetWindowTextA(completion_hint_hwnd, "");
    ShowWindow(completion_hint_hwnd, SW_HIDE);
  }
  utils::hook::set<HWND>(
      game::s_wcd::hwndBuffer,
      CreateWindowExW(
          0, L"RICHEDIT50W", nullptr,
          WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPSIBLINGS | ES_MULTILINE |
              ES_AUTOVSCROLL | ES_READONLY | ES_NOHIDESEL,
          CONSOLE_MARGIN, CONSOLE_HEADER_HEIGHT, 0, 0, *game::s_wcd::hWnd,
          reinterpret_cast<HMENU>(0x64), h_instance, nullptr));
  SendMessageA(*game::s_wcd::hwndBuffer, WM_SETFONT,
               reinterpret_cast<WPARAM>(*game::s_wcd::hfBufferFont), 0);
  SendMessageA(*game::s_wcd::hwndBuffer, EM_SETBKGNDCOLOR, 0,
               get_background_color());
  SendMessageA(*game::s_wcd::hwndBuffer, EM_SETLIMITTEXT, 0, 0);
  SendMessageW(*game::s_wcd::hwndBuffer, EM_EXLIMITTEXT, 0,
               game::full_logs() ? 0x7FFFFFFF
                                 : static_cast<LPARAM>(MAX_CONSOLE_CHARS * 2));
  SendMessageW(*game::s_wcd::hwndBuffer, EM_SETUNDOLIMIT, 0, 0);
  SendMessageW(*game::s_wcd::hwndBuffer, EM_SETEVENTMASK, 0, 0);
  SendMessageW(*game::s_wcd::hwndBuffer, EM_AUTOURLDETECT, FALSE, 0);

  utils::hook::set<WNDPROC>(
      game::s_wcd::SysInputLineWndProc,
      reinterpret_cast<WNDPROC>(
          SetWindowLongPtrA(*game::s_wcd::hwndInputLine, -4,
                            reinterpret_cast<LONG_PTR>(input_line_wnd_proc))));
  SendMessageA(*game::s_wcd::hwndInputLine, WM_SETFONT,
               reinterpret_cast<WPARAM>(*game::s_wcd::hfBufferFont), 0);
  if (!accepts_commands()) {
    SetWindowTextA(
        *game::s_wcd::hwndInputLine,
        "Read-only. Turn on \"Developer console\" in the launcher to "
        "type commands.");
    EnableWindow(*game::s_wcd::hwndInputLine, FALSE);
  }

  SetFocus(*game::s_wcd::hwndInputLine);
  restore_input_caret();
  game::con::Con_GetTextCopy(
      text, std::min<int32_t>(0x4000, static_cast<int32_t>(sizeof(text))));
  append_text_with_severity(*game::s_wcd::hwndBuffer, text);
  resize_console_controls(*game::s_wcd::hWnd);
}
} // namespace

void print(const std::string &message) { queue_message(message.c_str()); }

bool is_ready() {
  return started.load(std::memory_order_seq_cst) && !terminate_runner;
}

void set_title(const std::string &title) {
  if (game::is_headless()) {
    SetConsoleTitleA(title.data());
  } else {
    pending_title.access([&title](std::string &pending) { pending = title; });
    PostMessageA(*game::s_wcd::hWnd, WM_SET_CONSOLE_TITLE, 0, 0);
  }
}

namespace lua {
using namespace game::lua;
using namespace game::lua::hks;

void print(const std::string_view &msg) {
#ifndef NDEBUG
  game::trace("[Lua][Console] {}", msg);
#endif
  game::com::Com_Printf(game::consoleChannel_e::CHANNEL_DONT_FILTER,
                        game::consoleLabel_e::DEFAULT, "^7%s\n", msg.data());
}

void print_info(const std::string_view &msg) {
#ifndef NDEBUG
  game::trace("[Lua][Console][Info] {}", msg);
#endif
  game::com::Com_Printf(game::consoleChannel_e::CHANNEL_DONT_FILTER,
                        game::consoleLabel_e::DEFAULT, "^4%s^7\n", msg.data());
}

void print_error(const std::string_view &msg) {
#ifndef NDEBUG
  game::trace("[Lua][Console][Error] {}", msg);
#endif

  game::com::Com_Printf(game::consoleChannel_e::CHANNEL_DONT_FILTER,
                        game::consoleLabel_e::DEFAULT, "^1Error: %s^7\n",
                        msg.data());
}

void print_warning(const std::string_view &msg) {
#ifndef NDEBUG
  game::trace("[Lua][Console][Warn] {}", msg);
#endif
  game::com::Com_Printf(game::consoleChannel_e::CHANNEL_DONT_FILTER,
                        game::consoleLabel_e::DEFAULT, "^3%s^7\n", msg.data());
}

std::string concat_string_args(lua_State *s, hksInt32 firstIndex = 1) {
  std::string text;
  for (hksInt32 i = firstIndex; i <= lua_gettop(s); ++i) {
    text += lua_tostring(s, i);
  }
  return text;
}

luaReturnCount_e print(lua_State *s) {

  print(concat_string_args(s));
  lua_pushboolean(s, htrue);
  return luaReturnCount_e::ONE;
}

luaReturnCount_e print_info(lua_State *s) {
  print_info(concat_string_args(s));
  lua_pushboolean(s, htrue);
  return luaReturnCount_e::ONE;
}

luaReturnCount_e print_file(lua_State *s) {
  if (lua_gettop(s) > 1 && lua_isstring(s, 1)) {
    std::string msg =
        std::format("[Lua][Console][File][{}] ", lua_tostring(s, 1));
    msg += concat_string_args(s, 2);
    print_info(msg);
  }
  lua_pushboolean(s, htrue);
  return luaReturnCount_e::ONE;
}

luaReturnCount_e print_error(lua_State *s) {
  print_error(concat_string_args(s));
  lua_pushboolean(s, htrue);
  return luaReturnCount_e::ONE;
}

luaReturnCount_e print_warning(lua_State *s) {
  print_warning(concat_string_args(s));
  lua_pushboolean(s, htrue);
  return luaReturnCount_e::ONE;
}

luaReturnCount_e show_external_console(lua_State *s) {
  // Without our own window (-nologs, Wine) this would open the game's, which
  // takes commands
  if (accepts_commands() || is_ready()) {
    game::sys::Sys_ShowConsole();
  }
  lua_pushboolean(s, htrue);
  return luaReturnCount_e::ONE;
}

void register_lua_libs() {
  static constexpr const luaL_Reg ConsoleLibrary[] = {
      lua_state::luaL_LoggedReg<"Console", "Print", print>(),
      lua_state::luaL_LoggedReg<"Console", "PrintFile", print_file>(),
      lua_state::luaL_LoggedReg<"Console", "PrintInfo", print_info>(),
      lua_state::luaL_LoggedReg<"Console", "PrintError", print_error>(),
      lua_state::luaL_LoggedReg<"Console", "PrintWarning", print_warning>(),
      lua_state::luaL_LoggedReg<"Console", "ShowExternalConsole",
                                show_external_console>(),
      {nullptr, nullptr},
  };
  lua_state::register_library("Console", ConsoleLibrary);
}

} // namespace lua

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("console");

  component() {
    SetConsoleTitleA("BOIII Free Audited V" SHORTVERSION);

    if (game::is_headless()) {
      if (!AttachConsole(ATTACH_PARENT_PROCESS)) {
        AllocConsole();
        AttachConsole(GetCurrentProcessId());
      }

      SetConsoleTitleA("BOIII Free Audited V" SHORTVERSION);
      ShowWindow(GetConsoleWindow(),
                 hide_external_console() ? SW_HIDE : SW_SHOW);

      FILE *fp;
      freopen_s(&fp, "CONIN$", "r", stdin);
      freopen_s(&fp, "CONOUT$", "w", stdout);
      freopen_s(&fp, "CONOUT$", "w", stderr);
    }
  }

  void post_unpack() override {
    lua::register_lua_libs();

    // Playlist parsing prints "Invalid line in playlist" on channel 8, which
    // skips our print hook. The lines are needed, so only drop the prints
    using game::playlist::Playlist_ParsePlaylists;
    if (game::is_server()) {
      utils::hook::nop(Playlist_ParsePlaylists.offset(0x23D4), 5);
    } else {
      utils::hook::nop(Playlist_ParsePlaylists.offset(0x1D59), 5);
      utils::hook::nop(Playlist_ParsePlaylists.offset(0x2209), 5);
    }

    if (!accepts_commands()) {
      block_ingame_console();
    }

    if (utils::flags::has_flag("nologs")) {
      return;
    }

    if (game::is_client() && accepts_commands()) {
      // `Con_ToggleConsole`: skip block executed if `UGC_ActiveMod_Loaded`
      // returns `true`
      utils::hook::set<uint8_t>(game::select(0x14133D31E, 0x0),
                                0xEB); // Always enable ingame console
      utils::hook::jump(game::select(0x141344E64, 0x0),
                        game::select(0x141344E4E, 0x0));
    }

    if (utils::nt::is_wine() && !accepts_commands()) {
      return;
    }

    utils::hook::jump(printf, print_stub);

    utils::hook::jump(game::select(0x1422B9AC0, 0x1405976B0), queue_message);
    utils::hook::nop(game::select(0x1422B9ADA, 0x1405976CA),
                     2); // Print from every thread

    terminate_runner = false;
    load_dvar_list();

    this->message_runner_ =
        utils::thread::create_named_thread("Console IO", [] {
          std::string output;
          while (!terminate_runner) {
            {
              std::unique_lock lock(pending_output_mutex);
              pending_output_cv.wait_for(lock, 100ms, [] {
                return !pending_output.empty() || terminate_runner;
              });
              if (pending_output.empty()) {
                continue;
              }
            }

            if (game::is_headless()) {
              take_pending_output(output);
              fputs(output.c_str(), stdout);
            } else if (!*game::s_wcd::hWnd) {
              take_pending_output(output);
            } else if (!output_post_pending.exchange(true) &&
                       !PostMessageA(*game::s_wcd::hWnd, WM_APPEND_CONSOLE_TEXT,
                                     0, 0)) {
              output_post_pending = false;
            }

            std::this_thread::sleep_for(16ms);
          }
        });

    this->console_runner_ =
        utils::thread::create_named_thread("Console Window", [] {
          {
            static utils::hook::detour sys_create_console_hook;
            sys_create_console_hook.create(game::sys::Sys_CreateConsole,
                                           sys_create_console_stub);

            sys_show_console_hook.create(game::sys::Sys_ShowConsole,
                                         sys_show_console_stub);

            game::sys::Sys_ShowConsole();
            started.store(true, std::memory_order_seq_cst);
          }

          MSG msg{};
          while (!terminate_runner) {
            if (PeekMessageW(&msg, nullptr, NULL, NULL, PM_REMOVE)) {
              TranslateMessage(&msg);
              DispatchMessageW(&msg);
            } else {
              std::this_thread::sleep_for(5ms);
            }
          }
        });

    while (!started.load(std::memory_order_seq_cst)) {
      std::this_thread::sleep_for(10ms);
    }

#ifndef NDEBUG
    scheduler::once(
        []() {
          const utils::nt::library game_module{};
          printf("Entry Point: 0x%llX\n",
                 reinterpret_cast<uint64_t>(game_module.get_entry_point()));
        },
        scheduler::pipeline::main);
#endif
  }

  void pre_destroy() override {
    terminate_runner = true;
    pending_output_cv.notify_all();

    if (this->message_runner_.joinable()) {
      this->message_runner_.join();
    }

    if (this->console_runner_.joinable()) {
      this->console_runner_.join();
    }
  }

private:
  std::thread console_runner_{};
  std::thread message_runner_{};
};
} // namespace console

REGISTER_COMPONENT(console::component)

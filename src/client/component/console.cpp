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
#include "../release_version.hpp"

#include <utils/concurrency.hpp>
#include <utils/flags.hpp>
#include <utils/hook.hpp>
#include <utils/image.hpp>
#include <utils/thread.hpp>

#include "scheduler.hpp"

#include <utils/io.hpp>
#include <utils/nt.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <dwmapi.h>
#include <filesystem>
#include <regex>
#include <richedit.h>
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
constexpr int32_t COMPLETION_HINT_MAX_HEIGHT = 8 + (14 * 11);

namespace console {
namespace {
game::EngineDependentDvarMut streamer_mode;
}

std::string hide_addresses(const std::string &text) {
  static const std::regex address(R"(\b(\d{1,3}\.){3}\d{1,3}(:\d+)?\b)");
  return streamer_mode && streamer_mode.get_bool()
             ? std::regex_replace(text, address, "[hidden]")
             : text;
}

namespace {
std::atomic_bool started{false};
std::atomic_bool terminate_runner{false};
utils::concurrency::container<
    std::function<void(const std::string_view &message)>>
    interceptor{};
std::atomic_bool interceptor_set{false};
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

std::vector<std::string> command_history{};
size_t history_index{0};
std::string history_draft{};

constexpr UINT WM_APPEND_CONSOLE_TEXT = WM_APP + 0x1337;
constexpr UINT WM_SET_CONSOLE_TITLE = WM_APP + 0x1338;
constexpr size_t MAX_CONSOLE_CHARS = 1'000'000;
constexpr size_t MAX_CONSOLE_LINES = 20'000;
constexpr int32_t COMPLETION_HINT_CONTROL_ID = 0x66;

void reset_tab_cycle() {
  tab_cycle_matches.clear();
  tab_cycle_partial.clear();
  tab_cycle_index = 0;
}

int compare_dvar_names_ci(const std::string &a, const std::string &b) {
  const size_t min_len = std::min(a.size(), b.size());
  const int32_t cmp =
      min_len == 0 ? 0 : _strnicmp(a.c_str(), b.c_str(), min_len);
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

size_t bracket_prefix_length(const std::string_view line) {
  size_t end = 0;
  size_t pos = 0;
  while (pos < line.size()) {
    while (pos < line.size() && line[pos] == ' ') {
      ++pos;
    }
    if (pos >= line.size() || line[pos] != '[') {
      break;
    }
    const size_t close = line.find(']', pos);
    if (close == std::string_view::npos || close - pos > 40 ||
        line.substr(pos, close - pos).contains('\n')) {
      break;
    }
    pos = close + 1;
    end = pos;
  }
  while (end > 0 && end < line.size() && line[end] == ' ') {
    ++end;
  }
  return end;
}

std::optional<COLORREF> tag_severity_color(const std::string_view tag) {
  const std::string lowered = to_lower_copy(tag);
  if (lowered.contains("error") || lowered.contains("fatal") ||
      lowered.contains("fail")) {
    return ERROR_COLOR;
  }
  if (lowered.contains("warn")) {
    return WARNING_COLOR;
  }
  return std::nullopt;
}

COLORREF get_line_base_color(const std::string_view line) {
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
      return lowered.contains(keyword);
    });
  };

  if (contains_any(ERROR_KEYWORDS)) {
    return ERROR_COLOR;
  }
  if (contains_any(WARNING_KEYWORDS)) {
    return WARNING_COLOR;
  }
  if (contains_any(INFO_KEYWORDS)) {
    return INFO_COLOR;
  }
  return DEFAULT_CONSOLE_COLOR;
}

void append_colored_text(const HWND richedit, const char *text, size_t len,
                         COLORREF color) {
  if (richedit != nullptr && text != nullptr && len != 0) {
    const int32_t wlen = MultiByteToWideChar(
        CP_UTF8, 0, text, static_cast<int32_t>(len), nullptr, 0);
    if (wlen > 0) {
      // Reused across calls instead of a fresh vector every time. This function
      // only ever runs on the console UI thread (con_wnd_proc's thread), so a
      // plain static is safe without extra locking. Capacity grows to the
      // largest batch seen and is then reused indefinitely, avoiding a
      // heap alloc/free cycle on every color run under sustained print load.
      static std::vector<wchar_t> wbuf;
      wbuf.resize(static_cast<size_t>(wlen) + 1);
      MultiByteToWideChar(CP_UTF8, 0, text, static_cast<int32_t>(len),
                          wbuf.data(), wlen);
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
  }
}

// RichEdit caches a wrap rectangle. Minimize or deleting from the start of
// the document can leave it stuck at a tiny width.
void refresh_richedit_layout(const HWND richedit) {
  if (richedit != nullptr && IsWindow(richedit) != 0) {
    RECT rc{};
    GetClientRect(richedit, &rc);
    if ((rc.right - rc.left) > 1 && (rc.bottom - rc.top) > 1) {
      SendMessageW(richedit, EM_SETRECT, 0, reinterpret_cast<LPARAM>(&rc));
    }
  }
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
  if (!game::full_logs() && (tracked_lines > MAX_CONSOLE_LINES * limit_scale ||
                             tracked_chars > MAX_CONSOLE_CHARS * limit_scale)) {
    const LONG line_count =
        static_cast<LONG>(SendMessageW(richedit, EM_GETLINECOUNT, 0, 0));
    const LONG text_len =
        static_cast<LONG>(SendMessageW(richedit, WM_GETTEXTLENGTH, 0, 0));
    tracked_lines = static_cast<size_t>(line_count);
    tracked_chars = static_cast<size_t>(text_len);

    const bool too_many_lines =
        std::cmp_greater(line_count, MAX_CONSOLE_LINES * limit_scale);
    const bool too_many_chars =
        std::cmp_greater(text_len, MAX_CONSOLE_CHARS * limit_scale);

    if (too_many_lines || too_many_chars) {
      LONG cut_at = 0;

      if (too_many_lines) {
        const LONG target_line =
            line_count - static_cast<LONG>(MAX_CONSOLE_LINES / 2);
        cut_at = std::max(cut_at, static_cast<LONG>(SendMessageW(
                                      richedit, EM_LINEINDEX, target_line, 0)));
      }

      if (too_many_chars) {
        const LONG char_cut =
            text_len - static_cast<LONG>(MAX_CONSOLE_CHARS / 2);
        cut_at = std::max(cut_at, line_start_from_char(richedit, char_cut));
      }

      if (cut_at > 0 && cut_at < text_len) {
        CHARRANGE cr;
        cr.cpMin = 0;
        cr.cpMax = cut_at;
        SendMessageW(richedit, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&cr));
        SendMessageW(richedit, EM_REPLACESEL, FALSE,
                     reinterpret_cast<LPARAM>(L""));

        tracked_lines =
            static_cast<size_t>(SendMessageW(richedit, EM_GETLINECOUNT, 0, 0));
        tracked_chars =
            static_cast<size_t>(SendMessageW(richedit, WM_GETTEXTLENGTH, 0, 0));

        refresh_richedit_layout(richedit);
        return cut_at;
      }
    }
  }

  return 0;
}

struct run_accumulator {
  HWND richedit;
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-const-or-ref-data-members)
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
      const COLORREF cod_color =
          get_cod_color(static_cast<ColorCode>(line[i + 1]));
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

void append_line_with_prefix(run_accumulator &acc,
                             const std::string_view line) {
  const size_t prefix = bracket_prefix_length(line);
  std::optional<COLORREF> severity;
  size_t pos = 0;
  while (pos < prefix) {
    const size_t open = line.find('[', pos);
    if (open == std::string_view::npos || open >= prefix) {
      acc.add(line.substr(pos, prefix - pos), INFO_COLOR);
      break;
    }
    const size_t close = line.find(']', open);
    acc.add(line.substr(pos, open - pos), INFO_COLOR);
    const std::string_view tag = line.substr(open, close - open + 1);
    const std::string_view inner = tag.substr(1, tag.size() - 2);
    COLORREF color = BRACKET_TAG_COLOR;
    if (inner.find_first_not_of(" 0123456789:.") == std::string_view::npos) {
      color = INFO_COLOR;
    } else if (const std::optional<COLORREF> tag_color =
                   tag_severity_color(inner)) {
      color = *tag_color;
      if (!severity || color == ERROR_COLOR) {
        severity = color;
      }
    }
    acc.add(tag, color);
    pos = close + 1;
  }

  const std::string_view body = line.substr(prefix);
  append_line_colored(acc, body, severity.value_or(get_line_base_color(body)));
}

void append_text_with_severity(const HWND richedit,
                               const std::string &raw_text) {
  if (richedit != nullptr && !raw_text.empty()) {
    const std::string text = console::hide_addresses(raw_text);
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
    SendMessageW(richedit, EM_EXGETSEL, 0,
                 reinterpret_cast<LPARAM>(&selection));
    POINT scroll_pos{};
    SendMessageW(richedit, EM_GETSCROLLPOS, 0,
                 reinterpret_cast<LPARAM>(&scroll_pos));

    SendMessageW(richedit, WM_SETREDRAW, FALSE, 0);

    tracked_lines += static_cast<size_t>(std::ranges::count(text, '\n'));
    tracked_chars += text.size();
    const LONG removed = trim_console_buffer(richedit, was_at_bottom ? 1 : 2);
    selection.cpMin = std::max(0L, selection.cpMin - removed);
    selection.cpMax = std::max(0L, selection.cpMax - removed);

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

      append_line_with_prefix(acc, line_view);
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
}

std::string get_window_text_safe(const HWND hwnd) {
  if (hwnd != nullptr) {
    const int32_t len = GetWindowTextLengthA(hwnd);
    if (len > 0) {
      std::string text(static_cast<size_t>(len), '\0');
      GetWindowTextA(hwnd, text.data(), len + 1);
      text.resize(static_cast<size_t>(len));
      return text;
    }
  }

  return {};
}

void restore_input_caret() {
  if (*game::s_wcd::hwndInputLine == nullptr ||
      IsWindow(*game::s_wcd::hwndInputLine) == 0) {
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
  if (completion_hint_hwnd != nullptr &&
      *game::s_wcd::hwndInputLine != nullptr && *game::s_wcd::hWnd != nullptr) {
    const int32_t popup_height =
        std::min(popup_height_requested, COMPLETION_HINT_MAX_HEIGHT);

    RECT console_rect{};
    GetClientRect(*game::s_wcd::hWnd, &console_rect);
    const int32_t client_width = std::max(
        0, static_cast<int32_t>(console_rect.right - console_rect.left));
    const int32_t client_height = std::max(
        0, static_cast<int32_t>(console_rect.bottom - console_rect.top));
    const int32_t input_y =
        client_height - CONSOLE_INPUT_HEIGHT - CONSOLE_MARGIN;
    const int32_t hint_y = std::max(CONSOLE_MARGIN, input_y - popup_height - 4);
    const int32_t popup_width =
        std::max(320, client_width - (CONSOLE_MARGIN * 2));

    SetWindowPos(completion_hint_hwnd, HWND_TOP, CONSOLE_MARGIN, hint_y,
                 popup_width, popup_height, SWP_SHOWWINDOW | SWP_NOACTIVATE);
    InvalidateRect(completion_hint_hwnd, nullptr, TRUE);
  }
}

void update_completion_hint(const std::string &text) {
  if (completion_hint_hwnd != nullptr) {
    if (text.empty()) {
      SetWindowTextA(completion_hint_hwnd, "");
      ShowWindow(completion_hint_hwnd, SW_HIDE);
    } else {
      const std::string formatted = format_hint_text(text);
      SetWindowTextA(completion_hint_hwnd, formatted.c_str());

      const size_t line_count = 1 + std::ranges::count(formatted, '\n');
      const int32_t popup_height = std::max(
          COMPLETION_HINT_HEIGHT, static_cast<int32_t>((line_count * 14) + 8));
      reposition_completion_hint(popup_height);
      ShowWindow(completion_hint_hwnd, SW_SHOW);
      InvalidateRect(completion_hint_hwnd, nullptr, TRUE);
    }
  }
}

void collect_registered_commands(std::vector<std::string> &out) {
  const game::cmd::cmd_function_s *current_function = *game::cmd::cmd_functions;
  while (current_function != nullptr) {
    if (current_function->name != nullptr &&
        current_function->name[0] != NULL) {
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
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
          line.pop_back();
        }
        if (!line.empty() && seen.insert(line).second) {
          loaded.push_back(line);
        }
      }
    }

    collect_registered_commands(loaded);

    if (!loaded.empty()) {
      std::ranges::sort(loaded, dvar_name_less);
      loaded.erase(
          std::ranges::unique(loaded,
                              [](const std::string &a, const std::string &b) {
                                return _stricmp(a.c_str(), b.c_str()) == 0;
                              })
              .begin(),
          loaded.end());
      {
        std::scoped_lock lock(dvar_list_mutex);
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

  const std::vector<std::string> custom_dvars =
      game::get_registered_dvar_names();
  std::vector<std::string> custom_commands =
      command::get_registered_command_names();

  std::vector<std::string> merged;
  {
    std::scoped_lock lock(dvar_list_mutex);
    merged = dvar_name_list;
  }

  merged.reserve(merged.size() + custom_dvars.size() + custom_commands.size());
  for (const std::string &name : custom_dvars) {
    merged.push_back(name);
  }
  for (std::string &name : custom_commands) {
    merged.push_back(std::move(name));
  }

  std::ranges::sort(merged, dvar_name_less);
  merged.erase(
      std::ranges::unique(merged,
                          [](const std::string &a, const std::string &b) {
                            return _stricmp(a.c_str(), b.c_str()) == 0;
                          })
          .begin(),
      merged.end());

  {
    std::scoped_lock lock(dvar_list_mutex);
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
    std::scoped_lock lock(dvar_list_mutex);
    snapshot = dvar_name_list;
  }

  if (snapshot.empty()) {
    return false;
  }

  constexpr size_t MAX_MATCHES = 50;
  matches.clear();

  std::vector<std::string> command_names;
  collect_registered_commands(command_names);
  std::unordered_set<std::string> commands;
  for (const std::string &name : command_names) {
    commands.insert(to_lower_copy(name));
  }

  std::vector<std::string>::iterator begin_it = std::ranges::lower_bound(
      snapshot, partial, [](const std::string &s, const std::string &p) {
        return compare_dvar_names_ci(s, p) < 0;
      });

  std::vector<std::string>::iterator end_it = begin_it;
  while (end_it != snapshot.end() && starts_with_ci(*end_it, partial)) {
    ++end_it;
  }

  std::unordered_set<std::string> added_ci;
  for (std::vector<std::string>::iterator it = begin_it;
       it != end_it && matches.size() < MAX_MATCHES; ++it) {
    if (!is_registered_name(*it, commands)) {
      continue;
    }
    matches.push_back(*it);
    added_ci.insert(to_lower_copy(*it));
  }

  if (matches.size() < MAX_MATCHES) {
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

    std::ranges::sort(substring_hits,
                      [](substring_hit_t &a, substring_hit_t &b) {
                        if (a.first != b.first) {
                          return a.first < b.first;
                        }
                        return dvar_name_less(*a.second, *b.second);
                      });

    for (const substring_hit_t &hit : substring_hits) {
      if (matches.size() >= MAX_MATCHES) {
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

  if (dvar_list_loaded && completion_hint_hwnd != nullptr) {
    const std::string current = get_window_text_safe(input_hwnd);
    if (current.find_first_not_of(" \t") == std::string::npos) {
      reset_tab_cycle();
      update_completion_hint("");
    } else {
      std::string prefix;
      std::string partial;
      std::vector<std::string> matches;
      if (collect_dvar_matches(current, matches, prefix, partial)) {

        if (partial != tab_cycle_partial) {
          reset_tab_cycle();
        }

        const std::string hint = build_match_hint(partial, matches);
        update_completion_hint(hint);
      } else {
        reset_tab_cycle();
        update_completion_hint("");
      }
    }
  } else {
    update_completion_hint("");
  }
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
      !std::ranges::equal(matches, tab_cycle_matches,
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
      std::ranges::all_of(matches, [&](const std::string &m) {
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

constexpr uint64_t MAX_REPEATED_LINES = 5;
std::mutex repeat_mutex;
std::string last_queued_message;
uint64_t repeated_message_count = 0;

void queue_message(const char *message) {
  if (message != nullptr && message[0] != NULL) {
    std::string repeat_summary;
    if (std::string_view(message).find_first_not_of(" \t\r\n") !=
        std::string_view::npos) {
      std::scoped_lock lock(repeat_mutex);
      if (last_queued_message == message) {
        if (++repeated_message_count > MAX_REPEATED_LINES) {
          return;
        }
      } else {
        if (repeated_message_count > MAX_REPEATED_LINES) {
          repeat_summary = std::format(
              "^3The line above repeated {} more times and was hidden.\n",
              repeated_message_count - MAX_REPEATED_LINES);
        }
        last_queued_message = message;
        repeated_message_count = 0;
      }
    }

    if (interceptor_set.load(std::memory_order_acquire)) {
      const std::string msg(message);
      interceptor.access(
          [&msg](
              const std::function<void(const std::string_view &)> &callback) {
            if (callback) {
              callback(msg);
            }
          });
    }

    {
      std::scoped_lock lock(pending_output_mutex);
      pending_output.append(repeat_summary);
      pending_output.append(message);
    }
    pending_output_cv.notify_one();
  }
}

void take_pending_output(std::string &out) {
  out.clear();
  std::scoped_lock lock(pending_output_mutex);
  out.swap(pending_output);
}

constexpr size_t MAX_PRINT_LEN = 1 << 20;
// Specifically used to hook existing usage of `printf`; a C-style variadic
// function is required here.
// NOLINTNEXTLINE(modernize-avoid-variadic-functions)
void printf_alloutputs(const char *fmt, ...) {
  va_list ap = nullptr;
  va_start(ap, fmt);

  va_list ap_copy = nullptr;
  va_copy(ap_copy, ap);
  const int32_t needed = _vscprintf(fmt, ap_copy);
  va_end(ap_copy);

  if (needed > 0) {
    const size_t len = std::min(static_cast<size_t>(needed), MAX_PRINT_LEN);
    std::string buffer(len + 1, '\0');
    vsnprintf_s(buffer.data(), buffer.size(), _TRUNCATE, fmt, ap);
    buffer.resize(len);
    print_stdout(buffer);
  }

  va_end(ap);
}

INT_PTR get_gray_brush() {
  static utils::image::object b(CreateSolidBrush(BACKGROUND_COLOR));
  return reinterpret_cast<INT_PTR>(b.get());
}

INT_PTR get_hint_brush() {
  static utils::image::object b(CreateSolidBrush(HINT_BACKGROUND_COLOR));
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

std::wstring_view pick_console_font() {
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
  if (hwnd != nullptr) {
    BOOL dark_mode = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark_mode,
                          sizeof(dark_mode));

    DWORD corner_preference = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE,
                          &corner_preference, sizeof(corner_preference));
  }
}

void force_exit_after(const DWORD grace_ms) {
  std::thread([grace_ms] {
    std::this_thread::sleep_for(std::chrono::milliseconds(grace_ms));
    TerminateProcess(GetCurrentProcess(), 1);
  }).detach();
}

void resize_console_controls(const HWND hwnd) {
  if (hwnd != nullptr && *game::s_wcd::hwndBuffer != nullptr &&
      *game::s_wcd::hwndInputLine != nullptr && IsIconic(hwnd) == 0) {
    RECT rect{};
    GetClientRect(hwnd, &rect);

    constexpr int32_t MARGIN = CONSOLE_MARGIN;
    constexpr int32_t INPUT_HEIGHT = CONSOLE_INPUT_HEIGHT;
    const int32_t client_width = std::max(
        0, static_cast<int32_t>((rect.right - rect.left) - (MARGIN * 2)));
    const int32_t client_height =
        std::max(0, static_cast<int32_t>((rect.bottom - rect.top)));

    if (client_width > 0 && client_height > 0) {
      int32_t logo_width = 0;
      int32_t logo_height = 0;
      HBITMAP logo_bmp = nullptr;
      if (*game::s_wcd::codLogo != nullptr) {
        logo_bmp = reinterpret_cast<HBITMAP>(
            SendMessageA(*game::s_wcd::codLogo, STM_GETIMAGE, IMAGE_BITMAP, 0));
        BITMAP bm{};
        if (logo_bmp != nullptr &&
            GetObjectA(logo_bmp, sizeof(bm), &bm) == sizeof(bm)) {
          logo_width = bm.bmWidth;
          logo_height = bm.bmHeight;
        }
      }

      const int32_t top_offset =
          std::max(CONSOLE_HEADER_HEIGHT, logo_height + 12);

      const int32_t buffer_height =
          std::max(0, client_height - top_offset - INPUT_HEIGHT - (MARGIN * 2));
      const int32_t input_y = client_height - INPUT_HEIGHT - MARGIN;

      MoveWindow(*game::s_wcd::hwndBuffer, MARGIN, top_offset, client_width,
                 buffer_height, TRUE);
      MoveWindow(*game::s_wcd::hwndInputLine, MARGIN, input_y, client_width,
                 INPUT_HEIGHT, TRUE);
      refresh_richedit_layout(*game::s_wcd::hwndBuffer);

      if (completion_hint_hwnd != nullptr &&
          IsWindowVisible(completion_hint_hwnd) != 0) {
        char hint_text[2048]{};
        GetWindowTextA(completion_hint_hwnd, hint_text, sizeof(hint_text));
        const size_t line_count =
            hint_text[0] == '\0' ? 0 : 1 + std::ranges::count(hint_text, '\n');
        const int32_t popup_height = std::max(
            COMPLETION_HINT_HEIGHT,
            static_cast<int32_t>((std::max(line_count, size_t{4}) * 14) + 8));
        reposition_completion_hint(popup_height);
      }

      if (*game::s_wcd::codLogo != nullptr && logo_width > 0) {
        const int32_t x =
            std::max(MARGIN, MARGIN + ((client_width - logo_width) / 2));
        constexpr int32_t Y = 6;
        SetWindowPos(*game::s_wcd::codLogo, HWND_TOP, x, Y, logo_width,
                     logo_height, SWP_NOACTIVATE);
      }

      restore_input_caret();
    }
  }
}

LRESULT con_wnd_proc(const HWND hwnd, const UINT msg, const WPARAM wparam,
                     const LPARAM lparam) {
  switch (msg) {
  case WM_CTLCOLOREDIT:
  case WM_CTLCOLORSTATIC:
    if (reinterpret_cast<HWND>(lparam) == completion_hint_hwnd) {
      SetBkColor(reinterpret_cast<HDC>(wparam), HINT_BACKGROUND_COLOR);
      SetTextColor(reinterpret_cast<HDC>(wparam), RGB(96, 165, 250));
      return get_hint_brush();
    }
    SetBkColor(reinterpret_cast<HDC>(wparam), BACKGROUND_COLOR);
    SetTextColor(reinterpret_cast<HDC>(wparam), DEFAULT_CONSOLE_COLOR);
    return get_gray_brush();
  case WM_SIZE:
    if (wparam != SIZE_MINIMIZED) {
      resize_console_controls(hwnd);
    }
    return 0;
  case WM_VSCROLL:
  case WM_MOUSEWHEEL:

    if (completion_hint_hwnd != nullptr &&
        IsWindowVisible(completion_hint_hwnd) != 0) {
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

    if (completion_hint_hwnd != nullptr &&
        IsWindowVisible(completion_hint_hwnd) != 0) {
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
      scheduler::once(
          [] { game::cbuf::Cbuf_AddText(game::LOCAL_CLIENT_0, "quit\n"); },
          scheduler::pipeline::main);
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
    if (*game::s_wcd::hwndInputLine) {
      SetFocus(*game::s_wcd::hwndInputLine);
    }
    reset_tab_cycle();
    update_completion_hint("");
    restore_input_caret();
  }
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
  wnd_class.hbrBackground = CreateSolidBrush(BACKGROUND_COLOR);
  wnd_class.lpszMenuName = nullptr;
  wnd_class.lpszClassName = class_name;

  if (RegisterClassA(&wnd_class) != 0u) {
    RECT rect{};
    rect.left = 0;
    rect.right = 1200;
    rect.top = 0;
    rect.bottom = 720;
    constexpr DWORD WINDOW_STYLE = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    AdjustWindowRect(&rect, WINDOW_STYLE, FALSE);

    HDC dc = GetDC(GetDesktopWindow());
    const int32_t swidth = GetDeviceCaps(dc, 8);
    const int32_t sheight = GetDeviceCaps(dc, 10);
    ReleaseDC(GetDesktopWindow(), dc);

    const int32_t window_width =
        std::min(std::max(CONSOLE_MIN_WIDTH, swidth * 3 / 4), 1400);
    const int32_t window_height =
        std::min(std::max(CONSOLE_MIN_HEIGHT, sheight * 3 / 4), 900);
    const int32_t window_x = (swidth - window_width) / 2;
    const int32_t window_y = (sheight - window_height) / 2;

    utils::hook::set<int32_t>(game::s_wcd::windowWidth, window_width);
    utils::hook::set<int32_t>(game::s_wcd::windowHeight, window_height);

    utils::hook::set<HWND>(static_cast<void *>(game::s_wcd::hWnd.get()),
                           CreateWindowExA(0, class_name, window_name,
                                           WINDOW_STYLE, window_x, window_y,
                                           window_width, window_height, nullptr,
                                           nullptr, h_instance, nullptr));

    if (!*game::s_wcd::hWnd) {
      return;
    }

    apply_modern_window_style(*game::s_wcd::hWnd);

    dc = GetDC(*game::s_wcd::hWnd);
    const int32_t n_height = MulDiv(10, GetDeviceCaps(dc, 90), 72);

    const std::wstring_view font_name = pick_console_font();
    utils::hook::set<HFONT>(
        static_cast<void *>(game::s_wcd::hfBufferFont.get()),
        CreateFontW(-n_height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                    CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN,
                    font_name.data()));

    ReleaseDC(*game::s_wcd::hWnd, dc);

    utils::hook::set<HWND>(
        static_cast<void *>(game::s_wcd::hwndInputLine.get()),
        CreateWindowExA(0, "edit", nullptr, 0x50800080u, CONSOLE_MARGIN, 500, 0,
                        CONSOLE_INPUT_HEIGHT, *game::s_wcd::hWnd,
                        reinterpret_cast<HMENU>(0x65), h_instance, nullptr));

    completion_hint_hwnd = CreateWindowExA(
        0, "EDIT", "",
        WS_CHILD | WS_BORDER | WS_CLIPSIBLINGS | ES_READONLY | ES_MULTILINE,
        CONSOLE_MARGIN, 0, 0, COMPLETION_HINT_HEIGHT, *game::s_wcd::hWnd,
        reinterpret_cast<HMENU>(COMPLETION_HINT_CONTROL_ID), h_instance,
        nullptr);
    if (completion_hint_hwnd != nullptr) {
      SendMessageA(completion_hint_hwnd, WM_SETFONT,
                   reinterpret_cast<WPARAM>(*game::s_wcd::hfBufferFont), 0);
      SendMessageA(completion_hint_hwnd, EM_SETBKGNDCOLOR, 0,
                   HINT_BACKGROUND_COLOR);
      SetWindowTextA(completion_hint_hwnd, "");
      ShowWindow(completion_hint_hwnd, SW_HIDE);
    }
    utils::hook::set<HWND>(
        static_cast<void *>(game::s_wcd::hwndBuffer.get()),
        CreateWindowExW(
            0, L"RICHEDIT50W", nullptr,
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPSIBLINGS |
                ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | ES_NOHIDESEL,
            CONSOLE_MARGIN, CONSOLE_HEADER_HEIGHT, 0, 0, *game::s_wcd::hWnd,
            reinterpret_cast<HMENU>(0x64), h_instance, nullptr));
    SendMessageA(*game::s_wcd::hwndBuffer, WM_SETFONT,
                 reinterpret_cast<WPARAM>(*game::s_wcd::hfBufferFont), 0);
    SendMessageA(*game::s_wcd::hwndBuffer, EM_SETBKGNDCOLOR, 0,
                 BACKGROUND_COLOR);
    SendMessageA(*game::s_wcd::hwndBuffer, EM_SETLIMITTEXT, 0, 0);
    SendMessageW(*game::s_wcd::hwndBuffer, EM_EXLIMITTEXT, 0,
                 game::full_logs()
                     ? 0x7FFFFFFF
                     : static_cast<LPARAM>(MAX_CONSOLE_CHARS * 2));
    SendMessageW(*game::s_wcd::hwndBuffer, EM_SETUNDOLIMIT, 0, 0);
    SendMessageW(*game::s_wcd::hwndBuffer, EM_SETEVENTMASK, 0, 0);
    SendMessageW(*game::s_wcd::hwndBuffer, EM_AUTOURLDETECT, FALSE, 0);

    utils::hook::set<WNDPROC>(
        static_cast<void *>(game::s_wcd::SysInputLineWndProc.get()),
        reinterpret_cast<WNDPROC>(SetWindowLongPtrA(
            *game::s_wcd::hwndInputLine, -4,
            reinterpret_cast<LONG_PTR>(input_line_wnd_proc))));
    SendMessageA(*game::s_wcd::hwndInputLine, WM_SETFONT,
                 reinterpret_cast<WPARAM>(*game::s_wcd::hfBufferFont), 0);

    SetFocus(*game::s_wcd::hwndInputLine);
    restore_input_caret();
    game::con::Con_GetTextCopy(
        text, std::min<int32_t>(0x4000, static_cast<int32_t>(sizeof(text))));
    append_text_with_severity(*game::s_wcd::hwndBuffer, text);
    resize_console_controls(*game::s_wcd::hWnd);
  }
}
} // namespace

void print_stdout(const std::string_view &message) {
#ifndef NDEBUG
  OutputDebugStringA(message.data());
#endif

#ifndef NDEBUG
  game::trace("[Stdout] {}", message.data());
#endif

  if (started.load(std::memory_order_seq_cst) && !terminate_runner) {
    game::com::Com_Printf(game::consoleChannel_e::CHANNEL_DONT_FILTER,
                          game::consoleLabel_e::DEFAULT, "%s", message.data());
  }
}

void print_stderr(const std::string_view &message) {
#ifndef NDEBUG
  OutputDebugStringA(message.data());
#endif

#ifndef NDEBUG
  game::trace("[Stderr] {}", message.data());
#endif

  if (started.load(std::memory_order_seq_cst) && !terminate_runner) {
    game::com::Com_Printf(game::consoleChannel_e::CHANNEL_DONT_FILTER,
                          game::consoleLabel_e::SCRIPTERROR, "%s",
                          message.data());
  }
}

void print(const char *message) { queue_message(message); }

void set_interceptor(
    std::function<void(const std::string_view &message)> callback) {
  interceptor.access(
      [&callback](std::function<void(const std::string_view &)> &c) {
        c = std::move(callback);
        interceptor_set.store(static_cast<bool>(c), std::memory_order_release);
      });
}

void remove_interceptor() { set_interceptor({}); }

bool is_ready() {
  return started.load(std::memory_order_seq_cst) && !terminate_runner;
}

void set_title(const std::string_view &title) {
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
  game::sys::Sys_ShowConsole();
  lua_pushboolean(s, htrue);
  return luaReturnCount_e::ONE;
}

void register_lua_libs() {
  static constexpr const luaL_Reg CONSOLE_LIBRARY[] = {
      lua_state::luaL_LoggedReg<"Console", "Print", print>(),
      lua_state::luaL_LoggedReg<"Console", "PrintFile", print_file>(),
      lua_state::luaL_LoggedReg<"Console", "PrintInfo", print_info>(),
      lua_state::luaL_LoggedReg<"Console", "PrintError", print_error>(),
      lua_state::luaL_LoggedReg<"Console", "PrintWarning", print_warning>(),
      lua_state::luaL_LoggedReg<"Console", "ShowExternalConsole",
                                show_external_console>(),
      {.name = nullptr, .function = nullptr},
  };
  lua_state::register_library("Console", CONSOLE_LIBRARY);
}

} // namespace lua

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("console");

  component() {
    SetConsoleTitleA("EZZ BOIII V" SHORTVERSION);

    if (game::is_headless()) {
      if (AttachConsole(ATTACH_PARENT_PROCESS) == 0) {
        AllocConsole();
        AttachConsole(GetCurrentProcessId());
      }

      SetConsoleTitleA("EZZ BOIII V" SHORTVERSION);
      ShowWindow(GetConsoleWindow(),
                 hide_external_console() ? SW_HIDE : SW_SHOW);

      FILE *fp = nullptr;
      freopen_s(&fp, "CONIN$", "r", stdin);
      freopen_s(&fp, "CONOUT$", "w", stdout);
      freopen_s(&fp, "CONOUT$", "w", stderr);
    }
  }

  void post_unpack() override {
    lua::register_lua_libs();

    if (game::is_client()) {
      streamer_mode = game::register_dvar_bool(
          "cl_enableStreamerMode", false, game::dvarFlags_e::ARCHIVE,
          "Hide IP addresses in the console and popups");
    }

    // Playlist parsing prints "Invalid line in playlist" on channel 8, which
    // skips our print hook. The lines are needed, so only drop the prints
    using game::playlist::Playlist_ParsePlaylists;
    if (game::is_server()) {
      utils::hook::nop(Playlist_ParsePlaylists.offset(0x23D4), 5);
    } else {
      utils::hook::nop(Playlist_ParsePlaylists.offset(0x1D59), 5);
      utils::hook::nop(Playlist_ParsePlaylists.offset(0x2209), 5);
    }

    if (utils::flags::has_flag("nologs")) {
      return;
    }

    if (game::is_client()) {
      // `Con_ToggleConsole`: skip block executed if `UGC_ActiveMod_Loaded`
      // returns `true`
      utils::hook::set<uint8_t>(game::select(0x14133D31E, 0x0),
                                0xEB); // Always enable ingame console
      utils::hook::jump(game::select(0x141344E64, 0x0),
                        game::select(0x141344E4E, 0x0));

      if (utils::nt::is_wine() && !utils::flags::has_flag("console")) {
        return;
      }
    }

    utils::hook::jump(printf, printf_alloutputs);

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
  std::thread console_runner_;
  std::thread message_runner_;
};
} // namespace console

REGISTER_COMPONENT(console::component)

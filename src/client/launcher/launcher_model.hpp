#pragma once

// The launcher's logic without any Windows calls, so that
// tests/launcher_model_test.cpp can run it on any platform. Everything read
// from disk here is untrusted: map and mod authors choose names and titles.

#include <algorithm>
#include <array>
#include <bitset>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <rapidjson/document.h>

namespace launcher {
// Launch options

enum class option : uint8_t {
  windowed,
  borderless,
  nointro,
  nocinematics,
  noforestcinematic,
  ultrawide,
  nouiscripts,
  safe,
  nosteam,
  noconsole,
  fulllogs,
  console,
  cheats,
  keep_launcher,
  count,
};

using option_set = std::bitset<static_cast<size_t>(option::count)>;

struct option_info {
  option id;
  std::string_view name;
  std::string_view short_name;
};

// The only options the launcher passes on. Anything that isn't listed here
// can't be chosen, stored or loaded, so a changed settings file can't add one.
inline constexpr std::array<option_info, static_cast<size_t>(option::count)>
    LAUNCH_OPTIONS = {{
        {option::windowed, "windowed", {}},
        {option::borderless, "borderless", {}},
        {option::nointro, "nointro", {}},
        {option::nocinematics, "nocinematics", "nc"},
        {option::noforestcinematic, "noforestcinematic", {}},
        {option::ultrawide, "ultrawide", "uw"},
        {option::nouiscripts, "nouiscripts", {}},
        {option::safe, "safe", {}},
        {option::nosteam, "nosteam", {}},
        {option::noconsole, "noconsole", {}},
        {option::fulllogs, "fulllogs", {}},
        {option::console, "console", {}},
        {option::cheats, "cheats", "enable-cheats"},
        {option::keep_launcher, "keep-launcher", {}},
    }};

inline bool has_option(const option_set &options, const option id) {
  return options.test(static_cast<size_t>(id));
}

inline void set_option(option_set &options, const option id,
                       const bool enabled) {
  options.set(static_cast<size_t>(id), enabled);
}

inline std::optional<option> find_option(const std::string_view name) {
  for (const option_info &info : LAUNCH_OPTIONS) {
    if (name == info.name ||
        (!info.short_name.empty() && name == info.short_name)) {
      return info.id;
    }
  }
  return std::nullopt;
}

inline option_set parse_options(std::string_view text) {
  option_set result;
  while (!text.empty()) {
    const size_t end = std::min(text.find(' '), text.size());
    if (const std::optional<option> id = find_option(text.substr(0, end))) {
      set_option(result, *id, true);
    }
    text.remove_prefix(std::min(end + 1, text.size()));
  }

  // The game ignores -windowed when both are given
  if (has_option(result, option::borderless)) {
    set_option(result, option::windowed, false);
  }
  return result;
}

inline std::string format_options(const option_set &options) {
  std::string result;
  for (const option_info &info : LAUNCH_OPTIONS) {
    if (has_option(options, info.id)) {
      if (!result.empty()) {
        result += ' ';
      }
      result += info.name;
    }
  }
  return result;
}

inline std::wstring quote_process_argument(const std::wstring_view argument) {
  // The engine doesn't run +set or +exec when they're quoted, so only quote
  // what needs it
  if (!argument.empty() &&
      argument.find_first_of(L" \t\"") == std::wstring_view::npos) {
    return std::wstring{argument};
  }

  std::wstring result{L"\""};
  size_t backslashes = 0;
  for (const wchar_t character : argument) {
    if (character == L'\\') {
      ++backslashes;
      continue;
    }
    result.append(character == L'"' ? (backslashes * 2) + 1 : backslashes,
                  L'\\');
    result.push_back(character);
    backslashes = 0;
  }

  result.append(backslashes * 2, L'\\');
  result.push_back(L'"');
  return result;
}

// Whether the launcher itself decides about this command line argument
inline bool is_launcher_argument(const std::wstring_view argument) {
  const size_t start = argument.find_first_not_of(L'-');
  if (start == 0 || start == std::wstring_view::npos || start > 2) {
    return false;
  }
  std::string name;
  for (const wchar_t character : argument.substr(start)) {
    if (character > 0x7E) {
      return false;
    }
    name += static_cast<char>(character);
  }
  return name == "launch" || name == "u" || name == "c" ||
         find_option(name).has_value();
}

// Keeps what the user typed on the command line, such as +set, and replaces
// the options the window offers with the ones chosen in it
inline std::wstring
build_command_line(const std::wstring_view exe,
                   const std::vector<std::wstring> &arguments,
                   const option_set &options) {
  std::wstring result = L"\"" + std::wstring{exe} + L"\"";
  for (const std::wstring &argument : arguments) {
    if (!is_launcher_argument(argument)) {
      result += L' ' + quote_process_argument(argument);
    }
  }

  result += L" -launch";
  for (const option_info &info : LAUNCH_OPTIONS) {
    if (info.id != option::keep_launcher && has_option(options, info.id)) {
      result += L" -";
      result.append(info.name.begin(), info.name.end());
    }
  }
  return result;
}

// Text

constexpr size_t MAX_PLAYER_NAME_LENGTH = 16;

inline std::string trim_spaces(const std::string_view text) {
  const size_t start = text.find_first_not_of(' ');
  if (start == std::string_view::npos) {
    return {};
  }
  return std::string{
      text.substr(start, text.find_last_not_of(' ') - start + 1)};
}

// Same characters as name.cpp accepts: printable ASCII
inline std::string sanitize_player_name(const std::string_view name) {
  std::string result;
  for (const char character : name) {
    if (character >= 0x20 && character <= 0x7E) {
      result += character;
    }
  }
  result = trim_spaces(result);
  result.resize(std::min(result.size(), MAX_PLAYER_NAME_LENGTH));
  return trim_spaces(result);
}

// What the user typed, or nothing if the game would drop characters from it
inline std::optional<std::string>
validate_player_name(const std::string_view text) {
  const std::string trimmed = trim_spaces(text);
  return !trimmed.empty() && sanitize_player_name(trimmed) == trimmed
             ? std::optional(trimmed)
             : std::nullopt;
}

// Reads one UTF-8 character and moves past it. Invalid input gives U+FFFD.
inline char32_t next_code_point(std::string_view &text) {
  constexpr char32_t INVALID = 0xFFFD;
  const auto lead = static_cast<uint8_t>(text.front());
  text.remove_prefix(1);
  if (lead < 0x80) {
    return lead;
  }

  const size_t extra = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : 1;
  if (lead < 0xC2 || lead > 0xF4 || text.size() < extra) {
    return INVALID;
  }
  char32_t result = lead & (0x3F >> extra);
  for (size_t i = 0; i < extra; ++i) {
    const auto byte = static_cast<uint8_t>(text[i]);
    if ((byte & 0xC0) != 0x80) {
      return INVALID;
    }
    result = (result << 6) | (byte & 0x3F);
  }

  constexpr char32_t SMALLEST[] = {0, 0x80, 0x800, 0x10000};
  if (result < SMALLEST[extra] || result > 0x10FFFF ||
      (result >= 0xD800 && result <= 0xDFFF)) {
    return INVALID;
  }
  text.remove_prefix(extra);
  return result;
}

inline void append_code_point(std::string &text, const char32_t value) {
  const auto add = [&text](const char32_t byte) {
    text += static_cast<char>(static_cast<uint8_t>(byte));
  };
  if (value < 0x80) {
    add(value);
  } else if (value < 0x800) {
    add(0xC0 | (value >> 6));
    add(0x80 | (value & 0x3F));
  } else if (value < 0x10000) {
    add(0xE0 | (value >> 12));
    add(0x80 | ((value >> 6) & 0x3F));
    add(0x80 | (value & 0x3F));
  } else {
    add(0xF0 | (value >> 18));
    add(0x80 | ((value >> 12) & 0x3F));
    add(0x80 | ((value >> 6) & 0x3F));
    add(0x80 | (value & 0x3F));
  }
}

// Control characters, and invisible ones that can reorder or hide text
constexpr bool is_unsafe_to_display(const char32_t value) {
  return value < 0x20 || (value >= 0x7F && value <= 0x9F) || value == 0xAD ||
         value == 0x61C || (value >= 0x200B && value <= 0x200F) ||
         (value >= 0x2028 && value <= 0x202E) ||
         (value >= 0x2060 && value <= 0x206F) || value == 0xFEFF ||
         (value >= 0xFFF9 && value <= 0xFFFB) ||
         (value >= 0xE0000 && value <= 0xE007F);
}

// Turns untrusted text into one short line of valid UTF-8, without the game's
// ^1 style colour codes
inline std::string sanitize_display_text(std::string_view text,
                                         const size_t max_characters) {
  std::string result;
  size_t characters = 0;
  while (!text.empty()) {
    if (text.size() >= 2 && text[0] == '^' && text[1] >= '0' &&
        text[1] <= '9') {
      text.remove_prefix(2);
      continue;
    }
    char32_t value = next_code_point(text);
    if (value == '\t' || value == '\n' || value == '\r') {
      value = ' ';
    }
    if (is_unsafe_to_display(value)) {
      continue;
    }
    if (characters == max_characters) {
      result += "...";
      break;
    }
    append_code_point(result, value);
    ++characters;
  }
  return trim_spaces(result);
}

// Game settings, stored in boiii_players/config.ini as: Key = "value"

struct setting_info {
  std::string_view key;
  std::string_view label;
  int32_t minimum;
  int32_t maximum;
};

enum class setting : uint8_t {
  display_mode,
  resolution,
  refresh_rate,
  frame_rate_limit,
  field_of_view,
  vsync,
  draw_frame_rate,
  smooth_frame_rate,
  count,
};

inline constexpr std::array<setting_info, static_cast<size_t>(setting::count)>
    GAME_SETTINGS = {{
        {"FullScreenMode", "Display mode", 0, 2},
        {"WindowSize", "Resolution", 0, 0}, // see parse_resolution
        {"RefreshRate", "Refresh rate", 24, 500},
        {"MaxFPS", "Frame rate limit", 0, 1000},
        {"FOV", "Field of view", 65, 120},
        {"Vsync", "V-Sync", 0, 1},
        {"DrawFPS", "Show frame rate", 0, 1},
        {"SmoothFramerate", "Smooth frame rate", 0, 1},
    }};

inline const setting_info &get_setting_info(const setting id) {
  return GAME_SETTINGS[static_cast<size_t>(id)];
}

inline std::optional<int32_t> parse_integer(const std::string_view text,
                                            const int32_t minimum,
                                            const int32_t maximum) {
  int32_t value{};
  const char *const end = text.data() + text.size();
  const auto [last, error] = std::from_chars(text.data(), end, value);
  if (error != std::errc{} || last != end || value < minimum ||
      value > maximum) {
    return std::nullopt;
  }
  return value;
}

inline std::optional<std::string>
parse_resolution(const std::string_view text) {
  constexpr int32_t MAX_SIZE = 16384; // Direct3D 11's largest texture
  const size_t separator = text.find_first_of("xX");
  if (separator == std::string_view::npos) {
    return std::nullopt;
  }
  const std::optional<int32_t> width =
      parse_integer(trim_spaces(text.substr(0, separator)), 640, MAX_SIZE);
  const std::optional<int32_t> height =
      parse_integer(trim_spaces(text.substr(separator + 1)), 480, MAX_SIZE);
  if (!width || !height) {
    return std::nullopt;
  }
  return std::to_string(*width) + "x" + std::to_string(*height);
}

// Returns the value to write, or nothing if the text isn't allowed. The result
// is always built from parsed numbers, so it can't contain a quote or newline.
inline std::optional<std::string>
validate_setting(const setting id, const std::string_view text) {
  const std::string trimmed = trim_spaces(text);
  if (id == setting::resolution) {
    return parse_resolution(trimmed);
  }
  const setting_info &info = get_setting_info(id);
  const std::optional<int32_t> value =
      parse_integer(trimmed, info.minimum, info.maximum);
  return value ? std::optional(std::to_string(*value)) : std::nullopt;
}

struct config_span {
  size_t start;
  size_t length;
};

// Finds the text between the quotes of the first line at or after `from` that
// sets `key`. Comments and other keys never match.
inline std::optional<config_span>
find_config_value(const std::string_view content, const std::string_view key,
                  const size_t from = 0) {
  constexpr std::string_view BLANKS = " \t";
  for (size_t line = from; line < content.size();) {
    const size_t end = std::min(content.find('\n', line), content.size());
    size_t position =
        std::min(content.find_first_not_of(BLANKS, line), content.size());
    if (content.substr(position, key.size()) == key) {
      position =
          std::min(content.find_first_not_of(BLANKS, position + key.size()),
                   content.size());
      if (position < end && content[position] == '=') {
        position = std::min(content.find_first_not_of(BLANKS, position + 1),
                            content.size());
        if (position < end && content[position] == '"') {
          const size_t start = position + 1;
          const size_t close = content.find('"', start);
          if (close < end) {
            return config_span{start, close - start};
          }
        }
      }
    }
    line = end + 1;
  }
  return std::nullopt;
}

inline std::optional<std::string>
get_config_value(const std::string_view content, const std::string_view key) {
  const std::optional<config_span> span = find_config_value(content, key);
  return span ? std::optional(
                    std::string{content.substr(span->start, span->length)})
              : std::nullopt;
}

// Changes only the text between the quotes. Comments, unknown keys and line
// endings stay as they are. A missing key is added at the end.
inline std::string set_config_value(std::string content,
                                    const std::string_view key,
                                    const std::string_view value) {
  std::optional<config_span> span = find_config_value(content, key);
  if (!span) {
    const std::string_view newline =
        content.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    if (!content.empty() && content.back() != '\n') {
      content += newline;
    }
    return content.append(key)
        .append(" = \"")
        .append(value)
        .append("\"")
        .append(newline);
  }

  while (span) {
    content.replace(span->start, span->length, value);
    const size_t next =
        std::min(content.find('\n', span->start), content.size());
    span = find_config_value(content, key, next);
  }
  return content;
}

// Installed maps and mods

constexpr size_t MAX_LISTED_ITEMS = 2000;
constexpr size_t MAX_TITLE_LENGTH = 100;
constexpr uintmax_t MAX_WORKSHOP_JSON_SIZE = 256 * 1024;

struct installed_item {
  std::string name;
  std::string folder;
  bool is_map{};
  bool from_steam{};
};

inline std::string to_lower_ascii(std::string text) {
  std::ranges::transform(text, text.begin(), [](const char character) {
    return character >= 'A' && character <= 'Z'
               ? static_cast<char>(character + ('a' - 'A'))
               : character;
  });
  return text;
}

inline std::string to_utf8(const std::filesystem::path &path) {
  const std::u8string text = path.u8string();
  return {text.begin(), text.end()};
}

template <typename Callback>
void for_each_entry(const std::filesystem::path &folder, Callback callback) {
  std::error_code error;
  std::filesystem::directory_iterator entry(folder, error);
  for (const std::filesystem::directory_iterator end; !error && entry != end;
       entry.increment(error)) {
    if (!callback(*entry)) {
      break;
    }
  }
}

inline std::optional<rapidjson::Document>
read_workshop_json(const std::filesystem::path &folder) {
  for (const std::filesystem::path &file :
       {folder / "workshop.json", folder / "zone" / "workshop.json"}) {
    std::error_code error;
    const uintmax_t size = std::filesystem::file_size(file, error);
    if (error || size == 0 || size > MAX_WORKSHOP_JSON_SIZE) {
      continue;
    }
    std::string data(static_cast<size_t>(size), '\0');
    std::ifstream stream(file, std::ios::binary);
    if (!stream.read(data.data(), static_cast<std::streamsize>(data.size()))) {
      continue;
    }
    // Iterative, because deeply nested input would overflow the stack
    rapidjson::Document document;
    document.Parse<rapidjson::kParseIterativeFlag>(data.data(), data.size());
    if (!document.HasParseError() && document.IsObject()) {
      return document;
    }
  }
  return std::nullopt;
}

inline std::string json_string(const rapidjson::Document &document,
                               const char *key) {
  const auto member = document.FindMember(key);
  if (member == document.MemberEnd() || !member->value.IsString()) {
    return {};
  }
  return {member->value.GetString(), member->value.GetStringLength()};
}

// Whether the folder holds a map (true) or a mod (false), judged by its zone
// files. Nothing if it has none.
inline std::optional<bool>
detect_map_folder(const std::filesystem::path &folder) {
  bool is_mod = false;
  bool is_map = false;
  bool has_zone = false;
  for (const std::filesystem::path &directory : {folder, folder / "zone"}) {
    for_each_entry(
        directory, [&](const std::filesystem::directory_entry &entry) {
          const std::string name =
              to_lower_ascii(to_utf8(entry.path().filename()));
          if (name.ends_with(".ff")) {
            has_zone = true;
            // A mod can bring maps too, but always has one of these
            is_mod |= name == "mod.ff" || name.ends_with("_mod.ff");
            is_map |= name.starts_with("mp_") || name.starts_with("zm_") ||
                      name.starts_with("cp_");
          }
          return !is_mod;
        });
  }
  return has_zone ? std::optional(is_map && !is_mod) : std::nullopt;
}

inline std::optional<installed_item>
read_installed_item(const std::filesystem::path &folder,
                    const std::optional<bool> known_is_map) {
  const std::optional<rapidjson::Document> json = read_workshop_json(folder);
  const std::optional<bool> detected = detect_map_folder(folder);
  if (!json && !detected) {
    return std::nullopt;
  }

  installed_item item{};
  item.folder =
      sanitize_display_text(to_utf8(folder.filename()), MAX_TITLE_LENGTH);
  item.is_map = known_is_map.value_or(detected.value_or(false));
  item.from_steam = !known_is_map;
  if (json) {
    item.name =
        sanitize_display_text(json_string(*json, "Title"), MAX_TITLE_LENGTH);
    const std::string type = to_lower_ascii(json_string(*json, "Type"));
    if (!known_is_map && !type.empty()) {
      item.is_map = type.starts_with("map") || type.starts_with("usermap");
    }
  }
  if (item.name.empty()) {
    item.name = item.folder;
  }
  return item;
}

// Only reads. `steam` holds items subscribed to in the Steam client; unlike
// the other two folders it mixes maps and mods.
inline std::vector<installed_item>
list_installed_items(const std::filesystem::path &usermaps,
                     const std::filesystem::path &mods,
                     const std::filesystem::path &steam) {
  std::vector<installed_item> items;
  const auto scan = [&items](const std::filesystem::path &root,
                             const std::optional<bool> is_map) {
    for_each_entry(root, [&](const std::filesystem::directory_entry &entry) {
      try {
        std::error_code error;
        if (entry.is_directory(error)) {
          if (std::optional<installed_item> item =
                  read_installed_item(entry.path(), is_map)) {
            items.push_back(std::move(*item));
          }
        }
      } catch (const std::system_error &) {
        // A name that can't be shown as text. The other items still can.
      }
      return items.size() < MAX_LISTED_ITEMS;
    });
  };
  scan(usermaps, true);
  scan(mods, false);
  scan(steam, std::nullopt);

  std::ranges::stable_sort(items, {}, [](const installed_item &item) {
    return to_lower_ascii(item.name);
  });
  return items;
}
} // namespace launcher

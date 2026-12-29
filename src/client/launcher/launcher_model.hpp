#pragma once

// The launcher's logic without any Windows calls, so that
// tests/launcher_model_test.cpp can run it on any platform. Everything read
// from disk here is untrusted: map and mod authors choose names and titles.

#include <algorithm>
#include <array>
#include <bitset>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <rapidjson/document.h>

#include <utils/content_id.hpp>

#include "official_maps.hpp"

namespace launcher {
// Launch options

enum class option : uint8_t {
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

// Shortens text to a number of characters without cutting one in half
inline std::string_view limit_characters(const std::string_view text,
                                         const size_t max_characters) {
  std::string_view rest = text;
  for (size_t i = 0; i < max_characters && !rest.empty(); ++i) {
    next_code_point(rest);
  }
  return text.substr(0, text.size() - rest.size());
}

// Appearance

enum class theme : uint8_t { green, amber };

struct appearance {
  theme colors = theme::green;
  bool effects = true;
};

constexpr std::string_view theme_name(const theme value) {
  return value == theme::amber ? "amber" : "green";
}

constexpr std::string_view effects_name(const bool enabled) {
  return enabled ? "on" : "off";
}

// The settings file can be edited by hand, so only the exact values the
// launcher writes count. Anything else gives the default.
inline appearance parse_appearance(const std::optional<std::string> &colors,
                                   const std::optional<std::string> &effects) {
  appearance result;
  if (colors == theme_name(theme::amber)) {
    result.colors = theme::amber;
  }
  if (effects == effects_name(false)) {
    result.effects = false;
  }
  return result;
}

// Installed maps and mods

constexpr size_t MAX_LISTED_ITEMS = 2000;
constexpr size_t MAX_TITLE_LENGTH = 100;
constexpr uintmax_t MAX_WORKSHOP_JSON_SIZE = 256 * 1024;

// Everything but `official` was added by the user
enum class item_source : uint8_t { official, game_folder, steam };

struct installed_item {
  std::string name;
  std::string folder;
  // The ID the game caches this item's preview under, or empty. Unlike the
  // texts above it is not cleaned up for display, so never show it.
  std::string preview_id;
  bool is_map{};
  item_source source = item_source::game_folder;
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
read_json_file(const std::filesystem::path &file) {
  std::error_code error;
  const uintmax_t size = std::filesystem::file_size(file, error);
  if (error || size == 0 || size > MAX_WORKSHOP_JSON_SIZE) {
    return std::nullopt;
  }
  std::string data(static_cast<size_t>(size), '\0');
  std::ifstream stream(file, std::ios::binary);
  if (!stream.read(data.data(), static_cast<std::streamsize>(data.size()))) {
    return std::nullopt;
  }
  // Iterative, because deeply nested input would overflow the stack
  rapidjson::Document document;
  document.Parse<rapidjson::kParseIterativeFlag>(data.data(), data.size());
  if (document.HasParseError() || !document.IsObject()) {
    return std::nullopt;
  }
  return document;
}

inline std::optional<rapidjson::Document>
read_workshop_json(const std::filesystem::path &folder) {
  std::optional<rapidjson::Document> result =
      read_json_file(folder / "workshop.json");
  return result ? std::move(result)
                : read_json_file(folder / "zone" / "workshop.json");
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

// Previews

// The longest ID the game stores in UGCItem::publisherId
constexpr size_t MAX_GAME_ID_LENGTH = 31;

// The ID the game caches this folder's preview under, or empty if it has none.
// It becomes part of a path, so only names content_id allows are returned.
inline std::string find_preview_id(const std::filesystem::path &folder,
                                   const bool from_steam) {
  std::string id = to_utf8(folder.filename());
  if (from_steam) {
    // Steam names these folders after the item's number, which an author can't
    // choose, unlike the PublisherID in workshop.json
    const bool is_number = std::ranges::all_of(
        id, [](const char c) { return c >= '0' && c <= '9'; });
    return is_number && utils::content_id::is_valid(id) ? id : std::string{};
  }

  // Same steps as UGC_LoadPool_Impl and load_workshop_data: the folder name,
  // unless workshop.json names another ID. The game doesn't read that file if
  // the folder's name is too long for it.
  if (id.size() <= MAX_GAME_ID_LENGTH) {
    const std::optional<rapidjson::Document> json =
        read_json_file(folder / "zone" / "workshop.json");
    const auto has_text = [&json](const char *key) {
      const auto member = json->FindMember(key);
      return member != json->MemberEnd() && member->value.IsString();
    };
    if (json && has_text("Title") && has_text("Description") &&
        has_text("FolderName") && has_text("PublisherID")) {
      id = json_string(*json, "PublisherID");
    }
  }
  id.resize(std::min(id.size(), MAX_GAME_ID_LENGTH));
  return utils::content_id::is_valid(id) ? id : std::string{};
}

// The game writes previews at most 640 wide and keeps their shape. Twice as
// high as wide is more than any real one needs. An image of that size takes
// 3.1 MiB without any compression.
constexpr uint32_t MAX_PREVIEW_WIDTH = 640;
constexpr uint32_t MAX_PREVIEW_HEIGHT = 1280;
constexpr uint64_t MAX_PREVIEW_FILE_SIZE = 4 * 1024 * 1024;

constexpr bool is_preview_file_size_allowed(const uint64_t size) {
  return size > 0 && size <= MAX_PREVIEW_FILE_SIZE;
}

constexpr bool is_preview_size_allowed(const uint32_t width,
                                       const uint32_t height) {
  return width > 0 && width <= MAX_PREVIEW_WIDTH && height > 0 &&
         height <= MAX_PREVIEW_HEIGHT;
}

struct image_size {
  uint32_t width{};
  uint32_t height{};

  bool operator==(const image_size &) const = default;
};

// The smallest size with the same shape that still covers the area. Never
// larger than the image. All sizes must be at least 1.
inline image_size scale_to_cover(const image_size image,
                                 const image_size area) {
  const double scale =
      std::min(1.0, std::max(static_cast<double>(area.width) / image.width,
                             static_cast<double>(area.height) / image.height));
  const auto apply = [scale](const uint32_t length) {
    const auto scaled = static_cast<uint32_t>(length * scale + 0.5);
    return std::clamp(scaled, 1U, length);
  };
  return {apply(image.width), apply(image.height)};
}

struct crop {
  float left{};
  float top{};
  float right{1.0F};
  float bottom{1.0F};
};

// The centered part of an image, from 0 to 1, that fills an area without
// stretching it
inline crop crop_to_fill(const image_size image, const float area_width,
                         const float area_height) {
  const float image_shape =
      static_cast<float>(image.width) / static_cast<float>(image.height);
  const float area_shape = area_width / area_height;
  crop result;
  if (image_shape > area_shape) {
    result.left = (1.0F - area_shape / image_shape) / 2.0F;
    result.right = 1.0F - result.left;
  } else {
    result.top = (1.0F - image_shape / area_shape) / 2.0F;
    result.bottom = 1.0F - result.top;
  }
  return result;
}

// Holds the most recently used values and drops the oldest when full, so
// scrolling through 2000 items can't fill the memory with textures
template <typename T> class recent_cache {
public:
  explicit recent_cache(const size_t capacity) : capacity_(capacity) {}

  // Also marks the value as used. The pointer is valid until the next call.
  T *find(const size_t key) {
    const auto entry = std::ranges::find(entries_, key, &entry_type::first);
    if (entry == entries_.end()) {
      return nullptr;
    }
    std::rotate(entries_.begin(), entry, entry + 1);
    return &entries_.front().second;
  }

  void insert(const size_t key, T value) {
    std::erase_if(entries_, [key](const entry_type &entry) {
      return entry.first == key;
    });
    if (entries_.size() >= capacity_ && !entries_.empty()) {
      entries_.pop_back();
    }
    entries_.emplace(entries_.begin(), key, std::move(value));
  }

  void clear() { entries_.clear(); }
  [[nodiscard]] size_t size() const { return entries_.size(); }

private:
  using entry_type = std::pair<size_t, T>;
  size_t capacity_;
  std::vector<entry_type> entries_;
};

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
  item.source = known_is_map ? item_source::game_folder : item_source::steam;
  item.preview_id = find_preview_id(folder, !known_is_map);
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

// The maps of the game and its DLC that are on the disk. Only checks whether
// the files exist and never opens them.
inline std::vector<installed_item>
list_official_maps(const std::filesystem::path &zone) {
  std::vector<installed_item> items;
  for (const official_map &map : OFFICIAL_MAPS) {
    const std::string file{map.file};
    std::error_code error;
    if (std::filesystem::is_regular_file(zone / (file + ".ff"), error)) {
      installed_item item{};
      item.name = map.title.empty() ? file : std::string{map.title};
      item.folder = file;
      item.is_map = true;
      item.source = item_source::official;
      items.push_back(std::move(item));
    }
  }
  return items;
}

// Only reads. `steam` holds items subscribed to in the Steam client; unlike
// `usermaps` and `mods` it mixes maps and mods. `zone` is the game's own.
inline std::vector<installed_item> list_installed_items(
    const std::filesystem::path &usermaps, const std::filesystem::path &mods,
    const std::filesystem::path &steam, const std::filesystem::path &zone) {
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

  // After the limit above, so official maps never push out added items
  std::ranges::move(list_official_maps(zone), std::back_inserter(items));

  // Added items first, or they would be hard to find between the game's maps
  std::ranges::stable_sort(items, {}, [](const installed_item &item) {
    return std::pair(item.source == item_source::official,
                     to_lower_ascii(item.name));
  });
  return items;
}

enum class item_filter : uint8_t { all, maps, mods };

constexpr bool matches_filter(const installed_item &item,
                              const item_filter filter, const bool added_only) {
  return (!added_only || item.source != item_source::official) &&
         (filter == item_filter::all ||
          item.is_map == (filter == item_filter::maps));
}

// Positions in `items` of what the filters show
inline std::vector<size_t>
filter_items(const std::vector<installed_item> &items, const item_filter filter,
             const bool added_only) {
  std::vector<size_t> result;
  for (size_t i = 0; i < items.size(); ++i) {
    if (matches_filter(items[i], filter, added_only)) {
      result.push_back(i);
    }
  }
  return result;
}

// Window layout, in pixels at 100% display scaling

struct rectangle {
  float left{};
  float top{};
  float right{};
  float bottom{};

  [[nodiscard]] constexpr bool contains(const float x, const float y) const {
    return x >= left && x < right && y >= top && y < bottom;
  }
};

constexpr int32_t WINDOW_WIDTH = 1100;
constexpr int32_t WINDOW_HEIGHT = 760;
constexpr rectangle HEADER{0, 0, WINDOW_WIDTH, 148};
constexpr rectangle NAME_BOX{839, 73, 1066, 129};
constexpr rectangle MINIMIZE_BUTTON{1027, 21, 1048, 43};
constexpr rectangle CLOSE_BUTTON{1048, 21, 1069, 43};

// Whether dragging here moves the window: the header, except its controls
constexpr bool is_drag_area(const float x, const float y) {
  return HEADER.contains(x, y) && !NAME_BOX.contains(x, y) &&
         !MINIMIZE_BUTTON.contains(x, y) && !CLOSE_BUTTON.contains(x, y);
}

struct window_size {
  float scale{};
  int32_t width{};
  int32_t height{};
};

// The size for a monitor's display scaling, or smaller if the part of the
// screen beside the taskbar has no room for it
inline window_size fit_window(const float display_scale,
                              const int32_t available_width,
                              const int32_t available_height) {
  constexpr float SMALLEST_SCALE = 0.25F;
  const float scale = std::max(
      SMALLEST_SCALE,
      std::min({display_scale,
                static_cast<float>(available_width) / WINDOW_WIDTH,
                static_cast<float>(available_height) / WINDOW_HEIGHT}));
  return {scale, static_cast<int32_t>(WINDOW_WIDTH * scale),
          static_cast<int32_t>(WINDOW_HEIGHT * scale)};
}
} // namespace launcher

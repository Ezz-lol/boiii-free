// Run from the repository root, with the rapidjson submodule checked out:
// clang-format off
// g++ -std=c++20 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all -Isrc/client -Isrc/common -isystem deps/rapidjson/include tests/launcher_model_test.cpp -o /tmp/launcher_model_test && /tmp/launcher_model_test
// clang-format on

#undef NDEBUG
#include <cassert>
#include <cstdio>

#include "launcher/launcher_model.hpp"
#include "utils/property_value.hpp"

using namespace launcher;

namespace {
option_set options(const std::initializer_list<option> ids) {
  option_set result;
  for (const option id : ids) {
    set_option(result, id, true);
  }
  return result;
}

void test_options() {
  for (size_t i = 0; i < LAUNCH_OPTIONS.size(); ++i) {
    assert(static_cast<size_t>(LAUNCH_OPTIONS[i].id) == i);
  }

  assert(parse_options("").none());
  assert(parse_options("nointro  cheats") ==
         options({option::nointro, option::cheats}));
  // Window modes are no longer launcher options, so saved ones are dropped
  assert(parse_options("windowed borderless").none());

  // Anything outside the list is dropped, however it is written
  assert(parse_options("unsafe-lua noplugins plugins update noupdate beta "
                       "norelaunch master-servers headless dedicated dump "
                       "scriptdata-path=C:\\ +exec +set nointro\t \"nointro\" "
                       "-nointro NOINTRO")
             .none());

  option_set all;
  all.set();
  assert(parse_options(format_options(all)) == all);
}

void test_command_line() {
  assert(quote_process_argument(L"+set") == L"+set");
  assert(quote_process_argument(L"") == L"\"\"");
  assert(quote_process_argument(L"a b") == L"\"a b\"");
  assert(quote_process_argument(L"a \"b\\") == L"\"a \\\"b\\\\\"");
  assert(quote_process_argument(L"c:\\a b\\") == L"\"c:\\a b\\\\\"");

  assert(is_launcher_argument(L"-launch"));
  assert(is_launcher_argument(L"--cheats"));
  assert(is_launcher_argument(L"-enable-cheats"));
  assert(is_launcher_argument(L"-uw"));
  assert(!is_launcher_argument(L"launch"));
  assert(!is_launcher_argument(L"---launch"));
  assert(!is_launcher_argument(L"--"));
  assert(!is_launcher_argument(L"-alias"));
  assert(!is_launcher_argument(L"-nointr\u014D"));
  assert(!is_launcher_argument(L"-windowed"));
  assert(!is_launcher_argument(L"-borderless"));

  // An option that was on the command line but is now off must not come back,
  // and one that is still on must appear once: argparse rejects duplicates
  assert(build_command_line(L"C:\\Black Ops III\\boiii.exe",
                            {L"+set", L"fs_game", L"my mod", L"-windowed",
                             L"--cheats", L"-launch", L"-alias"},
                            options({option::cheats, option::keep_launcher})) ==
         L"\"C:\\Black Ops III\\boiii.exe\" +set fs_game \"my mod\" -windowed "
         L"-alias "
         L"-launch -cheats");
}

void test_text() {
  assert(sanitize_player_name("  Bob \x01\xC3\xA9 ") == "Bob");
  assert(sanitize_player_name("ABCDEFGHIJKLMNOPQRST") == "ABCDEFGHIJKLMNOP");
  assert(sanitize_player_name("ABCDEFGHIJKLMNO PQ") == "ABCDEFGHIJKLMNO");
  assert(sanitize_player_name(" \n").empty());
  assert(validate_player_name(" Bob ^1 ") == "Bob ^1");
  for (const char *invalid :
       {"", "  ", "Zo\xC3\xAB", "a\nb", "ABCDEFGHIJKLMNOPQ"}) {
    assert(!validate_player_name(invalid));
  }

  assert(sanitize_display_text("^1Red ^7map", 100) == "Red map");
  assert(sanitize_display_text("<b>&amp;</b>", 100) == "<b>&amp;</b>");
  assert(sanitize_display_text(std::string_view("a\0b\x1B[2J\x7F", 8), 100) ==
         "ab[2J");
  assert(sanitize_display_text("a\r\nb", 100) == "a  b");
  // Right-to-left override, zero width space, byte order mark, C1 control
  assert(
      sanitize_display_text("x\xE2\x80\xAEy\xE2\x80\x8Bz\xEF\xBB\xBF\xC2\x85!",
                            100) == "xyz!");
  assert(sanitize_display_text("\xC3\xA9\xE4\xB8\xAD\xF0\x9F\x8E\xAE", 100) ==
         "\xC3\xA9\xE4\xB8\xAD\xF0\x9F\x8E\xAE");
  assert(sanitize_display_text("\xC3\xA9\xC3\xA9\xC3\xA9", 2) ==
         "\xC3\xA9\xC3\xA9...");
  assert(sanitize_display_text("abc", 3) == "abc");
  // Overlong slash, surrogate, truncated, stray and too large
  for (const char *invalid :
       {"\xC0\xAF", "\xED\xA0\x80", "\xE2\x82", "\x80", "\xF5\x80\x80\x80"}) {
    const std::string shown = sanitize_display_text(invalid, 100);
    assert(shown.starts_with("\xEF\xBF\xBD"));
    std::string_view rest = shown;
    while (!rest.empty()) {
      assert(next_code_point(rest) == 0xFFFD);
    }
  }
}

void test_limit_characters() {
  assert(limit_characters("abc", 3) == "abc");
  assert(limit_characters("abcd", 3) == "abc");
  assert(limit_characters("", 3).empty());
  assert(limit_characters("abc", 0).empty());
  assert(limit_characters("\xC3\xA9\xE4\xB8\xAD\xF0\x9F\x8E\xAE", 2) ==
         "\xC3\xA9\xE4\xB8\xAD");
  // Invalid input still ends
  assert(limit_characters("\x80\x80\x80", 2) == "\x80\x80");
}

appearance stored_appearance(const char *json) {
  rapidjson::Document document;
  document.Parse(json);
  assert(!document.HasParseError());
  return parse_appearance(
      utils::properties::find_text(document, "launcherTheme"),
      utils::properties::find_text(document, "launcherEffects"));
}

void test_appearance() {
  const auto is = [](const appearance &value, const theme colors,
                     const bool effects) {
    return value.colors == colors && value.effects == effects;
  };
  assert(is(parse_appearance({}, {}), theme::green, true));
  for (const theme colors : {theme::green, theme::amber}) {
    for (const bool effects : {true, false}) {
      assert(is(parse_appearance(std::string{theme_name(colors)},
                                 std::string{effects_name(effects)}),
                colors, effects));
    }
  }

  assert(is(
      stored_appearance(R"({"launcherTheme":"amber","launcherEffects":"off"})"),
      theme::amber, false));
  // Unknown values and wrong types give the defaults
  for (const char *json :
       {"{}", "[]", "null", "5", R"(["launcherTheme","amber"])",
        R"({"launcherTheme":"AMBER","launcherEffects":"OFF"})",
        R"({"launcherTheme":"amber ","launcherEffects":""})",
        R"({"launcherTheme":"%s%n","launcherEffects":"0"})",
        R"({"launcherTheme":1,"launcherEffects":0})",
        R"({"launcherTheme":true,"launcherEffects":false})",
        R"({"launcherTheme":null,"launcherEffects":null})",
        R"({"launcherTheme":["amber"],"launcherEffects":{"off":"off"}})"}) {
    assert(is(stored_appearance(json), theme::green, true));
  }
  // One bad value doesn't affect the other
  assert(is(
      stored_appearance(R"({"launcherTheme":"amber","launcherEffects":false})"),
      theme::amber, true));
}

void write(const std::filesystem::path &file, const std::string &data) {
  std::filesystem::create_directories(file.parent_path());
  std::ofstream(file, std::ios::binary) << data;
}

void test_installed_items() {
  const std::filesystem::path root =
      std::filesystem::temp_directory_path() / "boiii_launcher_model_test";
  std::filesystem::remove_all(root);
  const std::filesystem::path usermaps = root / "usermaps";
  const std::filesystem::path mods = root / "mods";
  const std::filesystem::path steam = root / "steam";
  const std::filesystem::path zone = root / "zone";

  write(usermaps / "zm_titled" / "zone" / "workshop.json",
        R"({"Title":"^2beta\u202E\u0000 map","Type":"mod"})");
  write(usermaps / "zm_plain" / "zone" / "zm_plain.ff", "x");
  write(usermaps / "not_a_map" / "readme.txt", "x");
  write(usermaps / "file.ff", "x");
  write(mods / "nested" / "workshop.json", std::string(200000, '['));
  write(mods / "nested" / "zone" / "core_mod.ff", "x");
  write(mods / "huge" / "workshop.json",
        R"({"Title":")" + std::string(300 * 1024, 'a') + "\"}");
  write(mods / "wrong_types" / "workshop.json", R"({"Title":5,"Type":[]})");
  write(steam / "100" / "zm_a.ff", "x");
  write(steam / "200" / "zm_mod.ff", "x");
  write(steam / "200" / "zm_extra.ff", "x");
  write(steam / "300" / "workshop.json", R"({"Title":"Alpha","Type":"Map"})");

  write(zone / "zm_zod.ff", "x");
  write(zone / "zm_asylum.ff", "x");
  write(zone / "mp_array.ff", "x");
  // Not maps of their own, unknown, or not a file
  write(zone / "zm_zod_patch.ff", "x");
  write(zone / "en_zm_castle.ff", "x");
  write(zone / "zm_unknown.ff", "x");
  write(zone / "zm_moon.ff" / "x", "x");

  const std::vector<installed_item> items =
      list_installed_items(usermaps, mods, steam, zone);
  std::string summary;
  for (const installed_item &item : items) {
    summary += item.name + (item.is_map ? " map" : " mod") +
               (item.source == item_source::steam      ? " steam"
                : item.source == item_source::official ? " official"
                                                       : "") +
               ";";
  }
  assert(summary ==
         "100 map steam;200 mod steam;Alpha map steam;beta map map;"
         "nested mod;wrong_types mod;zm_plain map;mp_array map official;"
         "Shadows of Evil map official;"
         "Verr\xC3\xBC"
         "ckt map official;");
  assert(items.back().folder == "zm_asylum");
  assert(items.back().preview_id.empty());

  assert(list_installed_items(root / "none", {}, {}, {}).empty());
  std::filesystem::remove_all(root);
}
void test_preview_ids() {
  const std::filesystem::path root =
      std::filesystem::temp_directory_path() / "boiii_launcher_preview_test";
  std::filesystem::remove_all(root);
  const auto local = [&root](const std::string &name, const std::string &json) {
    const std::filesystem::path folder = root / name;
    write(folder / "zone" / "workshop.json", json);
    return find_preview_id(folder, false);
  };
  const auto with_id = [](const std::string &id) {
    return R"({"Title":"a","Description":"b","FolderName":"c","PublisherID":)" +
           id + "}";
  };

  // The game replaces the folder's name only if all four texts are there
  assert(find_preview_id(root / "zm_none", false) == "zm_none");
  assert(local("zm_id", with_id("\"123\"")) == "123");
  assert(local("zm_number", with_id("123")) == "zm_number");
  assert(local("zm_partial", R"({"PublisherID":"123"})") == "zm_partial");
  assert(local("zm_broken", "{") == "zm_broken");
  write(root / "zm_outside" / "workshop.json", with_id("\"123\""));
  assert(find_preview_id(root / "zm_outside", false) == "zm_outside");

  // Names that could leave the cache folder or open something else
  for (const char *id :
       {R"("")", R"("..")", R"("../../x")", R"("a/b")", R"("a\\b")", R"("C:x")",
        R"("NUL")", R"("com1.x")", R"("a\u0000b")", R"("a ")", R"("%s%n##")",
        R"("\u00e9")"}) {
    assert(local("zm_bad", with_id(id)).empty());
  }
  assert(find_preview_id(root / "%s%n##", false).empty());

  // Cut off like the game does it
  const std::string longest(31, 'a');
  assert(local("zm_long", with_id('"' + longest + "bc\"")) == longest);
  assert(local(longest, with_id("\"123\"")) == "123");
  assert(local(longest + "b", with_id("\"123\"")) == longest);

  // Steam's number, whatever the author wrote
  write(root / "456" / "workshop.json", with_id("\"123\""));
  assert(find_preview_id(root / "456", true) == "456");
  assert(find_preview_id(root / "zm_id", true).empty());
  assert(find_preview_id(root / "4 5", true).empty());
  std::filesystem::remove_all(root);
}

void test_preview_sizes() {
  assert(is_preview_file_size_allowed(1));
  assert(is_preview_file_size_allowed(MAX_PREVIEW_FILE_SIZE));
  assert(!is_preview_file_size_allowed(0));
  assert(!is_preview_file_size_allowed(MAX_PREVIEW_FILE_SIZE + 1));
  assert(!is_preview_file_size_allowed(UINT64_MAX));
  static_assert(MAX_PREVIEW_FILE_SIZE >
                uint64_t{MAX_PREVIEW_WIDTH} * MAX_PREVIEW_HEIGHT * 4);

  assert(is_preview_size_allowed(1, 1));
  assert(is_preview_size_allowed(640, 1280));
  assert(!is_preview_size_allowed(641, 1));
  assert(!is_preview_size_allowed(1, 1281));
  assert(!is_preview_size_allowed(0, 10));
  assert(!is_preview_size_allowed(10, 0));
  assert(!is_preview_size_allowed(UINT32_MAX, UINT32_MAX));

  assert(scale_to_cover({640, 360}, {160, 120}) == (image_size{213, 120}));
  assert(scale_to_cover({640, 1280}, {160, 120}) == (image_size{160, 320}));
  assert(scale_to_cover({64, 36}, {160, 120}) == (image_size{64, 36}));
  assert(scale_to_cover({640, 1}, {160, 120}) == (image_size{640, 1}));
  assert(scale_to_cover({1, 1280}, {160, 120}) == (image_size{1, 1280}));

  const crop wide = crop_to_fill({200, 100}, 50, 50);
  assert(wide.left == 0.25F && wide.right == 0.75F);
  assert(wide.top == 0.0F && wide.bottom == 1.0F);
  const crop tall = crop_to_fill({100, 200}, 50, 50);
  assert(tall.top == 0.25F && tall.bottom == 0.75F);
  assert(tall.left == 0.0F && tall.right == 1.0F);
}

void test_recent_cache() {
  recent_cache<std::string> cache(2);
  assert(cache.find(1) == nullptr);
  cache.insert(1, "one");
  cache.insert(2, "two");
  assert(*cache.find(1) == "one"); // Now 2 is the oldest
  cache.insert(3, "three");
  assert(cache.size() == 2);
  assert(cache.find(2) == nullptr);
  assert(*cache.find(1) == "one" && *cache.find(3) == "three");
  cache.insert(3, "new");
  assert(cache.size() == 2 && *cache.find(3) == "new");
  for (size_t i = 0; i < MAX_LISTED_ITEMS; ++i) {
    cache.insert(i, "x");
  }
  assert(cache.size() == 2);
  cache.clear();
  assert(cache.size() == 0 && cache.find(3) == nullptr);
}

void test_filter() {
  std::vector<installed_item> items(4);
  items[1].is_map = true;
  items[3].is_map = true;
  items[3].source = item_source::official;
  using positions = std::vector<size_t>;
  assert(filter_items(items, item_filter::all, false) ==
         (positions{0, 1, 2, 3}));
  assert(filter_items(items, item_filter::maps, false) == (positions{1, 3}));
  assert(filter_items(items, item_filter::mods, false) == (positions{0, 2}));
  assert(filter_items(items, item_filter::all, true) == (positions{0, 1, 2}));
  assert(filter_items(items, item_filter::maps, true) == (positions{1}));
  assert(filter_items(items, item_filter::mods, true) == (positions{0, 2}));
  assert(filter_items({}, item_filter::all, false).empty());
}

void test_layout() {
  assert(is_drag_area(100, 30) && is_drag_area(500, 100));
  assert(!is_drag_area(1037, 32) && !is_drag_area(1059, 32));
  assert(!is_drag_area(900, 95));
  assert(!is_drag_area(100, 200) && !is_drag_area(-1, 10));

  const auto fits = [](const window_size &size, const int32_t width,
                       const int32_t height) {
    return size.width > 0 && size.height > 0 && size.width <= width &&
           size.height <= height;
  };
  const window_size normal = fit_window(1.0F, 1920, 1040);
  assert(normal.scale == 1.0F);
  assert(normal.width == 1100 && normal.height == 760);
  const window_size scaled = fit_window(1.5F, 2560, 1380);
  assert(scaled.width == 1650 && scaled.height == 1140);
  // 150% on a 1080p screen, and a very small screen
  assert(fits(fit_window(1.5F, 1920, 1008), 1920, 1008));
  assert(fits(fit_window(1.0F, 800, 560), 800, 560));
  assert(fit_window(1.0F, 0, -5).scale > 0.0F);
}
} // namespace

int main() {
  test_options();
  test_command_line();
  test_text();
  test_limit_characters();
  test_appearance();
  test_installed_items();
  test_preview_ids();
  test_preview_sizes();
  test_recent_cache();
  test_filter();
  test_layout();
  std::puts("All launcher model tests passed");
}

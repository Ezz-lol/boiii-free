// Run from the repository root, with the rapidjson submodule checked out:
// clang-format off
// g++ -std=c++20 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all -Isrc/client -isystem deps/rapidjson/include tests/launcher_model_test.cpp -o /tmp/launcher_model_test && /tmp/launcher_model_test
// clang-format on

#undef NDEBUG
#include <cassert>
#include <cstdio>

#include "launcher/launcher_model.hpp"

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
  assert(parse_options("windowed borderless") == options({option::borderless}));

  // Anything outside the list is dropped, however it is written
  assert(parse_options("unsafe-lua noplugins plugins update noupdate beta "
                       "norelaunch master-servers headless dedicated dump "
                       "scriptdata-path=C:\\ +exec +set nointro\t \"nointro\" "
                       "-nointro NOINTRO")
             .none());

  option_set all;
  all.set();
  set_option(all, option::windowed, false);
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

  // An option that was on the command line but is now off must not come back,
  // and one that is still on must appear once: argparse rejects duplicates
  assert(build_command_line(L"C:\\Black Ops III\\boiii.exe",
                            {L"+set", L"fs_game", L"my mod", L"-windowed",
                             L"--cheats", L"-launch", L"-alias"},
                            options({option::cheats, option::keep_launcher})) ==
         L"\"C:\\Black Ops III\\boiii.exe\" +set fs_game \"my mod\" -alias "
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

void test_setting_values() {
  assert(validate_setting(setting::resolution, " 1920x1080 ") == "1920x1080");
  assert(validate_setting(setting::resolution, "2560 X 1440") == "2560x1440");
  for (const char *invalid :
       {"", "1920", "x1080", "1920x", "1920x1080x2", "639x480", "640x479",
        "16385x1080", "-1920x1080", "1920x1080\"", "99999999999x1080"}) {
    assert(!validate_setting(setting::resolution, invalid));
  }

  assert(validate_setting(setting::field_of_view, "65") == "65");
  assert(validate_setting(setting::field_of_view, "120") == "120");
  assert(!validate_setting(setting::field_of_view, "64"));
  assert(!validate_setting(setting::field_of_view, "121"));
  assert(validate_setting(setting::frame_rate_limit, "0") == "0");
  assert(validate_setting(setting::frame_rate_limit, "0144") == "144");
  for (const char *invalid : {"", "1001", "-1", "+60", "60.5", "60\"\nX = \"1",
                              "4294967356", "0x3C"}) {
    assert(!validate_setting(setting::frame_rate_limit, invalid));
  }
  assert(!validate_setting(setting::display_mode, "3"));
  assert(!validate_setting(setting::vsync, "2"));
}

void test_config_editing() {
  const std::string config = "// FOV = \"1\" is a comment\r\n"
                             "OtherFOV = \"70\"\r\n"
                             "FOV = \"80\" // 65 to 120\r\n"
                             "FOVScale=\"1\"\r\n"
                             "\r\n"
                             "  Vsync\t=\t\"1\"\r\n"
                             "Broken = \"no end\r\n"
                             "Last = \"x\"";
  assert(get_config_value(config, "FOV") == "80");
  assert(get_config_value(config, "FOVScale") == "1");
  assert(get_config_value(config, "Vsync") == "1");
  assert(get_config_value(config, "Last") == "x");
  assert(!get_config_value(config, "Broken"));
  assert(!get_config_value(config, "Missing"));
  assert(!get_config_value("", "FOV"));
  assert(!get_config_value("FOV", "FOV"));
  assert(!get_config_value("FOV =", "FOV"));
  assert(!get_config_value("FOV\n= \"80\"", "FOV"));

  std::string expected = config;
  expected.replace(expected.find("\"80\""), 4, "\"100\"");
  assert(set_config_value(config, "FOV", "100") == expected);

  // Unknown lines survive, and a new key gets the file's own line endings
  assert(set_config_value(config, "MaxFPS", "144") ==
         config + "\r\nMaxFPS = \"144\"\r\n");
  assert(set_config_value("", "FOV", "90") == "FOV = \"90\"\n");
  assert(set_config_value("FOV = \"1\"\nFOV = \"22\"\n", "FOV", "90") ==
         "FOV = \"90\"\nFOV = \"90\"\n");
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

  const std::vector<installed_item> items =
      list_installed_items(usermaps, mods, steam);
  std::string summary;
  for (const installed_item &item : items) {
    summary += item.name + (item.is_map ? " map" : " mod") +
               (item.from_steam ? " steam" : "") + ";";
  }
  assert(summary == "100 map steam;200 mod steam;Alpha map steam;beta map map;"
                    "nested mod;wrong_types mod;zm_plain map;");

  assert(list_installed_items(root / "none", {}, {}).empty());
  std::filesystem::remove_all(root);
}
} // namespace

int main() {
  test_options();
  test_command_line();
  test_text();
  test_setting_values();
  test_config_editing();
  test_installed_items();
  std::puts("All launcher model tests passed");
}

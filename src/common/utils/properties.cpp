#include "properties.hpp"

#include "rapidjson/encodedstream.h"
#include "rapidjson/filereadstream.h"
#include "rapidjson/filewritestream.h"
#include <rapidjson/document.h>
#include <rapidjson/prettywriter.h>

#include "io.hpp"

#include <windows.h>

#include <gsl-lite/gsl-lite.hpp>
#include <knownfolders.h>
#include <shlobj_core.h>

#include <fstream>

namespace utils::properties {
namespace {
using OutputStream = rapidjson::EncodedOutputStream<rapidjson::UTF8<>,
                                                    rapidjson::FileWriteStream>;
using InputStream =
    rapidjson::EncodedInputStream<rapidjson::UTF8<>, rapidjson::FileReadStream>;

const std::filesystem::path &get_properties_folder() {
  static const std::filesystem::path props = get_appdata_path() / "user";
  return props;
}

const std::filesystem::path &get_properties_file() {
  static const std::filesystem::path props = [] {
    const std::filesystem::path path =
        std::filesystem::path("boiii_players/properties.json");
    const std::filesystem::path fallback =
        get_properties_folder() / "properties.json";

    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    std::filesystem::copy_file(
        fallback, path, std::filesystem::copy_options::update_existing, error);
    if (std::ofstream(path, std::ios::app)) {
      return path;
    }

    std::filesystem::create_directories(fallback.parent_path(), error);
    std::filesystem::copy_file(
        path, fallback, std::filesystem::copy_options::skip_existing, error);
    std::filesystem::permissions(fallback, std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::add, error);
    return fallback;
  }();
  return props;
}

rapidjson::Document load_properties() {
  rapidjson::Document default_doc{};
  default_doc.SetObject();

  char read_buffer[256]{0}; // Raw buffer for reading

  const std::wstring &props = get_properties_file();

  FILE *fp;
  const errno_t err = _wfopen_s(&fp, props.data(), L"rb");
  if (err || !fp) {
    return default_doc;
  }

  const auto _ = gsl_lite::finally([&fp] {
    if (fp) {
      fclose(fp);
    }
  });

  // This will handle the BOM
  rapidjson::FileReadStream bis(fp, read_buffer, sizeof(read_buffer));
  InputStream eis(bis);

  rapidjson::Document doc{};
  const rapidjson::ParseResult result =
      doc.ParseStream<rapidjson::kParseNoFlags, rapidjson::UTF8<>>(eis);

  if (!result || !doc.IsObject()) {
    return default_doc;
  }

  return doc;
}

void store_properties(const rapidjson::Document &doc) {
  char write_buffer[256]{0}; // Raw buffer for writing

  const std::wstring &props = get_properties_file();
  std::error_code directory_error;
  std::filesystem::create_directories(get_properties_file().parent_path(),
                                      directory_error);
  if (directory_error)
    return;

  FILE *fp;
  const errno_t err = _wfopen_s(&fp, props.data(), L"wb");
  if (err || !fp) {
    return;
  }

  const auto _ = gsl_lite::finally([&] {
    if (fp) {
      fclose(fp);
    }
  });

  rapidjson::FileWriteStream bos(fp, write_buffer, sizeof(write_buffer));
  OutputStream eos(bos);

  rapidjson::Writer writer(eos);
  doc.Accept(writer);
}
} // namespace

const std::filesystem::path &get_appdata_path() {
  static const std::filesystem::path result = []() {
    PWSTR path;
    if (!SUCCEEDED(
            SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path))) {
      throw std::runtime_error("Failed to read APPDATA path!");
    }

    const std::filesystem::path result = std::filesystem::path(path) / "boiii";
    CoTaskMemFree(path);
    return result;
  }();
  return result;
}

const std::filesystem::path &get_key_path() {
  static const std::filesystem::path result = get_appdata_path() / "user";
  return result;
}

std::unique_lock<named_mutex> lock() {
  static named_mutex mutex{"boiii-properties-lock"};
  return std::unique_lock{mutex};
}

std::optional<std::string> load(const std::string_view &name) {
  const std::unique_lock<named_mutex> _ = lock();
  const rapidjson::Document doc = load_properties();

  if (!doc.HasMember(name.data())) {
    return {};
  }

  const rapidjson::Value &value = doc[name.data()];
  if (!value.IsString()) {
    return {};
  }

  return {std::string{value.GetString()}};
}

void store(const std::string_view &name, const std::string_view &value) {
  const std::unique_lock<named_mutex> _ = lock();
  rapidjson::Document doc = load_properties();

  while (doc.HasMember(name.data())) {
    doc.RemoveMember(name.data());
  }

  rapidjson::Value key{};
  key.SetString(name.data(), doc.GetAllocator());

  rapidjson::Value member{};
  member.SetString(value.data(), doc.GetAllocator());

  doc.AddMember(key, member, doc.GetAllocator());

  store_properties(doc);
}
} // namespace utils::properties

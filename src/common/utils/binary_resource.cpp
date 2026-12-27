#include "binary_resource.hpp"

#include <algorithm>
#include <format>
#include <random>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <gsl-lite/gsl-lite.hpp>

namespace utils {
namespace {
using file_handle = nt::handle<-1>;

constexpr std::wstring_view DIRECTORY_PREFIX = L"boiii-resource-";
constexpr size_t RANDOM_WORDS = 4;
constexpr size_t DIGITS_PER_WORD = 8;

constexpr bool is_extraction_directory_name(const std::wstring_view name) {
  return name.size() ==
             DIRECTORY_PREFIX.size() + RANDOM_WORDS * DIGITS_PER_WORD &&
         name.starts_with(DIRECTORY_PREFIX) &&
         std::ranges::all_of(
             name.substr(DIRECTORY_PREFIX.size()), [](const wchar_t c) {
               return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f');
             });
}

static_assert(is_extraction_directory_name(
    L"boiii-resource-0123456789abcdef0123456789abcdef"));
static_assert(!is_extraction_directory_name(
    L"boiii-resource-0123456789abcdef0123456789abcde"));
static_assert(!is_extraction_directory_name(
    L"boiii-resource-0123456789abcdef0123456789abcdef0"));
static_assert(!is_extraction_directory_name(
    L"boiii-resource-0123456789abcdef0123456789abcd\\."));
static_assert(!is_extraction_directory_name(
    L"other-resource-0123456789abcdef0123456789abcdef"));

[[noreturn]] void throw_last_error(const char *message) {
  const DWORD error = GetLastError();
  throw std::runtime_error(std::format("{} (error {})", message, error));
}

std::filesystem::path get_temp_folder() {
  wchar_t path[MAX_PATH + 1] = {0};
  const DWORD length = GetTempPathW(ARRAYSIZE(path), path);
  if (length == 0 || length >= ARRAYSIZE(path)) {
    throw_last_error("Unable to get temp path");
  }

  return path;
}

bool is_plain_directory(const DWORD attributes) {
  return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
         (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

// A loaded DLL can't be deleted, so each run removes what earlier ones left.
// Only touches folders named like ours, and only `file` within them. Failing is
// fine, for example because another instance is still using its copy.
void remove_old_directories(const std::filesystem::path &temp,
                            const std::filesystem::path &file) {
  // Leaves alone a folder that another instance is still about to use
  constexpr uint64_t MIN_AGE = 60ull * 60 * 10'000'000; // an hour, in 100 ns

  const auto to_integer = [](const FILETIME &time) {
    return static_cast<uint64_t>(time.dwHighDateTime) << 32 |
           time.dwLowDateTime;
  };

  FILETIME now{};
  GetSystemTimeAsFileTime(&now);

  const std::filesystem::path pattern =
      temp / (std::wstring(DIRECTORY_PREFIX) + L"*");

  WIN32_FIND_DATAW entry{};
  const HANDLE search = FindFirstFileW(pattern.c_str(), &entry);
  if (search == INVALID_HANDLE_VALUE) {
    return;
  }

  const auto _ = gsl_lite::finally([search] { FindClose(search); });

  do {
    if (!is_extraction_directory_name(entry.cFileName) ||
        !is_plain_directory(entry.dwFileAttributes) ||
        to_integer(entry.ftCreationTime) + MIN_AGE > to_integer(now)) {
      continue;
    }

    const std::filesystem::path directory = temp / entry.cFileName;

    {
      // Opens the folder itself rather than what it may link to, and keeps it
      // from being swapped for a link while its file is deleted
      const file_handle lock = CreateFileW(
          directory.c_str(), FILE_LIST_DIRECTORY,
          FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
          FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);

      BY_HANDLE_FILE_INFORMATION info{};
      if (!lock || GetFileInformationByHandle(lock, &info) == 0 ||
          !is_plain_directory(info.dwFileAttributes)) {
        continue;
      }

      DeleteFileW((directory / file).c_str());
    }

    // Doesn't remove a folder that still has anything in it
    RemoveDirectoryW(directory.c_str());
  } while (FindNextFileW(search, &entry) != 0);
}

std::filesystem::path
create_unique_directory(const std::filesystem::path &temp) {
  // Cryptographically secure on Windows, and throws if it can't be
  std::random_device random{};
  static_assert(sizeof(random()) * 2 == DIGITS_PER_WORD);

  std::wstring name(DIRECTORY_PREFIX);
  for (size_t i = 0; i < RANDOM_WORDS; ++i) {
    name += std::format(L"{:08x}", random());
  }

  std::filesystem::path directory = temp / name;

  // Unlike std::filesystem, fails if the folder exists
  if (CreateDirectoryW(directory.c_str(), nullptr) == 0) {
    throw_last_error("Failed to create temporary folder");
  }

  return directory;
}

void write_new_file(const std::filesystem::path &file,
                    const std::string &data) {
  // CREATE_NEW fails if anything is already there
  const file_handle handle =
      CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                  FILE_ATTRIBUTE_NORMAL, nullptr);
  if (!handle) {
    throw_last_error("Failed to create temporary file");
  }

  DWORD written = 0;
  if (WriteFile(handle, data.data(), static_cast<DWORD>(data.size()), &written,
                nullptr) == 0 ||
      written != data.size()) {
    throw_last_error("Failed to write temporary file");
  }
}

bool has_contents(const HANDLE file, const std::string &data) {
  LARGE_INTEGER size{};
  if (GetFileSizeEx(file, &size) == 0 ||
      std::cmp_not_equal(size.QuadPart, data.size())) {
    return false;
  }

  std::string contents(data.size(), '\0');
  DWORD read = 0;
  return ReadFile(file, contents.data(), static_cast<DWORD>(contents.size()),
                  &read, nullptr) != 0 &&
         read == contents.size() && contents == data;
}

// The real location of an open file, with any links on the way resolved
std::filesystem::path get_final_path(const HANDLE file) {
  constexpr DWORD FLAGS = FILE_NAME_NORMALIZED | VOLUME_NAME_DOS;

  std::wstring path(GetFinalPathNameByHandleW(file, nullptr, 0, FLAGS), L'\0');
  const DWORD length = GetFinalPathNameByHandleW(
      file, path.data(), static_cast<DWORD>(path.size()), FLAGS);
  if (length == 0 || length >= path.size()) {
    throw_last_error("Failed to locate temporary file");
  }
  path.resize(length);

  // \\?\C:\folder -> C:\folder
  constexpr std::wstring_view LONG_PATH_PREFIX = L"\\\\?\\";
  if (path.starts_with(LONG_PATH_PREFIX) &&
      path.find(L':') == LONG_PATH_PREFIX.size() + 1) {
    path.erase(0, LONG_PATH_PREFIX.size());
  }

  return path;
}
} // namespace

binary_resource::binary_resource(const int id, std::string file)
    : filename_(std::move(file)) {
  this->resource_ = nt::load_resource(id);

  if (this->resource_.empty()) {
    throw std::runtime_error("Unable to load resource: " + std::to_string(id));
  }
}

extracted_file binary_resource::extract() const {
  const std::filesystem::path temp = get_temp_folder();
  remove_old_directories(temp, this->filename_);

  const std::filesystem::path file =
      create_unique_directory(temp) / this->filename_;
  write_new_file(file, this->resource_);

  // Windows won't load a DLL that is open for writing, so the file has to be
  // reopened. Not sharing write or delete access means this fails if anyone
  // could still change the file, and nobody can from here on.
  file_handle lock =
      CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (!lock) {
    throw_last_error("Failed to lock temporary file");
  }

  // Checked through the lock, so it holds for as long as the lock does
  if (!has_contents(lock, this->resource_)) {
    throw std::runtime_error("Temporary file was changed by another program");
  }

  // Taken from the lock too, so it can only name the file that was checked
  std::filesystem::path path = get_final_path(lock);
  return {.path = std::move(path), .lock = std::move(lock)};
}

const std::string &binary_resource::get_data() const { return this->resource_; }
} // namespace utils

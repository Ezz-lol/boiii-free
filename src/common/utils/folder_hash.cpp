#include "folder_hash.hpp"

#include <algorithm>
#include <string_view>
#include <unordered_set>

#include <tomcrypt.h>

namespace utils::folder_hash {
namespace {
constexpr size_t BUFFER_SIZE = 1024 * 1024;

class sha256 {
public:
  sha256() { ok_ = sha256_init(&state_) == CRYPT_OK; }

  void add(const void *data, const size_t size) {
    // libtomcrypt takes an unsigned long, 32 bits wide on Windows. Every
    // caller stays below BUFFER_SIZE.
    ok_ = ok_ && size <= BUFFER_SIZE &&
          (size == 0 ||
           sha256_process(&state_, static_cast<const uint8_t *>(data),
                          static_cast<unsigned long>(size)) == CRYPT_OK);
  }

  void add(const uint64_t value) {
    std::array<uint8_t, 8> bytes{};
    for (size_t i = 0; i < bytes.size(); ++i) {
      bytes[i] = static_cast<uint8_t>(value >> (i * 8));
    }
    add(bytes.data(), bytes.size());
  }

  std::optional<digest> finish() {
    digest result{};
    if (!ok_ || sha256_done(&state_, result.data()) != CRYPT_OK) {
      return std::nullopt;
    }
    return result;
  }

private:
  hash_state state_{};
  bool ok_ = false;
};

bool is_reparse_point(const std::filesystem::path &path) {
#ifdef _WIN32
  // Symlinks, junctions, mount points and every other kind of reparse point
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes == INVALID_FILE_ATTRIBUTES ||
         (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
  std::error_code ec;
  return std::filesystem::is_symlink(path, ec) || ec;
#endif
}

// nullopt if the name is not valid Unicode
std::optional<std::string> to_utf8(const std::filesystem::path &name) {
#ifdef _WIN32
  const std::wstring &wide = name.native();
  const int length = static_cast<int>(wide.size());
  const int size =
      WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), length,
                          nullptr, 0, nullptr, nullptr);
  if (size <= 0) {
    return std::nullopt;
  }
  std::string result(static_cast<size_t>(size), '\0');
  if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), length,
                          result.data(), size, nullptr, nullptr) != size) {
    return std::nullopt;
  }
  return result;
#else
  return name.native();
#endif
}

// Windows gives these names a second meaning (another separator, a data stream,
// a name with its end cut off), so what is hashed might not be what is opened
bool is_plain_name(const std::string_view name) {
  return !name.empty() && name.back() != '.' && name.back() != ' ' &&
         std::ranges::all_of(name, [](const char c) {
           const uint8_t byte = static_cast<uint8_t>(c);
           return byte >= 0x20 && byte != 0x7f && c != '\\' && c != '/' &&
                  c != ':';
         });
}

std::string fold_ascii_case(std::string text) {
  for (char &c : text) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return text;
}

struct pending_folder {
  std::filesystem::path path;
  std::string prefix;
};

bool list_one(const pending_folder &current, folder &result,
              std::vector<pending_folder> &pending, std::string &error) {
  std::error_code ec;
  std::filesystem::directory_iterator it(current.path, ec);
  for (; !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
    const std::filesystem::path &path = it->path();
    const std::optional<std::string> name = to_utf8(path.filename());
    if (!name || !is_plain_name(*name)) {
      error = "a name inside '" + current.prefix + "' is not allowed";
      return false;
    }
    const std::string relative = current.prefix + *name;

    if (is_reparse_point(path)) {
      error = "'" + relative + "' is a link or cannot be read";
      return false;
    }
    const std::filesystem::file_status status = it->symlink_status(ec);
    if (ec) {
      break;
    }
    if (std::filesystem::is_directory(status)) {
      pending.push_back({path, relative + "/"});
      continue;
    }
    if (!std::filesystem::is_regular_file(status)) {
      error = "'" + relative + "' is not an ordinary file";
      return false;
    }
    if (result.files.size() >= MAX_FILES) {
      error = "the folder holds too many files";
      return false;
    }

    file_entry entry;
    entry.path = relative;
    entry.size = std::filesystem::file_size(path, ec);
    if (!ec) {
      entry.modified = std::filesystem::last_write_time(path, ec);
    }
    if (ec) {
      break;
    }
    result.total_size += entry.size;
    result.files.push_back(std::move(entry));
  }
  if (ec) {
    error = "'" + current.prefix + "' cannot be read completely";
    return false;
  }
  return true;
}
} // namespace

std::optional<locked_file> locked_file::open(const std::filesystem::path &path,
                                             std::string &error) {
  locked_file result;
  result.path_ = path;
#ifdef _WIN32
  // FILE_SHARE_READ alone: fails while anyone has the file open for writing,
  // and keeps writers, renames and deletes out afterwards
  result.file_ = CreateFileW(
      path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
      FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  BY_HANDLE_FILE_INFORMATION info{};
  if (!result.file_ || GetFileType(result.file_) != FILE_TYPE_DISK ||
      !GetFileInformationByHandle(result.file_, &info) ||
      (info.dwFileAttributes &
       (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) {
    error = "a file is a link, in use for writing or unreadable";
    return std::nullopt;
  }
#else
  std::error_code ec;
  if (!std::filesystem::is_regular_file(
          std::filesystem::symlink_status(path, ec)) ||
      ec) {
    error = "a file is a link or unreadable";
    return std::nullopt;
  }
  result.file_.open(path, std::ios::binary);
  if (!result.file_) {
    error = "a file is unreadable";
    return std::nullopt;
  }
#endif
  return result;
}

std::optional<digest> locked_file::hash(const uint64_t size,
                                        std::string &error) {
  sha256 hasher;
  std::vector<char> buffer(BUFFER_SIZE);
  uint64_t total = 0;
  bool failed = false;

#ifdef _WIN32
  failed = !SetFilePointerEx(file_, LARGE_INTEGER{}, nullptr, FILE_BEGIN);
#else
  file_.clear();
  file_.seekg(0);
#endif

  while (!failed) {
#ifdef _WIN32
    DWORD count = 0;
    failed = !ReadFile(file_, buffer.data(), static_cast<DWORD>(buffer.size()),
                       &count, nullptr);
#else
    file_.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    const size_t count = static_cast<size_t>(file_.gcount());
    failed = file_.bad();
#endif
    if (failed || count == 0) {
      break;
    }
    total += count;
    hasher.add(buffer.data(), count);
  }

  const std::optional<digest> result = hasher.finish();
  if (failed || total != size || !result) {
    error = "a file is unreadable or changed while it was read";
    return std::nullopt;
  }
  return result;
}

std::optional<std::filesystem::path> locked_file::final_path() const {
#ifdef _WIN32
  std::wstring buffer(32768, L'\0');
  const DWORD length = GetFinalPathNameByHandleW(
      file_, buffer.data(), static_cast<DWORD>(buffer.size()),
      FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
  if (length == 0 || length >= buffer.size()) {
    return std::nullopt;
  }
  buffer.resize(length);

  // Plain "C:\..." paths, since not every caller understands the prefix
  constexpr std::wstring_view prefix = L"\\\\?\\";
  constexpr std::wstring_view unc_prefix = L"\\\\?\\UNC\\";
  if (buffer.starts_with(unc_prefix)) {
    return L"\\\\" + buffer.substr(unc_prefix.size());
  }
  if (buffer.starts_with(prefix)) {
    buffer.erase(0, prefix.size());
  }
  return buffer;
#else
  return path_;
#endif
}

std::optional<folder> list(const std::filesystem::path &root,
                           std::string &error) {
  std::error_code ec;
  if (is_reparse_point(root) || !std::filesystem::is_directory(root, ec) ||
      ec) {
    error = "the folder is missing, unreadable or a link";
    return std::nullopt;
  }

  folder result;
  result.root = root;
  std::vector<pending_folder> pending{{root, ""}};
  while (!pending.empty()) {
    const pending_folder current = std::move(pending.back());
    pending.pop_back();
    if (!list_one(current, result, pending, error)) {
      return std::nullopt;
    }
  }

  std::unordered_set<std::string> names;
  for (const file_entry &entry : result.files) {
    if (!names.insert(fold_ascii_case(entry.path)).second) {
      error = "'" + entry.path + "' exists twice, differing only in case";
      return std::nullopt;
    }
  }

  std::ranges::sort(result.files, {}, &file_entry::path);
  return result;
}

bool compute(folder &target, std::string &error) {
  sha256 hasher;
  hasher.add(VERSION_TAG.data(), VERSION_TAG.size());
  hasher.add(static_cast<uint64_t>(target.files.size()));

  for (file_entry &entry : target.files) {
    const std::filesystem::path path =
        target.root / std::filesystem::path(
                          std::u8string(entry.path.begin(), entry.path.end()));
    std::optional<locked_file> file = locked_file::open(path, error);
    const std::optional<digest> hash =
        file ? file->hash(entry.size, error) : std::nullopt;
    if (!hash) {
      error += ": '" + entry.path + "'";
      return false;
    }
    entry.hash = *hash;

    hasher.add(static_cast<uint64_t>(entry.path.size()));
    hasher.add(entry.path.data(), entry.path.size());
    hasher.add(entry.size);
    hasher.add(entry.hash.data(), entry.hash.size());
  }

  const std::optional<digest> hash = hasher.finish();
  if (!hash) {
    error = "SHA-256 failed";
    return false;
  }
  target.hash = *hash;
  return true;
}

std::string to_hex(const digest &hash) {
  constexpr std::string_view digits = "0123456789abcdef";
  std::string result;
  result.reserve(hash.size() * 2);
  for (const uint8_t byte : hash) {
    result += digits[byte >> 4];
    result += digits[byte & 0xf];
  }
  return result;
}
} // namespace utils::folder_hash

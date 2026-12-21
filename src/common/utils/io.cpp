#include "io.hpp"
#include <fstream>
#include <iostream>
#include <limits>
#include <windows.h>

namespace utils::io {
bool remove_file(const std::filesystem::path &file) {
  if (DeleteFileW(file.wstring().data()) != FALSE) {
    return true;
  }

  return GetLastError() == ERROR_FILE_NOT_FOUND;
}

bool remove_directory(const std::filesystem::path &directory,
                      const bool recursive) {
  std::error_code e;
  if (recursive) {
    return std::filesystem::remove_all(directory, e) !=
           static_cast<std::uintmax_t>(-1);
  }

  return std::filesystem::remove(directory, e);
}

bool move_file(const std::filesystem::path &src,
               const std::filesystem::path &target) {
  return MoveFileW(src.wstring().data(), target.wstring().data()) == TRUE;
}

bool file_exists(const std::filesystem::path &file) {
  return std::ifstream(file).good();
}

bool write_file_bytes(const std::filesystem::path &file, const uint8_t *data,
                      size_t size, const bool append) {
  const auto fail = [&file](const std::wstring &reason) {
    OutputDebugStringW((L"[IO] Failed to write file '" + file.wstring() +
                        L"': " + reason + L"\n")
                           .c_str());
    return false;
  };

  if (size >
      static_cast<size_t>((std::numeric_limits<std::streamsize>::max)())) {
    return fail(L"data size exceeds stream limit");
  }
  if (size != 0 && data == nullptr) {
    return fail(L"invalid data buffer");
  }

  if (file.has_parent_path()) {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    if (ec) {
      return fail(L"could not create parent directory, error code: " +
                  std::to_wstring(ec.value()));
    }
  }

  std::ofstream stream(file, std::ios::binary | std::ios::out |
                                 (append ? std::ios::app : std::ios::trunc));
  if (!stream.is_open() || !stream) {
    return fail(L"could not open stream");
  }

  if (size != 0) {
    stream.write(reinterpret_cast<const char *>(data),
                 static_cast<std::streamsize>(size));
    if (!stream) {
      return fail(L"stream write failed");
    }
  }

  stream.flush();
  if (!stream) {
    return fail(L"stream flush failed");
  }

  stream.close();
  if (!stream) {
    return fail(L"stream close failed");
  }

  return true;
}

std::string read_file(const std::filesystem::path &file) {
  std::string data;
  read_file(file, &data);
  return data;
}

bool read_file(const std::filesystem::path &file, std::string *data) {
  if (data != nullptr) {
    data->clear();

    if (file_exists(file)) {
      std::ifstream stream(file, std::ios::binary);
      if (!stream.is_open()) {
        return false;
      }

      stream.seekg(0, std::ios::end);
      const std::streamsize size = stream.tellg();
      stream.seekg(0, std::ios::beg);

      if (size > -1) {
        data->resize(static_cast<std::uint32_t>(size));
        stream.read(data->data(), size);
        stream.close();
        return true;
      }
    }
  }
  return false;
}

std::size_t file_size(const std::filesystem::path &file) {
  if (file_exists(file)) {
    std::ifstream stream(file, std::ios::binary);

    if (stream.good()) {
      stream.seekg(0, std::ios::end);
      return stream.tellg();
    }
  }

  return 0;
}

bool create_directory(const std::filesystem::path &directory) {
  return std::filesystem::create_directories(directory);
}

bool directory_exists(const std::filesystem::path &directory) {
  try {
    return std::filesystem::is_directory(directory) ||
           (std::filesystem::is_symlink(directory) &&
            std::filesystem::is_directory(
                std::filesystem::read_symlink(directory)));
  } catch (...) {
  }

  return false;
}

bool directory_is_empty(const std::filesystem::path &directory) {
  return std::filesystem::is_empty(directory);
}

void copy_folder(const std::filesystem::path &src,
                 const std::filesystem::path &target) {
  std::filesystem::copy(src, target,
                        std::filesystem::copy_options::overwrite_existing |
                            std::filesystem::copy_options::recursive);
}

std::size_t file_size(const std::wstring &file) {
  if (file_exists(file)) {
    std::ifstream stream(file, std::ios::binary);

    if (stream.good()) {
      stream.seekg(0, std::ios::end);
      return stream.tellg();
    }
  }

  return 0;
}

std::vector<std::filesystem::path>
list_files(const std::filesystem::path &directory, const bool recursive,
           const bool include_directories) {
  std::error_code code{};
  std::vector<std::filesystem::path> files;

  if (recursive) {
    for (const std::filesystem::directory_entry &file :
         std::filesystem::recursive_directory_iterator(
             directory,
             std::filesystem::directory_options::skip_permission_denied |
                 std::filesystem::directory_options::follow_directory_symlink,
             code)) {
      if (include_directories || !file.is_directory()) {
        files.push_back(file.path());
      }
    }
  } else {
    for (const std::filesystem::directory_entry &file :
         std::filesystem::directory_iterator(directory, code)) {
      if (include_directories || !file.is_directory()) {
        files.push_back(file.path());
      }
    }
  }

  return files;
}

bool write_file_executable(const std::filesystem::path &file,
                           const std::string &data) {
  HANDLE hFile = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

  if (hFile == INVALID_HANDLE_VALUE) {
    const DWORD error = GetLastError();
    OutputDebugStringW((L"Failed to open file for writing: " + file.wstring() +
                        L", error: " + std::to_wstring(error) + L"\n")
                           .c_str());
    return false;
  }

  DWORD bytesWritten = 0;
  BOOL success = WriteFile(hFile, data.data(), static_cast<DWORD>(data.size()),
                           &bytesWritten, nullptr);

  if (!success || bytesWritten != data.size()) {
    const DWORD error = GetLastError();
    OutputDebugStringW((L"Failed to write file: " + file.wstring() +
                        L", error: " + std::to_wstring(error) + L", written: " +
                        std::to_wstring(bytesWritten) + L"/" +
                        std::to_wstring(data.size()) + L"\n")
                           .c_str());
    CloseHandle(hFile);
    return false;
  }

  CloseHandle(hFile);
  return true;
}
} // namespace utils::io

#include "io.hpp"
#include <fstream>
#include <iostream>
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

bool file_exists(const std::filesystem::path &file) {
  return std::ifstream(file).good();
}

bool write_file_bytes(const std::filesystem::path &file, const uint8_t *data,
                      size_t size, const bool append) {
  if (file.has_parent_path()) {
    const std::filesystem::path parent = file.parent_path();
    utils::io::create_directory(parent);
  }

  std::ofstream stream(file, std::ios::binary | std::ofstream::out |
                                 (append ? std::ofstream::app : 0));

  if (stream.is_open()) {
    stream.write(reinterpret_cast<const char *>(data),
                 static_cast<std::streamsize>(size));
    stream.flush();
    stream.close();
    return true;
  }

  return false;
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
         std::filesystem::recursive_directory_iterator(directory, code)) {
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
} // namespace utils::io

#include <std_include.hpp>

#include "embedded_data.hpp"
#include "file_updater.hpp"
#include "updater.hpp"
#include "updater_ui.hpp"

#include <component/firewall.hpp>

#include <atlbase.h>
#include <netlistmgr.h>

#include <utils/compression.hpp>
#include <utils/cryptography.hpp>
#include <utils/flags.hpp>
#include <utils/http.hpp>
#include <utils/io.hpp>
#include <utils/progress_ui.hpp>
#include <utils/properties.hpp>
#include <utils/string.hpp>

#define UPDATE_SERVER "https://r2.ezz.lol/"
#define UPDATE_SERVER_BACKUP "https://bo3.ezz.lol/"

#define UPDATE_FILE_MAIN UPDATE_SERVER "boiii.json"
#define UPDATE_FOLDER_MAIN UPDATE_SERVER "boiii/"

#define UPDATE_FILE_BETA UPDATE_SERVER "boiii-beta.json"
#define UPDATE_FOLDER_BETA UPDATE_SERVER "boiii/beta/"

#define UPDATE_HOST_BINARY "boiii.exe"

namespace updater {
namespace {
bool is_dedicated_server();

std::string get_selected_version() {
  if (is_dedicated_server()) {
    return utils::flags::has_flag("beta") ? "beta" : "latest";
  }

  const std::optional<std::string> val =
      utils::properties::load("selectedVersion");
  if (val) {
    return *val;
  }
  return "latest";
}

bool should_skip_host_update() {
  return get_selected_version() != "latest" &&
         !(utils::flags::has_flag("beta") && is_dedicated_server());
}

std::string get_update_file() {
  if (get_selected_version() == "beta") {
    return UPDATE_FILE_BETA;
  }
  return UPDATE_FILE_MAIN;
}

const char *get_data_folder() {
  return get_selected_version() == "beta" ? "beta_data" : "data";
}

std::string get_update_folder() {
  if (get_selected_version() == "beta") {
    return UPDATE_FOLDER_BETA;
  }
  return UPDATE_FOLDER_MAIN;
}

std::vector<file_info> parse_file_infos(const std::string &json) {
  rapidjson::Document doc{};
  doc.Parse<rapidjson::kParseIterativeFlag>(json.data(), json.size());

  if (!doc.IsArray()) {
    return {};
  }

  std::vector<file_info> files{};

  for (const auto &element : doc.GetArray()) {
    if (!element.IsArray()) {
      continue;
    }

    auto array = element.GetArray();

    file_info info{};
    info.name.assign(array[0].GetString(), array[0].GetStringLength());
    info.size = array[1].GetInt64();
    info.hash.assign(array[2].GetString(), array[2].GetStringLength());

    files.emplace_back(std::move(info));
  }

  return files;
}

std::string get_cache_buster() {
  return "?" +
         std::to_string(std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count());
}

bool is_connected_to_internet() {
  const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  bool connected = true;
  {
    CComPtr<INetworkListManager> manager;
    VARIANT_BOOL value = VARIANT_TRUE;
    if (SUCCEEDED(manager.CoCreateInstance(CLSID_NetworkListManager)) &&
        SUCCEEDED(manager->get_IsConnectedToInternet(&value))) {
      connected = value == VARIANT_TRUE;
    }
  }
  if (SUCCEEDED(initialized)) {
    CoUninitialize();
  }
  return connected;
}

std::string describe_manifest_failure(const std::string &url) {
  if (!is_connected_to_internet()) {
    return "Couldn't get the file list from the update server " UPDATE_SERVER
           ".\nWindows reports this PC has no internet access. Connect to the "
           "internet, then retry. BOIII only needs it to download its files.";
  }

  utils::http::request_options options{};
  options.timeout_sec = 15;
  const utils::http::response response = utils::http::request(url, options);

  std::string reason;
  if (!response.error.empty()) {
    reason = response.error;
  } else if (response.status != 200) {
    reason = "the server answered with HTTP " + std::to_string(response.status);
  } else {
    reason = "the file list it sent was empty or damaged";
  }

  const std::string failure =
      "Couldn't get the file list from the update server " UPDATE_SERVER " (" +
      reason + ").\n";

  if (firewall::blocks_this_game()) {
    return failure + "Windows Firewall is blocking BOIII. Allow boiii.exe "
                     "in Windows Firewall, then retry.";
  }

  return failure +
         "Your internet works, so something is blocking that address: an "
         "antivirus, VPN, proxy or DNS filter. Allow it or turn the blocker "
         "off for a moment, then retry.";
}

std::vector<file_info> get_file_infos() {
  const std::string url = get_update_file() + get_cache_buster();
  // Don't make an offline start sit through every retry
  std::optional<std::string> json = download(url, {}, 0);
  if (!json && is_connected_to_internet()) {
    json = download(url, {}, 1);
  }
  std::vector<file_info> files =
      json ? parse_file_infos(*json) : std::vector<file_info>{};
  if (files.empty()) {
    throw manifest_unavailable(describe_manifest_failure(url));
  }

  return files;
}

std::string describe_write_failure(const std::filesystem::path &file) {
  std::error_code ec{};
  if (file.has_parent_path()) {
    std::filesystem::create_directories(file.parent_path(), ec);
  }

  const HANDLE handle =
      CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                  FILE_ATTRIBUTE_NORMAL, nullptr);
  const DWORD error = handle == INVALID_HANDLE_VALUE ? GetLastError() : 0;
  if (handle != INVALID_HANDLE_VALUE) {
    CloseHandle(handle);
  }

  switch (error) {
  case ERROR_SHARING_VIOLATION:
  case ERROR_LOCK_VIOLATION:
  case ERROR_USER_MAPPED_FILE:
    return "the file is in use by another program. Close every running "
           "BOIII and Black Ops III window (check Task Manager), then retry";
  case ERROR_ACCESS_DENIED:
    return "Windows denied access to it. The file or folder may be "
           "read-only, or an antivirus or Controlled Folder Access may be "
           "blocking BOIII. Allow BOIII in your antivirus, then retry";
  case ERROR_DISK_FULL:
  case ERROR_HANDLE_DISK_FULL:
    return "the drive is full. Free up some space, then retry";
  case ERROR_PATH_NOT_FOUND:
  case ERROR_DIRECTORY:
    return "its folder couldn't be created";
  case 0:
    return "the file couldn't be written (it may have been locked for a "
           "moment by an antivirus scan). Retry";
  default:
    return "Windows error " + std::to_string(error) + ": " +
           std::system_category().message(static_cast<int>(error));
  }
}

std::string get_hash(const std::string &data) {
  return utils::cryptography::sha1::compute(data, true);
}

const file_info *
find_host_file_info(const std::vector<file_info> &outdated_files) {
  for (const auto &file : outdated_files) {
    if (file.name == UPDATE_HOST_BINARY) {
      return &file;
    }
  }

  return nullptr;
}

size_t get_optimal_concurrent_download_count(const size_t file_count) {
  size_t cores = std::thread::hardware_concurrency();
  cores = (cores * 2) / 3;
  return std::max(1ull, std::min(cores, file_count));
}

bool is_inside_folder(const std::filesystem::path &file,
                      const std::filesystem::path &folder) {
  const std::filesystem::path relative =
      std::filesystem::relative(file, folder);
  const std::filesystem::path::iterator start = relative.begin();
  return start != relative.end() && start->string() != "..";
}

bool is_user_script(const std::filesystem::path &file,
                    const std::filesystem::path &base) {
  return is_inside_folder(file, base / get_data_folder() / "scripts") ||
         is_inside_folder(file, base / get_data_folder() / "custom_scripts");
}

bool is_dedicated_server() {
  return utils::flags::has_flag("dedicated") ||
         (!utils::io::file_exists("BlackOps3.exe") &&
          utils::io::file_exists("BlackOps3_UnrankedDedicatedServer.exe"));
}
} // namespace

std::optional<std::string> download(std::string url,
                                    const std::function<void(size_t)> &callback,
                                    const uint32_t retries) {
  static std::atomic_bool use_backup{false};
  const bool has_backup = url.starts_with(UPDATE_SERVER);
  if (!has_backup || !use_backup) {
    std::optional<std::string> data =
        utils::http::get_data(url, {}, callback, retries);
    if (data || !has_backup) {
      return data;
    }
  }

  url.replace(0, std::string_view(UPDATE_SERVER).size(), UPDATE_SERVER_BACKUP);
  std::optional<std::string> data =
      utils::http::get_data(url, {}, callback, retries);
  if (data) {
    use_backup = true;
  }
  return data;
}

file_updater::file_updater(progress_listener &listener,
                           std::filesystem::path base,
                           std::filesystem::path process_file)
    : listener_(listener), base_(std::move(base)),
      process_file_(std::move(process_file)),
      dead_process_file_(process_file_) {
  this->dead_process_file_.replace_extension(".exe.old");
}

void file_updater::prepare_process_file() const {
  if (this->process_file_.extension() == ".old" && !is_dedicated_server() &&
      !game::is_headless()) {
    utils::progress_ui::show_error(
        "Update Error", "You are running from a backup file (boiii.exe.old). "
                        "Please restore boiii.exe and try again.");
  }

  this->delete_old_process_file();
}

void file_updater::create_config_file_if_not_exists() const {
  char *buffer = nullptr;
  size_t size = 0;

  // Use _dupenv_s instead of getenv
  if (_dupenv_s(&buffer, &size, "LOCALAPPDATA") != 0 || buffer == nullptr) {
    return;
  }

  // Automatically free the buffer when we're done
  std::unique_ptr<char, decltype(&free)> buffer_ptr(buffer, free);

  const auto config_path =
      std::filesystem::path(buffer) / "Activision" / "CoD" / "config.ini";

  std::error_code ec{};
  if (std::filesystem::exists(config_path, ec)) {
    return;
  }

  std::filesystem::create_directories(config_path.parent_path(), ec);
  if (ec) {
    return;
  }

  utils::io::write_file(config_path.string(), std::string(), false);
}

void file_updater::install_embedded_files() const {
  this->create_config_file_if_not_exists();

  const std::vector<file_info> &files = embedded_data::get_files();
  this->remove_retired_files(files);
  for (const file_info &file : this->get_outdated_files(files)) {
    this->write_data_file(file, embedded_data::read_file(file));
  }
}

void file_updater::run() const {
  this->prepare_process_file();
  this->create_config_file_if_not_exists();

  const std::vector<file_info> files = get_file_infos();

  OutputDebugStringA(
      ("Found " + std::to_string(files.size()) + " files in update manifest\n")
          .c_str());

  if (!files.empty()) {
    this->cleanup_directories(files);
  }

  const std::vector<file_info> outdated_files = this->get_outdated_files(files);

  OutputDebugStringA(
      ("Found " + std::to_string(outdated_files.size()) + " outdated files\n")
          .c_str());

  for (const file_info &file : outdated_files) {
    OutputDebugStringA(("  - " + file.name + "\n").c_str());
  }

#ifndef NDEBUG
  const file_info *host_file =
      should_skip_host_update() ? nullptr : find_host_file_info(files);
  if (host_file) {
    std::string data{};
    const std::filesystem::path drive_name =
        this->get_drive_filename(*host_file);
    if (utils::io::read_file(drive_name, &data)) {
      const std::string hash = get_hash(data);
      if (hash != host_file->hash) {
        if (!utils::flags::has_flag("update")) {
          OutputDebugStringA("WARNING: Host binary is outdated but not "
                             "updating in debug build\n");
          OutputDebugStringA(
              "Run with -update flag to enable exe updates in debug mode\n");
        }
      }
    }
  }
#endif

  if (outdated_files.empty()) {
    return;
  }

  this->update_host_binary(outdated_files);

  std::vector<file_info> remaining_files;
  remaining_files.reserve(outdated_files.size());
  for (const file_info &file : outdated_files) {
    if (file.name != UPDATE_HOST_BINARY) {
      remaining_files.emplace_back(file);
    }
  }

  if (!remaining_files.empty()) {
    this->update_files(remaining_files);
  }

  std::this_thread::sleep_for(1s);
}

void file_updater::update_file(const file_info &file) const {
  const auto url = get_update_folder() + file.name + "?" + file.hash;
  OutputDebugStringA(("Downloading: " + file.name + "\n").c_str());

  const auto data = download(url, [&](const size_t progress) {
    this->listener_.file_progress(file, progress);
  });

  if (!data) {
    throw std::runtime_error("Failed to download: " + file.name +
                             " (no data received)");
  }

  if (data->size() != file.size) {
    throw std::runtime_error("Failed to download: " + file.name +
                             " (size mismatch: got " +
                             std::to_string(data->size()) + ", expected " +
                             std::to_string(file.size) + ")");
  }

  if (get_hash(*data) != file.hash) {
    throw std::runtime_error("Failed to download: " + file.name +
                             " (hash mismatch)");
  }

  const auto out_file = this->get_drive_filename(file);
  const bool is_exe =
      file.name.ends_with(".exe") || file.name == UPDATE_HOST_BINARY;

  if (is_exe) {
    OutputDebugStringA(
        ("Writing exe to temp file first: " + out_file.string() + "\n")
            .c_str());

    auto temp_file = out_file;
    const auto temp_extension = temp_file.extension().string() + ".new";
    const auto temp_path = temp_file.replace_extension(temp_extension);

    if (!utils::io::write_file_executable(temp_path, *data)) {
      throw std::runtime_error("Failed to write temp exe: " + file.name +
                               " to " + temp_path.string());
    }

    OutputDebugStringA("Verifying temp exe size and hash...\n");

    std::string verify_data{};
    if (!utils::io::read_file(temp_path, &verify_data)) {
      throw std::runtime_error(
          "Failed to read back temp exe for verification: " +
          temp_path.string());
    }

    if (verify_data.size() != data->size()) {
      throw std::runtime_error("Temp exe size mismatch after write: expected " +
                               std::to_string(data->size()) + ", got " +
                               std::to_string(verify_data.size()));
    }

    if (get_hash(verify_data) != file.hash) {
      throw std::runtime_error("Temp exe hash mismatch after write");
    }

    OutputDebugStringA(
        ("Moving temp exe to final location: " + out_file.string() + "\n")
            .c_str());

    if (!MoveFileExW(temp_path.wstring().c_str(), out_file.wstring().c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
      const DWORD error = GetLastError();
      throw std::runtime_error("Failed to replace exe: " + file.name +
                               " (MoveFileEx failed with error " +
                               std::to_string(error) + ")");
    }

    OutputDebugStringA(
        ("Successfully replaced executable: " + file.name + "\n").c_str());
  } else {
    this->write_data_file(file, *data);
  }
}

void file_updater::write_data_file(const file_info &file,
                                   const std::string &data) const {
  const std::filesystem::path out_file = this->get_drive_filename(file);
  OutputDebugStringA(("Writing to: " + out_file.string() + "\n").c_str());

  if (!utils::io::write_file(out_file, data, false)) {
    throw std::runtime_error("Couldn't save " + out_file.string() + ": " +
                             describe_write_failure(out_file) + ".");
  }

  OutputDebugStringA(("Successfully updated: " + file.name + "\n").c_str());
}

std::vector<file_info>
file_updater::get_outdated_files(const std::vector<file_info> &files) const {
  std::vector<file_info> outdated_files{};

  for (const auto &info : files) {
    if (this->is_outdated_file(info)) {
      outdated_files.emplace_back(info);
    }
  }

  return outdated_files;
}

void file_updater::update_host_binary(
    const std::vector<file_info> &outdated_files) const {
  const auto *host_file = find_host_file_info(outdated_files);
  if (!host_file) {
    return;
  }

  bool process_file_moved = false;
  try {
    OutputDebugStringA("Starting exe update process...\n");
    process_file_moved = this->move_current_process_file();
    if (!process_file_moved) {
      OutputDebugStringA(
          "Exe update skipped because the executable is in use\n");
      return;
    }

    OutputDebugStringA("Waiting for file system to settle...\n");
    std::this_thread::sleep_for(500ms);

    constexpr auto max_retries = 3;
    std::exception_ptr last_exception;

    for (auto i = 0; i < max_retries; ++i) {
      try {
        OutputDebugStringA(("Attempting exe update, attempt " +
                            std::to_string(i + 1) + "/" +
                            std::to_string(max_retries) + "\n")
                               .c_str());
        this->update_files({*host_file});
        OutputDebugStringA("Exe update successful!\n");

        OutputDebugStringA("Verifying final exe file...\n");
        std::string verify_data{};
        if (!utils::io::read_file(this->process_file_, &verify_data)) {
          throw std::runtime_error(
              "Failed to read updated exe for verification");
        }

        if (verify_data.size() != host_file->size) {
          throw std::runtime_error("Updated exe size mismatch: expected " +
                                   std::to_string(host_file->size) + ", got " +
                                   std::to_string(verify_data.size()));
        }

        if (get_hash(verify_data) != host_file->hash) {
          throw std::runtime_error("Updated exe hash mismatch");
        }

        OutputDebugStringA("Final exe verification passed!\n");
        break;
      } catch (...) {
        last_exception = std::current_exception();
        if (i < max_retries - 1) {
          OutputDebugStringA("Exe update failed, retrying...\n");
          std::this_thread::sleep_for(1s);
        } else {
          OutputDebugStringA("Exe update failed after all retries\n");
          std::rethrow_exception(last_exception);
        }
      }
    }
  } catch (...) {
    const auto update_error = std::current_exception();
    OutputDebugStringA("Exe update failed, restoring old file...\n");
    if (process_file_moved &&
        utils::io::file_exists(this->dead_process_file_)) {
      this->restore_current_process_file();
    }

    if (is_dedicated_server() && utils::io::file_exists(this->process_file_)) {
      OutputDebugStringA(
          "Dedicated server exe update skipped; using existing binary\n");
      return;
    }

    std::rethrow_exception(update_error);
  }

  OutputDebugStringA("Exe update complete, preparing to relaunch...\n");

  if (!utils::flags::has_flag("norelaunch")) {
    utils::nt::relaunch_self();
  }

  throw update_cancelled();
}

void file_updater::update_files(
    const std::vector<file_info> &outdated_files) const {
  this->listener_.update_files(outdated_files);

  const auto thread_count =
      get_optimal_concurrent_download_count(outdated_files.size());

  std::vector<std::thread> threads{};
  std::atomic<size_t> current_index{0};

  utils::concurrency::container<std::exception_ptr> exception{};

  for (size_t i = 0; i < thread_count; ++i) {
    threads.emplace_back([&]() {
      while (!exception.access<bool>([](const std::exception_ptr &ptr) {
        return static_cast<bool>(ptr);
      })) {
        const auto index = current_index++;
        if (index >= outdated_files.size()) {
          break;
        }

        try {
          const auto &file = outdated_files[index];
          this->listener_.begin_file(file);
          this->update_file(file);
          this->listener_.end_file(file);
        } catch (...) {
          exception.access(
              [](std::exception_ptr &ptr) { ptr = std::current_exception(); });

          return;
        }
      }
    });
  }

  for (auto &thread : threads) {
    if (thread.joinable()) {
      thread.join();
    }
  }

  exception.access([](const std::exception_ptr &ptr) {
    if (ptr) {
      std::rethrow_exception(ptr);
    }
  });

  this->listener_.done_update();
}

bool file_updater::is_outdated_file(const file_info &file) const {
  if (file.name == UPDATE_HOST_BINARY && should_skip_host_update()) {
    OutputDebugStringA("Skipping host binary update for selected version\n");
    return false;
  }

#ifndef NDEBUG
  if (file.name == UPDATE_HOST_BINARY && !utils::flags::has_flag("update")) {
    OutputDebugStringA("Skipping host binary update in debug build (use "
                       "-update flag to enable)\n");
    return false;
  }
#endif

  std::string data{};
  const auto drive_name = this->get_drive_filename(file);
  if (!utils::io::read_file(drive_name, &data)) {
    OutputDebugStringA(
        ("File not found, marking as outdated: " + file.name + "\n").c_str());
    return true;
  }

  if (data.size() != file.size) {
    OutputDebugStringA(("Size mismatch for " + file.name +
                        ": local=" + std::to_string(data.size()) +
                        ", remote=" + std::to_string(file.size) + "\n")
                           .c_str());
    return true;
  }

  const auto hash = get_hash(data);
  if (hash != file.hash) {
    OutputDebugStringA(("Hash mismatch for " + file.name + "\n").c_str());
    return true;
  }

  return false;
}

std::filesystem::path
file_updater::get_drive_filename(const file_info &file) const {
  if (file.name == UPDATE_HOST_BINARY) {
    return this->process_file_;
  }

  if (file.name.starts_with("data/")) {
    return this->base_ / get_data_folder() / file.name.substr(5);
  }

  return this->base_ / file.name;
}

bool file_updater::move_current_process_file() const {
  OutputDebugStringA(("Moving exe from " + this->process_file_.string() +
                      " to " + this->dead_process_file_.string() + "\n")
                         .c_str());

  DWORD attrs = GetFileAttributesW(this->process_file_.wstring().c_str());
  if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY)) {
    OutputDebugStringA("Removing read-only attribute from exe\n");
    SetFileAttributesW(this->process_file_.wstring().c_str(),
                       attrs & ~FILE_ATTRIBUTE_READONLY);
  }

  for (auto i = 0; i < 5; ++i) {
    if (MoveFileExW(this->process_file_.wstring().c_str(),
                    this->dead_process_file_.wstring().c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH |
                        MOVEFILE_COPY_ALLOWED)) {
      OutputDebugStringA("Successfully moved exe to .old\n");
      return true;
    }

    const DWORD error = GetLastError();
    OutputDebugStringA(("Failed to move exe, attempt " + std::to_string(i + 1) +
                        "/5, error: " + std::to_string(error) + "\n")
                           .c_str());

    if (error == ERROR_SHARING_VIOLATION || error == ERROR_ACCESS_DENIED) {
      return false;
    }

    if (i < 4) {
      std::this_thread::sleep_for(500ms);
    }
  }

  throw std::runtime_error(
      "Failed to move current process file after 5 attempts from " +
      this->process_file_.string() + " to " +
      this->dead_process_file_.string());
}

void file_updater::restore_current_process_file() const {
  OutputDebugStringA(("Restoring exe from " +
                      this->dead_process_file_.string() + " to " +
                      this->process_file_.string() + "\n")
                         .c_str());

  DWORD attrs = GetFileAttributesW(this->dead_process_file_.wstring().c_str());
  if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY)) {
    OutputDebugStringA("Removing read-only attribute from .exe.old\n");
    SetFileAttributesW(this->dead_process_file_.wstring().c_str(),
                       attrs & ~FILE_ATTRIBUTE_READONLY);
  }

  if (!MoveFileExW(this->dead_process_file_.wstring().c_str(),
                   this->process_file_.wstring().c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    const DWORD error = GetLastError();
    throw std::runtime_error("Failed to restore process file from " +
                             this->dead_process_file_.string() + " to " +
                             this->process_file_.string() +
                             " (error: " + std::to_string(error) + ")");
  }

  OutputDebugStringA("Successfully restored exe from .old\n");
}

void file_updater::delete_old_process_file() const {
  OutputDebugStringA(("Attempting to delete old process file: " +
                      this->dead_process_file_.string() + "\n")
                         .c_str());

  for (auto i = 0; i < 4; ++i) {
    utils::io::remove_file(this->dead_process_file_);
    if (!utils::io::file_exists(this->dead_process_file_)) {
      OutputDebugStringA("Successfully deleted old process file\n");
      break;
    }

    OutputDebugStringA(
        ("Failed to delete old process file, retrying (attempt " +
         std::to_string(i + 1) + "/4)...\n")
            .c_str());
    std::this_thread::sleep_for(2s);
  }

  if (utils::io::file_exists(this->dead_process_file_)) {
    OutputDebugStringA(
        "Warning: Could not delete old process file after 4 attempts\n");
  }
}

void file_updater::cleanup_directories(
    const std::vector<file_info> &files) const {
  if (!utils::io::directory_exists(this->base_)) {
    return;
  }

  this->cleanup_root_directory(files);
  this->cleanup_data_directory(files);
}

void file_updater::cleanup_root_directory(
    const std::vector<file_info> &files) const {
  const std::vector<std::filesystem::path> existing_files =
      utils::io::list_files(this->base_);
  for (const auto &file : existing_files) {
    const std::filesystem::path entry =
        std::filesystem::relative(file, this->base_);
    constexpr std::string_view kept_directories[] = {
        "user", "data", "beta_data", "minidumps", "cache", "workshop_previews"};
    if (std::ranges::find(kept_directories, entry.string()) !=
            std::end(kept_directories) &&
        utils::io::directory_exists(file)) {
      continue;
    }

    bool found = false;
    for (const auto &wantedFile : files) {
      if (wantedFile.name == entry) {
        found = true;
        break;
      }
    }

    if (!found) {
      std::error_code code{};
      std::filesystem::remove_all(file, code);
    }
  }
}

std::filesystem::path file_updater::get_installed_list_file() const {
  return this->base_ / "user" /
         (get_selected_version() == "beta" ? "updater_files_beta.txt"
                                           : "updater_files.txt");
}

std::string
file_updater::make_installed_list(const std::vector<file_info> &files) const {
  std::string list;
  for (const file_info &file : files) {
    if (file.name.starts_with("data")) {
      const std::filesystem::path drive_name = this->get_drive_filename(file);
      list +=
          std::filesystem::relative(drive_name, this->base_).generic_string();
    } else {
      list += file.name;
    }
    list += "\n";
  }
  return list;
}

void file_updater::remove_retired_files(
    const std::vector<file_info> &files) const {
  const std::filesystem::path installed_list = this->get_installed_list_file();
  const std::filesystem::path data_folder = this->base_ / get_data_folder();
  const std::string current_list = this->make_installed_list(files);

  std::unordered_set<std::string> current_files;
  for (const std::string &name : utils::string::split(current_list, '\n')) {
    current_files.insert(name);
  }

  for (const std::string &name :
       utils::string::split(utils::io::read_file(installed_list), '\n')) {
    const std::filesystem::path file = this->base_ / name;
    if (!current_files.contains(name) && is_inside_folder(file, data_folder)) {
      utils::io::remove_file(file);
    }
  }

  utils::io::write_file(installed_list, current_list);
}

void file_updater::cleanup_data_directory(
    const std::vector<file_info> &files) const {
  const auto base = std::filesystem::path(this->base_);
  if (!utils::io::directory_exists(base.string())) {
    return;
  }

  const std::filesystem::path installed_list = this->get_installed_list_file();
  std::string installed_data;
  const bool has_installed_list =
      utils::io::read_file(installed_list, &installed_data);
  std::unordered_set<std::string> installed_files;
  for (const std::string &name : utils::string::split(installed_data, '\n')) {
    installed_files.insert(name);
  }

  std::vector<std::filesystem::path> legal_files{};
  legal_files.reserve(files.size());
  for (const auto &file : files) {
    if (file.name.starts_with("data")) {
      legal_files.emplace_back(
          std::filesystem::absolute(this->get_drive_filename(file)));
    }
  }

  const auto existing_files =
      utils::io::list_files(base / get_data_folder(), true);
  for (auto &file : existing_files) {
    const auto is_file = std::filesystem::is_regular_file(file);
    const auto is_folder = std::filesystem::is_directory(file);

    if (is_file || is_folder) {
      bool is_legal = false;

      for (const auto &legal_file : legal_files) {
        if ((is_folder && is_inside_folder(legal_file, file)) ||
            (is_file && legal_file == file)) {
          is_legal = true;
          break;
        }
      }

      if (is_legal) {
        continue;
      }

      if (has_installed_list && is_user_script(file, base) &&
          (is_folder ||
           !installed_files.contains(
               std::filesystem::relative(file, base).generic_string()))) {
        continue;
      }
    }

    std::error_code code{};
    std::filesystem::remove_all(file, code);
  }

  utils::io::write_file(installed_list, this->make_installed_list(files));
}
} // namespace updater

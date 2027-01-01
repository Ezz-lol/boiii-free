#include <std_include.hpp>

#include <curl/curl.h>

#include <loader/component_loader.hpp>
#include <loader/loader.hpp>
#include <loader/startup_trace.hpp>

#include <utils/com.hpp>
#include <utils/cryptography.hpp>
#include <utils/flags.hpp>
#include <utils/hook.hpp>
#include <utils/http.hpp>
#include <utils/io.hpp>
#include <utils/nt.hpp>
#include <utils/progress_ui.hpp>
#include <utils/string.hpp>

#include <steam/steam.hpp>
#include <steam/voice.hpp>

#include "component/foreign_dlls.hpp"
#include "component/updater.hpp"
#include "launcher/html/html_window.hpp"
#include "launcher/launcher.hpp"
#include "updater/updater.hpp"

#include <shlobj.h>
#include <tlhelp32.h>

namespace {
volatile bool g_call_tls_callbacks = false;

DECLSPEC_NORETURN void WINAPI exit_hook(const uint32_t code) {
  startup_trace::write(std::format("Engine requested exit: {}", code));
  component_loader::pre_destroy();
  ExitProcess(code);
}

std::pair<void *, void *> patch_steam_import(const std::string &func,
                                             void *function) {
  static const utils::nt::library game{};

  void *game_entry = game.get_iat_entry("steam_api64.dll", func);
  if (game_entry == nullptr) {
    // throw std::runtime_error("Import '" + func + "' not found!");
    return {nullptr, nullptr};
  }

  utils::hook::set(game_entry, function);
  return {game_entry, game_entry};
}

bool restart_app_if_necessary_stub() {
  startup_trace::write("Engine reached Steam restart check");
  if (steam::get_steam_install_path().empty()) {
    game::show_error("BOIII couldn't find Steam on this PC.\n\n"
                     "If Steam is already installed, start it once and then "
                     "open BOIII again. Otherwise, please install Steam.",
                     "Steam not found");
    ShellExecuteA(nullptr, "open", "https://store.steampowered.com/about/",
                  nullptr, nullptr, SW_SHOWNORMAL);
    TerminateProcess(GetCurrentProcess(), 1);
  }

  patch_steam_import("SteamAPI_Shutdown", steam::SteamAPI_Shutdown);

  game::trace("Executing component post_unpack");
  component_loader::post_unpack();
  game::trace("Executing component post_unpack");
  return steam::SteamAPI_RestartAppIfNecessary();
}

BOOL set_process_dpi_aware_stub() {
  startup_trace::write("Engine reached DPI initialization");
  component_loader::post_unpack();
  return SetProcessDPIAware();
}

void patch_imports() {
  patch_steam_import("SteamAPI_RegisterCallback",
                     steam::SteamAPI_RegisterCallback);
  patch_steam_import("SteamAPI_RegisterCallResult",
                     steam::SteamAPI_RegisterCallResult);
  patch_steam_import("SteamGameServer_Shutdown",
                     steam::SteamGameServer_Shutdown);
  patch_steam_import("SteamGameServer_RunCallbacks",
                     steam::SteamGameServer_RunCallbacks);
  patch_steam_import("SteamGameServer_GetHSteamPipe",
                     steam::SteamGameServer_GetHSteamPipe);
  patch_steam_import("SteamGameServer_GetHSteamUser",
                     steam::SteamGameServer_GetHSteamUser);
  patch_steam_import("SteamInternal_GameServer_Init",
                     steam::SteamInternal_GameServer_Init);
  patch_steam_import("SteamAPI_UnregisterCallResult",
                     steam::SteamAPI_UnregisterCallResult);
  patch_steam_import("SteamAPI_UnregisterCallback",
                     steam::SteamAPI_UnregisterCallback);
  patch_steam_import("SteamAPI_RunCallbacks", steam::SteamAPI_RunCallbacks);
  patch_steam_import("SteamInternal_CreateInterface",
                     steam::SteamInternal_CreateInterface);
  patch_steam_import("SteamAPI_GetHSteamUser", steam::SteamAPI_GetHSteamUser);
  patch_steam_import("SteamAPI_GetHSteamPipe", steam::SteamAPI_GetHSteamPipe);
  patch_steam_import("SteamAPI_Init", steam::SteamAPI_Init);
  // patch_steam_import("SteamAPI_Shutdown", steam::SteamAPI_Shutdown);
  patch_steam_import("SteamAPI_RestartAppIfNecessary",
                     restart_app_if_necessary_stub);

  const utils::nt::library game{};
  utils::hook::set(game.get_iat_entry("kernel32.dll", "ExitProcess"),
                   exit_hook);
  utils::hook::set(game.get_iat_entry("user32.dll", "SetProcessDPIAware"),
                   set_process_dpi_aware_stub);
}

void remove_crash_file() {
  const utils::nt::library game{};
  const std::filesystem::path game_file = game.get_path();
  std::filesystem::path game_path = std::filesystem::path(game_file);
  game_path.replace_extension(".start");

  utils::io::remove_file(game_path);
}

struct patch_install_cancelled : std::exception {};

constexpr uint32_t SUPPORTED_CLIENT_CHECKSUM = 0x6531394;

constexpr const char SUPPORTED_CLIENT_PATCH_URL[] =
    "https://archive.org/download/black-ops-3_20260926/BlackOps3.exe";
constexpr const char BACKUP_SUPPORTED_CLIENT_PATCH_URL[] =
    "https://archive.org/download/black-ops-3_20260927/BlackOps3.exe";
constexpr const char SUPPORTED_CLIENT_PATCH_SHA1[] =
    "9D03F81086112113BFB1DD22B8538B9398AC3B9B";

enum class client_binary_state : uint8_t {
  supported,
  incompatible,
  unreadable,
};

std::optional<uint32_t> get_pe_checksum(const std::filesystem::path &file) {
  std::ifstream stream(file, std::ios::binary);
  if (stream.is_open()) {
    IMAGE_DOS_HEADER dos_header{};
    stream.read(reinterpret_cast<char *>(&dos_header), sizeof(dos_header));
    if (stream && dos_header.e_magic == IMAGE_DOS_SIGNATURE) {
      stream.seekg(dos_header.e_lfanew, std::ios::beg);

      uint32_t signature = 0;
      stream.read(reinterpret_cast<char *>(&signature), sizeof(signature));
      if (stream && signature == IMAGE_NT_SIGNATURE) {
        IMAGE_FILE_HEADER file_header{};
        stream.read(reinterpret_cast<char *>(&file_header),
                    sizeof(file_header));
        if (stream) {
          WORD optional_magic = 0;
          stream.read(reinterpret_cast<char *>(&optional_magic),
                      sizeof(optional_magic));
          if (stream) {
            stream.seekg(-static_cast<std::streamoff>(sizeof(optional_magic)),
                         std::ios::cur);

            if (optional_magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
              IMAGE_OPTIONAL_HEADER64 optional_header{};
              stream.read(reinterpret_cast<char *>(&optional_header),
                          sizeof(optional_header));
              if (stream) {
                return optional_header.CheckSum;
              }
            }

            if (optional_magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
              IMAGE_OPTIONAL_HEADER32 optional_header{};
              stream.read(reinterpret_cast<char *>(&optional_header),
                          sizeof(optional_header));
              if (stream) {
                return optional_header.CheckSum;
              }
            }
          }
        }
      }
    }
  }

  return std::nullopt;
}

bool has_expected_client_patch_hash(const std::filesystem::path &file) {
  std::ifstream stream(file, std::ios::binary);
  return stream.is_open() && utils::cryptography::sha1::compute(stream, true) ==
                                 SUPPORTED_CLIENT_PATCH_SHA1;
}

client_binary_state
classify_client_binary(const std::filesystem::path &client_binary) {
  const std::optional<uint32_t> checksum = get_pe_checksum(client_binary);
  if (!checksum.has_value()) {
    return client_binary_state::unreadable;
  }

  if (*checksum == SUPPORTED_CLIENT_CHECKSUM) {
    return client_binary_state::supported;
  }

  return client_binary_state::incompatible;
}

std::vector<uint32_t> get_running_client_binary_process_ids() {
  std::vector<uint32_t> pids{};
  const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot == INVALID_HANDLE_VALUE) {
    return pids;
  }

  auto _ = gsl_lite::finally([&]() { CloseHandle(snapshot); });

  PROCESSENTRY32W process_entry{};
  process_entry.dwSize = sizeof(process_entry);
  const DWORD self_pid = GetCurrentProcessId();

  if (Process32FirstW(snapshot, &process_entry) != 0) {
    while (Process32NextW(snapshot, &process_entry) != 0) {
      if (process_entry.th32ProcessID != self_pid &&
          _wcsicmp(process_entry.szExeFile, L"BlackOps3.exe") == 0) {
        pids.emplace_back(process_entry.th32ProcessID);
      }
    };
  }

  return pids;
}

bool is_client_binary_process_running() {
  return !get_running_client_binary_process_ids().empty();
}

void close_running_client_binary_processes() {
  const std::vector<uint32_t> pids = get_running_client_binary_process_ids();
  for (const uint32_t pid : pids) {
    const HANDLE process =
        OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
    if (process == nullptr) {
      throw std::runtime_error(
          "Failed to access the running BlackOps3.exe process before "
          "installing the patch.");
    }

    auto _ = gsl_lite::finally([&]() { CloseHandle(process); });

    if (TerminateProcess(process, 0) == 0) {
      const DWORD error = GetLastError();
      throw std::runtime_error(
          std::string("Failed to close the running BlackOps3.exe process "
                      "before installing the patch (error ") +
          std::to_string(error) + ").");
    }

    const DWORD wait_result = WaitForSingleObject(process, 15000);
    if (wait_result != WAIT_OBJECT_0) {
      throw std::runtime_error(
          "BlackOps3.exe did not close in time for the patch install.");
    }
  }
}

constexpr const char MANUAL_CLIENT_PATCH_MESSAGE[] =
    "Incompatible game version detected:\n"
    "The installed BlackOps3.exe version is not compatible with this "
    "BOIII build.\n"
    "This usually happens because Black Ops 3 was updated and BOIII "
    "needs the older compatible BlackOps3.exe version.\n"
    "To fix this, download the compatible BlackOps3.exe and replace the "
    "one in your game directory.\n"
    "You can find a download link under Settings => Patches.";

std::string get_client_patch_prompt_message(const client_binary_state /*state*/,
                                            const bool close_running_game) {
  const char *close_message =
      close_running_game
          ? "\n\nBlack Ops 3 is already running. BOIII will close it when "
            "the patch is ready, then continue launch."
          : "";

  return std::string(
             "The installed BlackOps3.exe version is not compatible with "
             "this BOIII build.\n\n"
             "This usually means Black Ops 3 was updated and BOIII needs "
             "the older compatible BlackOps3.exe version.\n\n"
             "BOIII can download and install the compatible BlackOps3.exe "
             "automatically before launch.") +
         close_message +
         "\n\nPress OK to download or cancel to attempt to proceed with "
         "current BlackOps3.exe.";
}

bool prompt_to_install_client_patch(const client_binary_state state,
                                    const bool close_running_game) {
  return !game::is_headless() &&
         MessageBoxA(
             nullptr,
             get_client_patch_prompt_message(state, close_running_game).c_str(),
             "BOIII Patch Installer",
             MB_OKCANCEL | MB_ICONQUESTION | MB_SETFOREGROUND | MB_TOPMOST) ==
             IDOK;
}

std::string format_download_size(const size_t bytes) {
  const double kilobytes = static_cast<double>(bytes) / 1024.0;
  const double megabytes = kilobytes / 1024.0;
  const double gigabytes = megabytes / 1024.0;

  if (gigabytes >= 1.0) {
    return std::format("{:.2f} GB", gigabytes);
  }
  if (megabytes >= 1.0) {
    return std::format("{:.2f} MB", megabytes);
  }
  if (kilobytes >= 1.0) {
    return std::format("{:.2f} KB", kilobytes);
  }
  return std::format("{} B", bytes);
}

void install_supported_client_binary(
    const std::string_view &url, const std::filesystem::path &client_binary,
    const bool allow_close_running_client_binary) {
  utils::progress_ui progress(false);
  progress.set_title("BOIII Patch Installer");
  progress.set_line(1, "Downloading compatible BlackOps3.exe...");
  progress.set_line(2, "Preparing download...");
  progress.show(true);

  const std::filesystem::path temp_binary =
      std::filesystem::path(client_binary.string() + ".boiii_download");
  const std::filesystem::path backup_binary =
      std::filesystem::path(client_binary.string() + ".boiii_backup");

  auto cleanup_temp =
      gsl_lite::finally([&]() { utils::io::remove_file(temp_binary); });

  std::ofstream temp_stream(temp_binary, std::ios::binary | std::ios::trunc);
  if (!temp_stream.is_open()) {
    throw std::runtime_error("Failed to create the temporary patch file in "
                             "your game directory.");
  }

  std::chrono::steady_clock::time_point last_progress_update =
      std::chrono::steady_clock::time_point{};
  bool has_total_size = false;
  size_t latest_total_size = 0;
  const int32_t curl_code = utils::http::get_data_stream(
      url, {},
      [&](const size_t downloaded, const size_t total_size) {
        if (progress.is_cancelled()) {
          throw patch_install_cancelled{};
        }

        latest_total_size = total_size;

        const std::chrono::steady_clock::time_point now =
            std::chrono::steady_clock::now();
        if (last_progress_update == std::chrono::steady_clock::time_point{} ||
            (now - last_progress_update) >= 125ms) {
          if (total_size > 0) {
            if (!has_total_size) {
              progress.set_marquee(false);
              has_total_size = true;
            }

            progress.set_progress(downloaded, total_size);
            progress.set_line(2, "Downloaded " +
                                     format_download_size(downloaded) + " / " +
                                     format_download_size(total_size));
          } else {
            progress.set_line(2,
                              "Downloaded " + format_download_size(downloaded));
          }

          last_progress_update = now;
        }
      },
      [&](const char *data, const size_t size) {
        temp_stream.write(data, static_cast<std::streamsize>(size));
        if (!temp_stream || !temp_stream.is_open()) {
          throw std::runtime_error(
              "Failed while writing the downloaded BlackOps3.exe patch.");
        }
      });

  temp_stream.flush();
  temp_stream.close();

  if (progress.is_cancelled()) {
    throw patch_install_cancelled{};
  }

  if (curl_code != CURLE_OK) {
    throw std::runtime_error("Failed to download the compatible BlackOps3.exe "
                             "patch. Please try again later.");
  }

  progress.set_marquee(false);
  progress.set_progress(latest_total_size > 0 ? latest_total_size : 1,
                        latest_total_size > 0 ? latest_total_size : 1);
  progress.set_line(1, "Verifying downloaded BlackOps3.exe...");
  progress.set_line(2, temp_binary.filename().string());

  const std::optional<uint32_t> downloaded_checksum =
      get_pe_checksum(temp_binary);
  if (!has_expected_client_patch_hash(temp_binary) || !downloaded_checksum ||
      *downloaded_checksum != SUPPORTED_CLIENT_CHECKSUM) {
    throw std::runtime_error(
        "The downloaded BlackOps3.exe patch did not match the BOIII-"
        "compatible version that this build expects.");
  }

  if (is_client_binary_process_running()) {
    if (!allow_close_running_client_binary) {
      throw std::runtime_error(
          "Black Ops 3 is still running, so BOIII cannot replace "
          "BlackOps3.exe.");
    }

    progress.set_line(1, "Closing running BlackOps3.exe...");
    progress.set_line(2, "Waiting for Black Ops 3 to exit...");
    close_running_client_binary_processes();
  }

  utils::io::remove_file(backup_binary);
  const bool moved_original = MoveFileExW(
      client_binary.wstring().c_str(), backup_binary.wstring().c_str(),
      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
  if (!moved_original) {
    throw std::runtime_error("Failed to move your current BlackOps3.exe out of "
                             "the way before installing the patch.");
  }

  bool installed = false;
  const auto restore_backup = gsl_lite::finally([&]() {
    if (!installed) {
      MoveFileExW(backup_binary.wstring().c_str(),
                  client_binary.wstring().c_str(),
                  MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
  });

  progress.set_line(1, "Replacing BlackOps3.exe...");
  progress.set_line(2, client_binary.string());

  if (MoveFileExW(temp_binary.wstring().c_str(),
                  client_binary.wstring().c_str(),
                  MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == 0) {
    throw std::runtime_error(
        "Failed to replace BlackOps3.exe with the downloaded patch.");
  }

  const client_binary_state installed_state =
      classify_client_binary(client_binary);
  if (installed_state != client_binary_state::supported) {
    throw std::runtime_error("BlackOps3.exe was replaced, but the new file is "
                             "still not compatible with this BOIII build.");
  }

  installed = true;
  utils::io::remove_file(backup_binary);

  progress.set_line(1, "BlackOps3.exe updated successfully.");
  progress.set_line(2, "Continuing launch...");
  std::this_thread::sleep_for(350ms);
}

void ensure_compatible_client_binary(
    const std::filesystem::path &client_binary) {
  const client_binary_state state = classify_client_binary(client_binary);
  switch (state) {
  case client_binary_state::incompatible: {
    const bool close_running_game = is_client_binary_process_running();
    if (prompt_to_install_client_patch(state, close_running_game)) {
      try {
        install_supported_client_binary(SUPPORTED_CLIENT_PATCH_URL,
                                        client_binary, close_running_game);
      } catch (...) {
        install_supported_client_binary(BACKUP_SUPPORTED_CLIENT_PATCH_URL,
                                        client_binary, close_running_game);
      }
    }
    break;
  }
  default: {
    break;
  }
  }
}

PIMAGE_TLS_CALLBACK *get_tls_callbacks() {
  const utils::nt::library game{};
  const IMAGE_DATA_DIRECTORY &entry =
      game.get_optional_header()->DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS];
  if (entry.VirtualAddress != 0u && entry.Size != 0u) {
    const IMAGE_TLS_DIRECTORY *tls_dir =
        reinterpret_cast<IMAGE_TLS_DIRECTORY *>(game.get_ptr() +
                                                entry.VirtualAddress);
    return reinterpret_cast<PIMAGE_TLS_CALLBACK *>(tls_dir->AddressOfCallBacks);
  }
  return nullptr;
}

void run_tls_callbacks(const uint32_t reason) {
  if (g_call_tls_callbacks) {
    PIMAGE_TLS_CALLBACK *callback = get_tls_callbacks();
    while (callback != nullptr && *callback != nullptr) {
      (*callback)(GetModuleHandleA(nullptr), reason, nullptr);
      ++callback;
    }
  }
}

[[maybe_unused]] thread_local struct tls_runner {
  tls_runner() { run_tls_callbacks(DLL_THREAD_ATTACH); }

  ~tls_runner() { run_tls_callbacks(DLL_THREAD_DETACH); }
} tls_runner;

FARPROC load_process(const std::string &procname) {
  const utils::nt::library proc = loader::load_binary(procname);

  PEB *const peb = reinterpret_cast<PEB *const>(__readgsqword(0x60));
  peb->Reserved3[1] = proc.get_ptr();
  static_assert(offsetof(PEB, Reserved3[1]) == 0x10);

  return reinterpret_cast<FARPROC>(proc.get_ptr() +
                                   proc.get_relative_entry_point());
}

bool handle_process_runner() {
  const char *const command = "-proc ";
  const char *parent_proc = strstr(GetCommandLineA(), command);

  if (parent_proc != nullptr) {
    const uint32_t pid =
        static_cast<uint32_t>(atoi(parent_proc + strlen(command)));
    const utils::nt::handle<> process_handle =
        OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (process_handle) {
      WaitForSingleObject(process_handle, INFINITE);
    }

    return true;
  }

  return false;
}

void enable_dpi_awareness() {
  const utils::nt::library user32{"user32.dll"};

  {
    BOOL(WINAPI * set_dpi)(DPI_AWARENESS_CONTEXT) =
        user32 ? user32.get_proc<BOOL(WINAPI *)(DPI_AWARENESS_CONTEXT)>(
                     "SetProcessDpiAwarenessContext")
               : nullptr;
    if (set_dpi != nullptr) {
      set_dpi(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
      return;
    }
  }

  {
    const utils::nt::library shcore{"shcore.dll"};
    HRESULT(WINAPI * set_dpi)(PROCESS_DPI_AWARENESS) =
        shcore ? shcore.get_proc<HRESULT(WINAPI *)(PROCESS_DPI_AWARENESS)>(
                     "SetProcessDpiAwareness")
               : nullptr;
    if (set_dpi != nullptr) {
      set_dpi(PROCESS_PER_MONITOR_DPI_AWARE);
      return;
    }
  }

  {
    BOOL(WINAPI * set_dpi)() =
        user32 ? user32.get_proc<BOOL(WINAPI *)()>("SetProcessDPIAware")
               : nullptr;
    if (set_dpi != nullptr) {
      set_dpi();
    }
  }
}

void trigger_high_performance_gpu_switch() {
  // Make sure to link D3D11, as this might trigger high performance GPU
  [[maybe_unused]] static volatile PFN_D3D11_CREATE_DEVICE _ =
      &D3D11CreateDevice;

  const utils::nt::registry_key key = utils::nt::open_or_create_registry_key(
      HKEY_CURRENT_USER, R"(Software\Microsoft\DirectX\UserGpuPreferences)");
  if (key) {

    const utils::nt::library self = utils::nt::library::get_by_address(
        &trigger_high_performance_gpu_switch);
    const std::wstring path = self.get_path().make_preferred().wstring();

    if (RegQueryValueExW(key, path.data(), nullptr, nullptr, nullptr,
                         nullptr) == ERROR_FILE_NOT_FOUND) {
      const std::wstring data = L"GpuPreference=2;";
      RegSetValueExW(key, self.get_path().make_preferred().wstring().data(), 0,
                     REG_SZ, reinterpret_cast<const BYTE *>(data.data()),
                     static_cast<uint32_t>((data.size() + 1u) * 2));
    }
  }
}

void validate_non_network_share() {
  const utils::nt::library self =
      utils::nt::library::get_by_address(&validate_non_network_share);
  const std::filesystem::path path = self.get_path().make_preferred();
  const std::wstring wpath = path.wstring();
  if (wpath.size() >= 2 && wpath[0] == L'\\' && wpath[1] == L'\\') {
    throw std::runtime_error("You seem to be using a network share:\n\n" +
                             path.string() +
                             "\n\nNetwork shares are not supported!");
  }
}

std::filesystem::path get_game_path_file() {
  return game::get_appdata_path() / "user" / "game_path.txt";
}

std::filesystem::path utf8_path(const std::string &path) {
  return std::u8string(path.begin(), path.end());
}

bool is_valid_game_folder(const std::filesystem::path &folder) {
  std::error_code ec;
  return std::filesystem::is_regular_file(folder / "BlackOps3.exe", ec) ||
         std::filesystem::is_regular_file(
             folder / "BlackOps3_UnrankedDedicatedServer.exe", ec);
}

std::filesystem::path find_steam_game_path() {
  constexpr std::string_view DEFAULT_PATH =
      "C:\\Program Files (x86)\\Steam\\steamapps\\common\\Call of Duty Black "
      "Ops III";
  if (is_valid_game_folder(DEFAULT_PATH)) {
    return DEFAULT_PATH;
  }

  const auto steam_path = steam::get_steam_install_path();
  if (!steam_path.empty()) {
    const auto steamapps =
        steam_path / "steamapps" / "common" / "Call of Duty Black Ops III";
    if (is_valid_game_folder(steamapps)) {
      return steamapps;
    }

    const auto vdf_path = steam_path / "steamapps" / "libraryfolders.vdf";
    std::string vdf_data;
    if (utils::io::read_file(vdf_path, &vdf_data)) {
      std::istringstream stream(vdf_data);
      std::string line;
      while (std::getline(stream, line)) {
        size_t pos = line.find("\"path\"");
        if (pos != std::string::npos) {

          size_t first_quote = line.find('"', pos + 6);
          size_t last_quote = line.rfind('"');
          if (first_quote != std::string::npos && last_quote > first_quote) {

            std::string lib_path =
                line.substr(first_quote + 1, last_quote - first_quote - 1);
            lib_path = utils::string::replace(lib_path, "\\\\", "\\");
            try {
              const auto library_path = utf8_path(lib_path);
              const auto game_folder = library_path / "steamapps" / "common" /
                                       "Call of Duty Black Ops III";
              if (is_valid_game_folder(game_folder)) {
                return game_folder;
              }
            } catch (const std::system_error &) {
              game::trace("[Steam] Invalid library path in libraryfolders.vdf");
            }
          }
        }
      }
    }
  }

  const DWORD drives = GetLogicalDrives();
  for (char letter = 'A'; letter <= 'Z'; ++letter) {
    if (!(drives & (1u << (letter - 'A'))))
      continue;
    const std::string root = std::string(1, letter) + ":\\";
    if (GetDriveTypeA(root.c_str()) != DRIVE_FIXED)
      continue;
    for (const char *relative :
         {"SteamLibrary\\steamapps\\common\\Call of Duty Black Ops III",
          "Steam\\steamapps\\common\\Call of Duty Black Ops III",
          "Program Files (x86)\\Steam\\steamapps\\common\\Call of Duty Black "
          "Ops III",
          "Program Files\\Steam\\steamapps\\common\\Call of Duty Black Ops III",
          "Games\\SteamLibrary\\steamapps\\common\\Call of Duty Black Ops III",
          "Games\\Call of Duty Black Ops III", "Call of Duty Black Ops III"}) {
      const std::filesystem::path candidate =
          std::filesystem::path(root) / relative;
      if (is_valid_game_folder(candidate))
        return candidate;
    }
  }

  return {};
}

bool resolve_game_path() {
  const std::filesystem::path path_file = get_game_path_file();
  std::wstring reason =
      L"BlackOps3.exe isn't in the folder BOIII was started from:\n" +
      std::filesystem::current_path().wstring();

  if (is_valid_game_folder(".") &&
      game::set_game_path(std::filesystem::current_path())) {
    const std::u8string utf8 = game::get_game_path().u8string();
    std::error_code ec;
    std::filesystem::create_directories(path_file.parent_path(), ec);
    utils::io::write_file(path_file, std::string(utf8.begin(), utf8.end()));
    return true;
  }

  {
    std::string stored_path;
    if (utils::io::read_file(path_file, &stored_path) && !stored_path.empty()) {
      while (!stored_path.empty() &&
             (stored_path.back() == '\n' || stored_path.back() == '\r' ||
              stored_path.back() == ' ')) {
        stored_path.pop_back();
      }

      if (is_valid_game_folder(utf8_path(stored_path)) &&
          game::set_game_path(utf8_path(stored_path))) {
        return true;
      }
      reason += L"\n\nThe saved game folder no longer has it:\n" +
                utf8_path(stored_path).wstring();
    }
  }

  {
    const auto steam_game = find_steam_game_path();
    if (!steam_game.empty()) {
      std::error_code ec;
      std::filesystem::create_directories(path_file.parent_path(), ec);
      if (game::set_game_path(steam_game)) {
        const std::u8string utf8 = game::get_game_path().u8string();
        utils::io::write_file(path_file, std::string(utf8.begin(), utf8.end()));
        return true;
      }
    }
  }

  bool path_set = false;

  html_window setup_window("BOIII - Game Setup", 640, 560,
                           WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU);

  std::mutex setup_folder_mutex;
  std::string setup_folder_result;
  std::atomic<bool> setup_folder_busy{false};
  std::atomic<bool> setup_folder_done{false};

  setup_window.get_html_frame()->register_callback(
      "openFolderPicker",
      [&setup_folder_busy, &setup_folder_done, &setup_folder_mutex,
       &setup_folder_result, &path_set, &setup_window, &path_file](
          const std::vector<html_argument> & /*params*/) -> CComVariant {
        if (setup_folder_busy.exchange(true)) {
          return {"busy"};
        }
        setup_folder_done = false;
        {
          std::scoped_lock lock(setup_folder_mutex);
          setup_folder_result.clear();
        }
        std::thread([&setup_folder_busy, &setup_folder_done,
                     &setup_folder_mutex, &setup_folder_result, &path_set,
                     &setup_window, &path_file]() {
          CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
          std::string selected;
          try {
            IFileOpenDialog *pfd = nullptr;
            HRESULT hr =
                CoCreateInstance(CLSID_FileOpenDialog, nullptr,
                                 CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pfd));
            if (SUCCEEDED(hr) && pfd) {
              unsigned long opts = 0;
              pfd->GetOptions(&opts);
              pfd->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
              pfd->SetTitle(L"Select your Black Ops 3 installation folder");

              hr = pfd->Show(nullptr);
              if (SUCCEEDED(hr)) {
                IShellItem *psi = nullptr;
                if (SUCCEEDED(pfd->GetResult(&psi))) {
                  LPWSTR path_buf = nullptr;
                  if (SUCCEEDED(
                          psi->GetDisplayName(SIGDN_FILESYSPATH, &path_buf)) &&
                      path_buf) {
                    const std::wstring wp(path_buf);
                    const int len =
                        WideCharToMultiByte(CP_UTF8, 0, wp.c_str(), -1, nullptr,
                                            0, nullptr, nullptr);
                    if (len > 0) {
                      selected.resize(len - 1);
                      WideCharToMultiByte(CP_UTF8, 0, wp.c_str(), -1,
                                          selected.data(), len, nullptr,
                                          nullptr);
                    }
                    CoTaskMemFree(path_buf);
                  }
                  psi->Release();
                }
              }
              pfd->Release();
            }
          } catch (...) {
          }

          if (!selected.empty()) {
            if (!is_valid_game_folder(utf8_path(selected)) ||
                !game::set_game_path(utf8_path(selected))) {
              std::scoped_lock lock(setup_folder_mutex);
              setup_folder_result = "invalid";
            } else {
              std::error_code ec;
              std::filesystem::create_directories(path_file.parent_path(), ec);
              utils::io::write_file(path_file, selected);
              path_set = true;
              {
                std::scoped_lock lock(setup_folder_mutex);
                setup_folder_result = selected;
              }
              PostMessage(static_cast<HWND>(*setup_window.get_window()),
                          WM_CLOSE, 0, 0);
            }
          } else {
            std::scoped_lock lock(setup_folder_mutex);
            setup_folder_result = "cancelled";
          }
          CoUninitialize();
          setup_folder_done = true;
          setup_folder_busy = false;
        }).detach();
        return {"ok"};
      });

  setup_window.get_html_frame()->register_callback(
      "getSetupReason",
      [&reason](const std::vector<html_argument> & /*params*/) -> CComVariant {
        return {reason.c_str()};
      });

  setup_window.get_html_frame()->register_callback(
      "setGamePath",
      [&path_set, &setup_window,
       &path_file](const std::vector<html_argument> &params) -> CComVariant {
        if (params.empty() || !params[0].is_string())
          return {"invalid"};
        std::string selected = params[0].get_string();
        utils::string::trim(selected);
        if (selected.size() >= 2 && selected.front() == '"' &&
            selected.back() == '"')
          selected = selected.substr(1, selected.size() - 2);
        if (selected.empty() || !is_valid_game_folder(utf8_path(selected)) ||
            !game::set_game_path(utf8_path(selected)))
          return {"invalid"};
        std::error_code ec;
        std::filesystem::create_directories(path_file.parent_path(), ec);
        utils::io::write_file(path_file, selected);
        path_set = true;
        PostMessage(static_cast<HWND>(*setup_window.get_window()), WM_CLOSE, 0,
                    0);
        return {"ok"};
      });

  setup_window.get_html_frame()->register_callback(
      "getFolderPickerResult",
      [&setup_folder_done, &setup_folder_mutex, &setup_folder_result](
          const std::vector<html_argument> & /*params*/) -> CComVariant {
        if (!setup_folder_done.load()) {
          return {"pending"};
        }
        std::scoped_lock lock(setup_folder_mutex);
        return {setup_folder_result.c_str()};
      });

  setup_window.get_html_frame()->load_html(R"html(
<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<meta http-equiv="X-UA-Compatible" content="IE=edge">
<style>
* { margin: 0; padding: 0; box-sizing: border-box; }
html, body { height: 100%; overflow: hidden; }
body {
	display: flex; flex-direction: column; justify-content: center;
	padding: 28px 34px; color: #f4f4f5; cursor: default;
	font-family: "Segoe UI", "Noto Sans", "Liberation Sans", "DejaVu Sans", Tahoma, Arial, sans-serif;
	background: #0b0b0d;
	background: radial-gradient(circle at 85% 0%, rgba(249,115,22,.22), rgba(11,11,13,0) 55%), #0b0b0d;
	-webkit-user-select: none; -moz-user-select: none; -ms-user-select: none; user-select: none;
}
.logo { font-size: 15px; font-weight: 800; letter-spacing: .06em; color: rgba(244,240,235,.88); }
.logo em { font-style: normal; color: #f97316; text-shadow: 0 0 10px rgba(249,115,22,.6); }
h1 { margin-top: 14px; font-size: 22px; font-weight: 700; }
p { margin-top: 6px; font-size: 13px; line-height: 1.55; color: #b6b6bd; }
#reason { margin-top: 14px; padding: 10px 12px; font-size: 12px; line-height: 1.5; color: #fca5a5; background: rgba(248,113,113,.07); border: 1px solid rgba(248,113,113,.22); border-radius: 8px; white-space: pre-wrap; word-break: break-all; }
#reason:empty { display: none; }
.row { display: flex; margin-top: 20px; }
input {
	flex: 1; min-width: 0; height: 40px; padding: 0 12px; font-size: 12.5px; color: #f4f4f5;
	font-family: Consolas, "DejaVu Sans Mono", monospace;
	background: rgba(8,8,10,.8); border: 1px solid rgba(255,255,255,.15); border-radius: 8px; outline: none;
}
input:focus { border-color: #f97316; box-shadow: 0 0 0 3px rgba(249,115,22,.16); }
button {
	height: 40px; padding: 0 18px; font-size: 13.5px; font-weight: 600; color: #fff; cursor: pointer;
	font-family: inherit; border-radius: 8px;
	background: linear-gradient(145deg, rgba(52,49,47,.9), rgba(30,28,27,.9));
	border: 1px solid rgba(255,255,255,.12);
	transition: border-color .15s ease, box-shadow .15s ease;
}
button:hover { border-color: rgba(249,115,22,.5); box-shadow: 0 0 14px rgba(249,115,22,.22); }
button:disabled { opacity: .5; cursor: default; box-shadow: none; }
.primary {
	width: 100%; height: 46px; margin-top: 22px; font-size: 14.5px;
	background: linear-gradient(145deg, rgba(249,115,22,.75), rgba(200,40,20,.6));
	border-color: rgba(251,146,60,.85); box-shadow: 0 0 18px rgba(249,115,22,.28);
}
.primary:hover { box-shadow: 0 0 26px rgba(249,115,22,.5); border-color: #fdba74; }
.row button { margin-left: 8px; }
.or { margin-top: 18px; font-size: 11px; font-weight: 700; letter-spacing: .1em; text-transform: uppercase; color: #7d7d87; }
#status { min-height: 18px; margin-top: 12px; font-size: 12.5px; color: #f87171; }
#status.ok { color: #4ade80; }
</style>
</head>
<body>
<div class="logo">BO<em>3</em></div>
<h1>Select your game folder</h1>
<p>Pick the folder that contains <b>BlackOps3.exe</b>, usually <span style="color:#d4d4d8">steamapps\common\Call of Duty Black Ops III</span>.</p>
<p id="reason"></p>
<button type="button" class="primary" id="selectBtn">Browse for folder</button>
<div class="or">Or paste the path</div>
<div class="row">
<input type="text" id="pathInput" placeholder="D:\SteamLibrary\steamapps\common\Call of Duty Black Ops III" spellcheck="false" autocomplete="off">
<button type="button" id="useBtn">Use path</button>
</div>
<div id="status"></div>
<script>
function call(name, arg) {
	try {
		if (window.chrome && window.chrome.webview && window.chrome.webview.hostObjects) {
			var bridge = window.chrome.webview.hostObjects.sync.external;
			bridge.__request = JSON.stringify({ name: name, args: arg === undefined ? [] : [arg] });
			return bridge.__response;
		}
		if (window.external) return arg === undefined ? window.external[name]() : window.external[name](arg);
	} catch (e) {}
	return null;
}
function setStatus(text, ok) {
	var el = document.getElementById('status');
	el.className = ok ? 'ok' : '';
	el.innerText = text;
}
var NOT_GAME = 'That folder does not contain BlackOps3.exe.';
document.getElementById('reason').innerText = call('getSetupReason') || '';
document.getElementById('selectBtn').onclick = function () {
	var btn = this;
	var r = call('openFolderPicker');
	if (r === 'busy') return;
	btn.disabled = true;
	setStatus('');
	var poll = setInterval(function () {
		var result = call('getFolderPickerResult');
		if (result === 'pending') return;
		clearInterval(poll);
		btn.disabled = false;
		if (result === 'invalid') setStatus(NOT_GAME);
		else if (result && result !== 'cancelled') setStatus('Game found, starting...', true);
	}, 200);
};
function usePath() {
	var value = document.getElementById('pathInput').value;
	if (!value.replace(/\s+/g, '')) { setStatus('Paste the path to your game folder first.'); return; }
	var r = call('setGamePath', value);
	if (r === 'ok') setStatus('Game found, starting...', true);
	else setStatus(NOT_GAME);
}
document.getElementById('useBtn').onclick = usePath;
document.getElementById('pathInput').onkeydown = function (e) {
	if ((e.keyCode || e.which) === 13) usePath();
};
</script>
</body>
</html>
)html");

  window::run();

  return path_set;
}
} // namespace
inline bool initial_update_required() {
  return !utils::io::file_exists(
      launcher::get_launcher_ui_file().generic_wstring());
}

std::wstring quote_process_argument(const std::wstring_view argument) {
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
    } else {
      if (character == L'\"') {
        result.append((backslashes * 2) + 1, L'\\');
        result.push_back(character);
      } else {
        result.append(backslashes, L'\\');
        result.push_back(character);
      }
      backslashes = 0;
    }
  }

  result.append(backslashes * 2, L'\\');
  result.push_back(L'\"');
  return result;
}

bool launch_beta_server_if_needed() {
  if (utils::flags::has_flag("beta")) {
    const utils::nt::library self =
        utils::nt::library::get_by_address(launch_beta_server_if_needed);
    const std::filesystem::path target =
        game::get_game_path() / "versions" / "boiii-beta.exe";
    std::error_code error;
    if (!std::filesystem::equivalent(self.get_path(), target, error)) {
      const bool target_exists = utils::io::file_exists(target);
      const std::optional<std::string> data =
          !utils::flags::has_flag("noupdate") || !target_exists
              ? updater::download("https://r2.ezz.lol/boiii/beta/boiii.exe")
              : std::nullopt;
      if (data.has_value()) {
        utils::io::create_directory(target.parent_path());
        std::filesystem::path temporary = target;
        temporary += "." + std::to_string(GetCurrentProcessId()) + ".new";
        if (utils::io::write_file_executable(temporary, *data)) {
          if (MoveFileExW(temporary.wstring().c_str(), target.wstring().c_str(),
                          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ==
              0) {
            utils::io::remove_file(temporary);
          }
        }
      }

      if (!utils::io::file_exists(target)) {
        throw std::runtime_error("Failed to download the beta server binary");
      }

      int argument_count = 0;
      LPWSTR *arguments =
          CommandLineToArgvW(GetCommandLineW(), &argument_count);
      if (arguments == nullptr) {
        throw std::runtime_error("Failed to read the server command line");
      }

      std::wstring command_line = quote_process_argument(target.wstring());
      for (int index = 1; index < argument_count; ++index) {
        command_line.push_back(L' ');
        command_line += quote_process_argument(arguments[index]);
      }
      LocalFree(reinterpret_cast<void *>(arguments));

      STARTUPINFOW startup_info{};
      PROCESS_INFORMATION process_info{};
      startup_info.cb = sizeof(startup_info);
      const DWORD creation_flags =
          utils::flags::has_flag("noconsole") ? 0 : CREATE_NEW_CONSOLE;
      const std::wstring target_path = target.wstring();
      const std::wstring working_directory = game::get_game_path().wstring();

      if (CreateProcessW(target_path.c_str(), command_line.data(), nullptr,
                         nullptr, FALSE, creation_flags, nullptr,
                         working_directory.c_str(), &startup_info,
                         &process_info) == 0) {
        throw std::runtime_error("Failed to launch the beta server binary");
      }

      CloseHandle(process_info.hThread);
      CloseHandle(process_info.hProcess);
      return true;
    }
  }

  return false;
}

int main(int argc, char *argv[]) {
  startup_trace::write("BOIII entered main");
  if (handle_process_runner()) {
    startup_trace::write("Process runner completed");
    return 0;
  }

  FARPROC entry_point{};
  srand(static_cast<uint32_t>(time(nullptr)) ^
        ~(GetTickCount() * GetCurrentProcessId()));

  if (utils::flags::parse_flags(argc, argv) != 0) {
    startup_trace::write("Command-line parsing failed");
    return 1;
  }

  enable_dpi_awareness();

  {
    bool premature_shutdown = true;
    const auto _ = gsl_lite::finally([&premature_shutdown] {
      if (premature_shutdown) {
        component_loader::pre_destroy();
      }
    });

    try {
      startup_trace::write("Resolving BOIII game directory");
      validate_non_network_share();
      remove_crash_file();

      if (!resolve_game_path()) {
        startup_trace::write(
            "Game directory resolution returned without a game path");
        return 0;
      }

      const std::string client_binary = "BlackOps3.exe"s;
      const std::string server_binary =
          "BlackOps3_UnrankedDedicatedServer.exe"s;

      bool has_client = utils::io::file_exists(client_binary);
      bool has_server = utils::io::file_exists(server_binary);

      while (!has_client && !has_server) {
        if (!resolve_game_path()) {
          return 0;
        }
        has_client = utils::io::file_exists(client_binary);
        has_server = utils::io::file_exists(server_binary);
      }

      const bool is_server =
          utils::flags::has_flag("dedicated") || (!has_client && has_server);

      if (is_server && launch_beta_server_if_needed()) {
        return 0;
      }

      if (!is_server &&
          (initial_update_required() || !launcher::is_game_process_running())) {
        const bool forced = initial_update_required();
        startup_trace::write(forced ? "Required launcher data is missing"
                                    : "Checking update configuration");
        updater::update(forced);
        startup_trace::write("Updater returned");
        if (forced && !initial_update_required()) {
          if (const std::string error = updater::get_last_error();
              !error.empty() && !game::is_headless()) {
            utils::progress_ui::show_error("Updater Error", error,
                                           "The update couldn't finish");
          }
        }
      }

      while (initial_update_required()) {
        const std::string data_path_str =
            game::get_data_path().generic_string();
        std::string reason = updater::get_last_error();
        if (reason.empty()) {
          reason = "The download finished but the launcher files are still "
                   "missing. An antivirus may have removed or quarantined "
                   "them; check its history and allow BOIII.";
        }
        const std::string message =
            "BOIII couldn't download the files it needs to start into " +
            data_path_str + ".\n\n" + reason +
            "\n\nPress Retry to download them again, or Cancel to close.";

        if (is_server || game::is_headless()) {
          throw std::runtime_error(message);
        }

        if (MessageBoxA(nullptr, message.c_str(), "BOIII Download Failed",
                        MB_RETRYCANCEL | MB_ICONERROR | MB_SETFOREGROUND |
                            MB_TOPMOST) != IDRETRY) {
          return 0;
        }

        updater::update(true);
      }

      if (!is_server) {
        startup_trace::write("Applying GPU preference");
        trigger_high_performance_gpu_switch();
        startup_trace::write("Opening Windows audio session");
        steam::voice::KeepMixerVolume();
        startup_trace::write("Windows audio session initialization returned");

        const bool launch = utils::flags::has_flag("launch");
        if (!launch && !launcher::run()) {
          return 0;
        }

        startup_trace::write("Checking game executable version");
        ensure_compatible_client_binary(client_binary);
        startup_trace::write("Checking loaded DLLs");
        foreign_dlls::check();
      }

      startup_trace::write("Activating components");
      if (!component_loader::activate(is_server)) {
        return 1;
      }

      startup_trace::write("Loading Black Ops III executable");
      entry_point = load_process(is_server ? server_binary : client_binary);
      if (entry_point == nullptr) {
        throw std::runtime_error("Unable to load binary into memory");
      }

      if (is_server != game::is_server()) {
        throw std::runtime_error(MANUAL_CLIENT_PATCH_MESSAGE);
      }

      if (!is_server && !game::is_client()) {
        throw std::runtime_error(MANUAL_CLIENT_PATCH_MESSAGE);
      }

      startup_trace::write("Preparing game imports");
      patch_imports();

      if (!component_loader::post_load()) {
        return 1;
      }

      premature_shutdown = false;
    } catch (patch_install_cancelled &) {
      startup_trace::write("Game executable patch was cancelled");
      return 0;
    } catch (std::exception &e) {
      startup_trace::write(e.what());
      game::show_error(e.what());
      return 1;
    }
  }

  g_call_tls_callbacks = true;
  startup_trace::write("Entering Black Ops III");
  const auto result = static_cast<int>(entry_point());
  startup_trace::write(std::format("Black Ops III returned: {}", result));
  return result;
}

int __stdcall WinMain(HINSTANCE /*unused*/, HINSTANCE /*unused*/,
                      PSTR /*unused*/, int /*unused*/) {
  return main(__argc, __argv);
}

#include <std_include.hpp>

#include <loader/component_loader.hpp>

#include <game/game.hpp>

#include "scheduler.hpp"

#include <utils/nt.hpp>
#include <utils/string.hpp>

#include <tlhelp32.h>

namespace proxy_guard {
namespace {
constexpr const wchar_t *WINDIVERT_SERVICES[] = {
    L"WinDivert",    L"WinDivert1.0", L"WinDivert1.1", L"WinDivert1.2",
    L"WinDivert1.3", L"WinDivert1.4", L"WinDivert1.5", L"WinDivert1.6",
};

constexpr const wchar_t *GOODBYEDPI_SERVICES[] = {L"GoodbyeDPI",
                                                  L"GoodbyeDPIService"};

std::wstring lower(std::wstring text) {
  std::ranges::transform(text, text.begin(), towlower);
  return text;
}

std::wstring system_folder() {
  wchar_t buffer[MAX_PATH]{};
  const UINT length = GetSystemDirectoryW(buffer, MAX_PATH);
  return lower(std::wstring(buffer, length));
}

bool service_running(const SC_HANDLE manager, const wchar_t *name) {
  const SC_HANDLE service = OpenServiceW(manager, name, SERVICE_QUERY_STATUS);
  if (!service) {
    return false;
  }
  SERVICE_STATUS status{};
  const bool running = QueryServiceStatus(service, &status) != FALSE &&
                       status.dwCurrentState != SERVICE_STOPPED;
  CloseServiceHandle(service);
  return running;
}

void check_services(std::vector<std::string> &findings) {
  const SC_HANDLE manager =
      OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
  if (!manager) {
    return;
  }
  for (const auto &[list, what] :
       {std::pair{std::span<const wchar_t *const>(WINDIVERT_SERVICES),
                  "WinDivert packet redirection"},
        std::pair{std::span<const wchar_t *const>(GOODBYEDPI_SERVICES),
                  "GoodbyeDPI"}}) {
    for (const wchar_t *name : list) {
      if (service_running(manager, name)) {
        findings.emplace_back(std::format("the service '{}' is running ({})",
                                          utils::string::convert(name), what));
        break;
      }
    }
  }
  CloseServiceHandle(manager);
}

void check_processes(std::vector<std::string> &findings) {
  const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot == INVALID_HANDLE_VALUE) {
    return;
  }
  PROCESSENTRY32W entry{};
  entry.dwSize = sizeof(entry);
  for (BOOL more = Process32FirstW(snapshot, &entry); more;
       more = Process32NextW(snapshot, &entry)) {
    if (lower(entry.szExeFile).find(L"goodbyedpi") != std::wstring::npos) {
      findings.emplace_back(std::format("the program '{}' is running (GoodbyeDPI)",
                                        utils::string::convert(entry.szExeFile)));
      break;
    }
  }
  CloseHandle(snapshot);
}

void check_winsock_catalog(std::vector<std::string> &findings) {
  HKEY catalog{};
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                    L"SYSTEM\\CurrentControlSet\\Services\\Winsock2\\"
                    L"Parameters\\Protocol_Catalog9\\Catalog_Entries64",
                    0, KEY_READ, &catalog) != ERROR_SUCCESS) {
    return;
  }
  const std::wstring system = system_folder();
  for (DWORD index = 0;; ++index) {
    wchar_t name[64]{};
    DWORD name_length = static_cast<DWORD>(std::size(name));
    if (RegEnumKeyExW(catalog, index, name, &name_length, nullptr, nullptr,
                      nullptr, nullptr) != ERROR_SUCCESS) {
      break;
    }
    std::vector<BYTE> data(4096);
    DWORD size = static_cast<DWORD>(data.size());
    if (RegGetValueW(catalog, name, L"PackedCatalogItem", RRF_RT_REG_BINARY,
                     nullptr, data.data(), &size) != ERROR_SUCCESS) {
      continue;
    }
    const std::string path(reinterpret_cast<const char *>(data.data()),
                           strnlen(reinterpret_cast<const char *>(data.data()),
                                   size));
    wchar_t expanded[MAX_PATH]{};
    if (path.empty() ||
        !ExpandEnvironmentStringsW(utils::string::convert(path).c_str(),
                                   expanded, MAX_PATH)) {
      continue;
    }
    if (!lower(expanded).starts_with(system + L"\\")) {
      findings.emplace_back(std::format(
          "the network provider '{}' is not part of Windows (a layered "
          "service provider is installed)",
          utils::string::convert(expanded)));
      break;
    }
  }
  RegCloseKey(catalog);
}

void report() {
  std::vector<std::string> findings;
  check_services(findings);
  check_processes(findings);
  check_winsock_catalog(findings);
  if (findings.empty()) {
    return;
  }
  std::string message = "Something is redirecting the game's network traffic, "
                        "which can break connecting and online features:\n";
  for (const std::string &finding : findings) {
    message += "  - " + finding + "\n";
  }
  message += "If you have connection problems, stop or remove it and start "
             "the game again.";
  scheduler::once(
      [message] {
        game::println(game::PrintOutput::STDERR, "{}", message);
      },
      scheduler::pipeline::main, 5s);
}
} // namespace

struct component final : client_component {
  DEFINE_COMPONENT_NAME("proxy_guard");

  void post_unpack() override {
    if (!game::is_headless() && !utils::nt::is_wine()) {
      std::thread(report).detach();
    }
  }
};
} // namespace proxy_guard

REGISTER_COMPONENT(proxy_guard::component)

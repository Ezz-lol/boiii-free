#include "nt.hpp"

#include <lmcons.h>
#include <shellapi.h>

#include <frozen/string.h>
#include <frozen/unordered_set.h>

#include "string.hpp"

namespace utils::nt {
library library::load(const char *name) { return library(LoadLibraryA(name)); }

library library::load(const std::string_view &name) {
  return load(name.data());
}

library library::load(const std::filesystem::path &path) {
  auto native_path = path;
  return library(LoadLibraryW(native_path.make_preferred().c_str()));
}

library library::get_by_address(const void *address) {
  HMODULE handle = nullptr;
  GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                         GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                     static_cast<LPCSTR>(address), &handle);
  return library(handle);
}

library::library() : module_(GetModuleHandleA(nullptr)) {}

library::library(const std::string_view &name)
    : module_(GetModuleHandleA(name.data())) {}

library::library(const HMODULE handle) : module_(handle) {}

bool library::operator==(const library &obj) const {
  return this->module_ == obj.module_;
}

library::operator bool() const { return this->is_valid(); }

library::operator HMODULE() const { return this->get_handle(); }

PIMAGE_NT_HEADERS library::get_nt_headers() const {
  if (!this->is_valid()) {
    return nullptr;
  }
  return reinterpret_cast<PIMAGE_NT_HEADERS>(this->get_ptr() +
                                             this->get_dos_header()->e_lfanew);
}

PIMAGE_DOS_HEADER library::get_dos_header() const {
  return reinterpret_cast<PIMAGE_DOS_HEADER>(this->get_ptr());
}

PIMAGE_OPTIONAL_HEADER library::get_optional_header() const {
  if (!this->is_valid()) {
    return nullptr;
  }
  return &this->get_nt_headers()->OptionalHeader;
}

void *library::get_iat_entry(const std::string_view &module_name,
                             std::string proc_name) const {
  return this->get_iat_entry(module_name, proc_name.data());
}

std::vector<PIMAGE_SECTION_HEADER> library::get_section_headers() const {
  std::vector<PIMAGE_SECTION_HEADER> headers;

  PIMAGE_NT_HEADERS nt_headers = this->get_nt_headers();
  PIMAGE_SECTION_HEADER section = IMAGE_FIRST_SECTION(nt_headers);

  for (uint16_t i = 0; i < nt_headers->FileHeader.NumberOfSections;
       ++i, ++section) {
    if (section != nullptr) {
      headers.push_back(section);
    } else {
      OutputDebugStringA("There was an invalid section :O");
    }
  }

  return headers;
}

std::uint8_t *library::get_ptr() const {
  return reinterpret_cast<std::uint8_t *>(this->module_);
}

void library::unprotect() const {
  if (!this->is_valid()) {
    return;
  }

  DWORD protection = 0;
  VirtualProtect(this->get_ptr(), this->get_optional_header()->SizeOfImage,
                 PAGE_EXECUTE_READWRITE, &protection);
}

size_t library::get_relative_entry_point() const {
  if (!this->is_valid()) {
    return 0;
  }
  return this->get_nt_headers()->OptionalHeader.AddressOfEntryPoint;
}

void *library::get_entry_point() const {
  if (!this->is_valid()) {
    return nullptr;
  }
  return this->get_ptr() + this->get_relative_entry_point();
}

bool library::is_valid() const {
  return this->module_ != nullptr &&
         this->get_dos_header()->e_magic == IMAGE_DOS_SIGNATURE;
}

std::string library::get_name() const {
  return this->is_valid() ? this->get_path().filename().generic_string() : "";
}

std::filesystem::path library::get_path() const {
  if (!this->is_valid()) {
    return {};
  }

  wchar_t name[MAX_PATH] = {0};
  GetModuleFileNameW(this->module_, name, MAX_PATH);

  return {name};
}

std::filesystem::path library::get_directory() const {
  if (!this->is_valid()) {
    return {};
  }

  const std::filesystem::path path = this->get_path();
  return path.parent_path();
}

void library::free() {
  if (this->is_valid()) {
    FreeLibrary(this->module_);
    this->module_ = nullptr;
  }
}

HMODULE library::get_handle() const { return this->module_; }

void *library::get_iat_entry(const std::string_view &module_name,
                             const char *proc_name) const {
  if (!this->is_valid()) {
    return nullptr;
  }

  const library other_module(module_name);
  if (!other_module.is_valid()) {
    return nullptr;
  }

  void *const target_function = other_module.get_proc<void *>(proc_name);
  if (target_function == nullptr) {
    return nullptr;
  }

  PIMAGE_OPTIONAL_HEADER header = this->get_optional_header();
  if (header == nullptr) {
    return nullptr;
  }

  PIMAGE_IMPORT_DESCRIPTOR import_descriptor =
      reinterpret_cast<PIMAGE_IMPORT_DESCRIPTOR>(
          this->get_ptr() +
          header->DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);

  while (import_descriptor->Name != 0u) {
    if (_stricmp(
            reinterpret_cast<char *>(this->get_ptr() + import_descriptor->Name),
            module_name.data()) == 0) {
      PIMAGE_THUNK_DATA original_thunk_data =
          reinterpret_cast<PIMAGE_THUNK_DATA>(
              import_descriptor->OriginalFirstThunk + this->get_ptr());
      PIMAGE_THUNK_DATA thunk_data = reinterpret_cast<PIMAGE_THUNK_DATA>(
          import_descriptor->FirstThunk + this->get_ptr());

      while (original_thunk_data->u1.AddressOfData != 0u) {
        if (thunk_data->u1.Function ==
            reinterpret_cast<uint64_t>(target_function)) {
          return reinterpret_cast<void *>(&thunk_data->u1.Function);
        }

        const size_t ordinal_number =
            original_thunk_data->u1.AddressOfData & 0xFFFFFFF;

        if (ordinal_number <= 0xFFFF) {
          FARPROC proc = GetProcAddress(
              other_module.module_, reinterpret_cast<char *>(ordinal_number));
          if (reinterpret_cast<void *>(proc) == target_function) {
            return reinterpret_cast<void *>(&thunk_data->u1.Function);
          }
        }

        ++original_thunk_data;
        ++thunk_data;
      }

      // break;
    }

    ++import_descriptor;
  }

  return nullptr;
}

registry_key open_or_create_registry_key(const HKEY base,
                                         const std::string_view &input) {
  const std::vector<std::string_view> parts = string::split(input, '\\');

  registry_key current_key = base;

  for (const std::string_view &part : parts) {
    registry_key new_key{};
    if (RegOpenKeyExA(current_key, part.data(), 0, KEY_ALL_ACCESS, &new_key) ==
        ERROR_SUCCESS) {
      current_key = std::move(new_key);
      continue;
    }

    if (RegCreateKeyExA(current_key, part.data(), 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, nullptr,
                        &new_key, nullptr) != ERROR_SUCCESS) {
      return {};
    }

    current_key = std::move(new_key);
  }

  return current_key;
}

const library &ntdll() {
  static const library result = library("ntdll.dll");
  return result;
}

bool is_wine() {
  static const bool result =
      ntdll().get_proc<void *>("wine_get_version") != nullptr;
  return result;
}

bool is_shutdown_in_progress() {
  static const fastcallPtr_t<BOOLEAN()> shutdown_in_progress =
      ntdll().get_proc<fastcallPtr_t<BOOLEAN()>>("RtlDllShutdownInProgress");

  return shutdown_in_progress() != 0u;
}

void raise_hard_exception() {
  BOOLEAN data = static_cast<BOOLEAN>(false);
  ntdll().invoke_pascal<void>("RtlAdjustPrivilege", 19, true, false, &data);
  ntdll().invoke_pascal<void>("NtRaiseHardError", 0xC000007B, 0, nullptr,
                              nullptr, 6, &data);
  _Exit(0);
}

std::string load_resource(const int id) {
  const library lib = library::get_by_address(load_resource);
  const HRSRC res = FindResource(lib, MAKEINTRESOURCE(id), RT_RCDATA);
  if (res == nullptr) {
    return {};
  }

  const HGLOBAL handle = LoadResource(lib, res);
  if (handle == nullptr) {
    return {};
  }

  return {static_cast<LPSTR>(LockResource(handle)), SizeofResource(lib, res)};
}

void relaunch_self() {
  const library self = library::get_by_address(relaunch_self);
  constexpr frozen::string FILTERED_ARGS_ARRAY[] = {"norelaunch", "update"};
  constexpr frozen::unordered_set<frozen::string,
                                  std::size(FILTERED_ARGS_ARRAY)>
      FILTERED_ARGS = frozen::make_unordered_set(FILTERED_ARGS_ARRAY);

  STARTUPINFOA startup_info;
  PROCESS_INFORMATION process_info;

  ZeroMemory(&startup_info, sizeof(startup_info));
  ZeroMemory(&process_info, sizeof(process_info));
  startup_info.cb = sizeof(startup_info);

  char current_dir[MAX_PATH];
  GetCurrentDirectoryA(sizeof(current_dir), current_dir);

  const std::string exe_path = self.get_path().generic_string();
  std::string command_line = "\"" + exe_path + "\"";

  int32_t num_args = 0;
  LPWSTR *const argv = CommandLineToArgvW(GetCommandLineW(), &num_args);

  for (int32_t i = 1; i < num_args; ++i) {
    std::wstring wide_arg(argv[i]);
    std::string arg = string::convert(wide_arg);

    if (!FILTERED_ARGS.contains(std::string_view(arg))) {
      // The engine doesn't run +set or +exec when they're quoted, so only
      // quote what needs it
      const bool needs_quotes =
          arg.empty() || arg.find_first_of(" \t\"") != std::string::npos;
      command_line += needs_quotes ? " \"" + arg + "\"" : " " + arg;
    }
  }

  LocalFree(reinterpret_cast<void *>(argv));

  OutputDebugStringA(("Relaunching: " + command_line + "\n").c_str());

  if (CreateProcessA(exe_path.data(), command_line.data(), nullptr, nullptr,
                     static_cast<BOOL>(false), CREATE_NEW_CONSOLE, nullptr,
                     current_dir, &startup_info, &process_info) == 0) {
    const DWORD error = GetLastError();
    OutputDebugStringA(
        ("Failed to relaunch process, error: " + std::to_string(error) + "\n")
            .c_str());
    MessageBoxA(
        nullptr,
        ("Failed to relaunch process. Error code: " + std::to_string(error))
            .c_str(),
        "Update Error", MB_OK | MB_ICONERROR);
  } else {
    OutputDebugStringA("Successfully launched new process\n");
  }

  if (process_info.hThread != nullptr &&
      process_info.hThread != INVALID_HANDLE_VALUE) {
    CloseHandle(process_info.hThread);
  }
  if (process_info.hProcess != nullptr &&
      process_info.hProcess != INVALID_HANDLE_VALUE) {
    CloseHandle(process_info.hProcess);
  }
}

void terminate(const uint32_t code) {
  TerminateProcess(GetCurrentProcess(), code);
  _Exit(static_cast<int32_t>(code));
}

std::string get_user_name() {
  char username[UNLEN + 1];
  DWORD username_len = UNLEN + 1;
  if (GetUserNameA(username, &username_len) == 0) {
    return {};
  }

  std::string result;
  for (DWORD i = 0; i < username_len - 1; ++i) {
    const uint8_t c = static_cast<uint8_t>(username[i]);
    if (c >= 32 && c <= 126) {
      result += static_cast<char>(c);
    }
  }

  return result;
}
} // namespace utils::nt

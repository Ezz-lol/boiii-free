#pragma once

#include <string_view>
#include <windows.h>

namespace startup_trace {
inline void write(std::string_view message) noexcept {
  static const auto path = [] {
    struct trace_path {
      wchar_t data[32768]{};
      bool valid{};
    } result;
    const auto size =
        GetEnvironmentVariableW(L"BOIII_STARTUP_TRACE", result.data, 32768);
    result.valid = size > 0 && size < 32768;
    return result;
  }();
  if (!path.valid)
    return;

  const HANDLE file = CreateFileW(path.data, FILE_APPEND_DATA,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                  OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE)
    return;
  DWORD written{};
  WriteFile(file, message.data(), static_cast<DWORD>(message.size()), &written,
            nullptr);
  WriteFile(file, "\r\n", 2, &written, nullptr);
  CloseHandle(file);
}
} // namespace startup_trace

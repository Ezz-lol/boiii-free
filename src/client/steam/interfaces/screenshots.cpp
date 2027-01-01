#include <std_include.hpp>

#include "screenshots.hpp"

#include <component/scheduler.hpp>
#include <game/utils.hpp>
#include <stb_image_write.h>

namespace steam {
namespace {
std::atomic_uint64_t next_capture{1};

std::filesystem::path capture_destination(std::wstring_view extension) {
  std::string_view mode = "Other";
  switch (game::com::Com_SessionMode_GetMode()) {
  case game::eModes::MULTIPLAYER:
    mode = "Multiplayer";
    break;
  case game::eModes::ZOMBIES:
    mode = "Zombies";
    break;
  case game::eModes::CAMPAIGN:
    mode = "Campaign";
    break;
  default:
    break;
  }

  std::string map(game::get_mapname().value_or("Frontend"));
  for (char &character : map) {
    if (!std::isalnum(static_cast<unsigned char>(character)) &&
        character != '_' && character != '-')
      character = '_';
  }
  if (map.empty())
    map = "Frontend";

  SYSTEMTIME now{};
  GetLocalTime(&now);
  GUID id{};
  if (FAILED(CoCreateGuid(&id)))
    return {};
  wchar_t identifier[39]{};
  if (StringFromGUID2(id, identifier, std::size(identifier)) == 0)
    return {};

  const auto date = std::format("{:04}-{:02}-{:02}", now.wYear, now.wMonth,
                                now.wDay);
  const auto filename = std::format(
      L"{:02}{:02}{:02}-{}{}", now.wHour, now.wMinute, now.wSecond,
      std::wstring_view(identifier + 1, 36), extension);
  return game::get_game_path() / "Screenshots" / mode / map / date / filename;
}

void log_capture_error(const std::filesystem::path &destination) {
  game::println("Could not save screenshot to {}", destination.string());
}

bool make_capture_directory(const std::filesystem::path &destination) {
  std::error_code error;
  std::filesystem::create_directories(destination.parent_path(), error);
  return !error;
}

void save_capture_png(const std::filesystem::path &destination, int width,
                      int height, const std::vector<unsigned char> &pixels) {
  if (!make_capture_directory(destination)) {
    log_capture_error(destination);
    return;
  }
  auto temporary = destination;
  temporary += L".tmp";
  const HANDLE output = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
                                    CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (output == INVALID_HANDLE_VALUE) {
    log_capture_error(destination);
    return;
  }
  struct write_state {
    HANDLE file;
    bool ok = true;
  } state{output};
  const auto write = [](void *context, void *data, int size) {
    auto &state = *static_cast<write_state *>(context);
    DWORD written = 0;
    state.ok = state.ok &&
               WriteFile(state.file, data, static_cast<DWORD>(size), &written,
                         nullptr) &&
               written == static_cast<DWORD>(size);
  };
  const bool encoded = stbi_write_png_to_func(write, &state, width, height, 3,
                                               pixels.data(), width * 3) != 0;
  CloseHandle(output);
  if (!encoded || !state.ok ||
      !MoveFileW(temporary.c_str(), destination.c_str())) {
    DeleteFileW(temporary.c_str());
    log_capture_error(destination);
  }
}
}

uint64_t screenshots::WriteScreenshot(void *pubRGB, uint32_t cubRGB, int nWidth,
                                      int nHeight) {
  if (!pubRGB || nWidth <= 0 || nHeight <= 0 || nWidth > 8192 ||
      nHeight > 8192 ||
      static_cast<uint64_t>(nWidth) * nHeight * 3 != cubRGB)
    return 0;
  const auto destination = capture_destination(L".png");
  if (destination.empty())
    return 0;
  const auto *first = static_cast<const unsigned char *>(pubRGB);
  auto pixels = std::make_shared<std::vector<unsigned char>>(first,
                                                             first + cubRGB);
  scheduler::once(
      [destination, nWidth, nHeight, pixels = std::move(pixels)] {
        save_capture_png(destination, nWidth, nHeight, *pixels);
      },
      scheduler::pipeline::async);
  return next_capture.fetch_add(1);
}

uint64_t screenshots::AddScreenshotToLibrary(const char *pchFilename,
                                             const char *pchThumbnailFilename,
                                             int nWidth, int nHeight) {
  if (!pchFilename || !*pchFilename)
    return 0;
  std::error_code error;
  const auto source = std::filesystem::absolute(
      std::filesystem::u8path(pchFilename), error);
  if (error || !std::filesystem::is_regular_file(source, error))
    return 0;
  const auto extension = source.extension().wstring();
  if (_wcsicmp(extension.c_str(), L".jpg") != 0 &&
      _wcsicmp(extension.c_str(), L".jpeg") != 0 &&
      _wcsicmp(extension.c_str(), L".png") != 0 &&
      _wcsicmp(extension.c_str(), L".bmp") != 0 &&
      _wcsicmp(extension.c_str(), L".tga") != 0)
    return 0;
  const auto destination = capture_destination(extension);
  if (destination.empty())
    return 0;
  scheduler::once(
      [source, destination] {
        if (!make_capture_directory(destination) ||
            !CopyFileW(source.c_str(), destination.c_str(), TRUE))
          log_capture_error(destination);
      },
      scheduler::pipeline::async);
  return next_capture.fetch_add(1);
}

void screenshots::TriggerScreenshot() {}

void screenshots::HookScreenshots(bool bHook) {}

bool screenshots::SetLocation(uint64_t hScreenshot, const char *pchLocation) {
  return false;
}

bool screenshots::TagUser(uint64_t hScreenshot, steam_id steamID) {
  return false;
}

bool screenshots::TagPublishedFile(uint64_t hScreenshot,
                                   uint64_t unPublishedFileID) {
  return false;
}
} // namespace steam

#include "com.hpp"

#include <stdexcept>

#include <atlbase.h>

#include <shlobj.h>

namespace utils::com {
namespace {

void initialize_com() {
  thread_local struct x {
    x() {
      if (FAILED(CoInitialize(nullptr))) {
        throw std::runtime_error(
            "Failed to initialize the component object model");
      }
    }

    ~x() { CoUninitialize(); }
  } xx;
}
} // namespace

std::optional<std::filesystem::path> select_folder(const std::wstring &title) {
  initialize_com();

  CComPtr<IFileOpenDialog> dialog;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr,
                              CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
    throw std::runtime_error("Failed to open the folder selection window");
  }

  DWORD options = 0;
  dialog->GetOptions(&options);
  dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
  dialog->SetTitle(title.c_str());

  CComPtr<IShellItem> item;
  LPWSTR path = nullptr;
  if (FAILED(dialog->Show(nullptr)) || FAILED(dialog->GetResult(&item)) ||
      FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
    return std::nullopt;
  }

  std::filesystem::path result(path);
  CoTaskMemFree(path);
  return result;
}
} // namespace utils::com

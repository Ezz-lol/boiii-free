#include <std_include.hpp>

#include "tls.hpp"

#include <utils/binary_resource.hpp>
#include <utils/nt.hpp>

#include <resource.hpp>

namespace tls {
namespace {
utils::binary_resource tls_dll_file(TLS_DLL, "boiii-tlsdll.dll");
}

PIMAGE_TLS_DIRECTORY allocate_tls_index() {
  static std::atomic_bool already_allocated = false;
  if (already_allocated) {
    throw std::runtime_error(
        "Currently only a single allocation is supported!");
  }

  already_allocated.store(true, std::memory_order_seq_cst);

  // Holds the lock on the file until it has been loaded
  const utils::extracted_file dll_file = tls_dll_file.extract();
  const utils::nt::library tls_dll(LoadLibraryExW(
      dll_file.path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32));
  if (!tls_dll) {
    throw std::runtime_error("Failed to load TLS DLL");
  }

  const uint32_t tls_dir_entry = tls_dll.get_optional_header()
                                     ->DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS]
                                     .VirtualAddress;
  if (!tls_dir_entry) {
    throw std::runtime_error("TLS DLL is invalid");
  }

  return reinterpret_cast<PIMAGE_TLS_DIRECTORY>(tls_dll.get_ptr() +
                                                tls_dir_entry);
}
} // namespace tls

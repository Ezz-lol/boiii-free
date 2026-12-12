#include <std_include.hpp>

#include "loader.hpp" // IWYU pragma: associated
#include "tls.hpp"

#include <utils/hook.hpp>
#include <utils/string.hpp>

namespace loader {
namespace {
template <typename T> T offset_pointer(void *data, const ptrdiff_t offset) {
  return reinterpret_cast<T>(reinterpret_cast<uintptr_t>(data) + offset);
}

utils::nt::library load_import_library(const std::string &name) {
  std::error_code ec;
  const std::filesystem::path game = std::filesystem::current_path(ec);
  if (ec || std::filesystem::equivalent(utils::nt::library{}.get_folder(), game,
                                        ec)) {
    return utils::nt::library::load(std::string_view(name));
  }
  const std::filesystem::path local = game / name;
  if (std::filesystem::is_regular_file(local, ec)) {
    return utils::nt::library(LoadLibraryExW(local.c_str(), nullptr,
                                             LOAD_WITH_ALTERED_SEARCH_PATH));
  }
  if (HMODULE system = LoadLibraryExA(name.c_str(), nullptr,
                                      LOAD_LIBRARY_SEARCH_SYSTEM32)) {
    return utils::nt::library(system);
  }
  return utils::nt::library::load(std::string_view(name));
}

void load_imports(const utils::nt::library &target) {
  const IMAGE_DATA_DIRECTORY *const import_directory =
      &target.get_optional_header()
           ->DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];

  PIMAGE_IMPORT_DESCRIPTOR descriptor = PIMAGE_IMPORT_DESCRIPTOR(
      target.get_ptr() + import_directory->VirtualAddress);

  while (descriptor->Name) {
    std::string name = LPSTR(target.get_ptr() + descriptor->Name);

    uintptr_t *name_table_entry = reinterpret_cast<uintptr_t *>(
        target.get_ptr() + descriptor->OriginalFirstThunk);
    uintptr_t *address_table_entry = reinterpret_cast<uintptr_t *>(
        target.get_ptr() + descriptor->FirstThunk);

    if (!descriptor->OriginalFirstThunk) {
      name_table_entry = reinterpret_cast<uintptr_t *>(target.get_ptr() +
                                                       descriptor->FirstThunk);
    }

    while (*name_table_entry) {
      FARPROC function = nullptr;
      std::string function_name;
      const char *function_procname;

      if (IMAGE_SNAP_BY_ORDINAL(*name_table_entry)) {
        function_name = "#" + std::to_string(IMAGE_ORDINAL(*name_table_entry));
        function_procname = MAKEINTRESOURCEA(IMAGE_ORDINAL(*name_table_entry));
      } else {
        const PIMAGE_IMPORT_BY_NAME import =
            PIMAGE_IMPORT_BY_NAME(target.get_ptr() + *name_table_entry);
        function_name = import->Name;
        function_procname = function_name.data();
      }

      const utils::nt::library library = load_import_library(name);
      if (library) {
        function = GetProcAddress(library, function_procname);
      }

      if (!function) {
        throw std::runtime_error(
            utils::string::va("Unable to load import '%s' from library '%s'",
                              function_name.data(), name.data()));
      }

      utils::hook::set(address_table_entry,
                       reinterpret_cast<uintptr_t>(function));

      name_table_entry++;
      address_table_entry++;
    }

    descriptor++;
  }
}

void load_relocations(const utils::nt::library &target) {
  if (utils::nt::is_wine()) {
    uint8_t *current_base = target.get_ptr();
    const ULONGLONG initial_base = target.get_optional_header()->ImageBase;
    const ptrdiff_t delta =
        reinterpret_cast<ptrdiff_t>(current_base) - initial_base;

    PIMAGE_DATA_DIRECTORY directory =
        &target.get_optional_header()
             ->DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    if (directory->Size == 0) {
      return;
    }

    PIMAGE_BASE_RELOCATION relocation =
        reinterpret_cast<PIMAGE_BASE_RELOCATION>(current_base +
                                                 directory->VirtualAddress);
    while (relocation->VirtualAddress > 0) {
      unsigned char *dest = current_base + relocation->VirtualAddress;

      uint16_t *rel_info =
          offset_pointer<uint16_t *>(relocation, sizeof(IMAGE_BASE_RELOCATION));
      const uint16_t *rel_info_end = offset_pointer<uint16_t *>(
          rel_info, relocation->SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION));

      for (; rel_info < rel_info_end; ++rel_info) {
        const int type = *rel_info >> 12;
        const int offset = *rel_info & 0xfff;

        switch (type) {
        case IMAGE_REL_BASED_ABSOLUTE:
          break;

        case IMAGE_REL_BASED_HIGHLOW: {
          DWORD *patch_address = reinterpret_cast<DWORD *>(dest + offset);
          utils::hook::set(patch_address,
                           *patch_address + static_cast<DWORD>(delta));
          break;
        }

        case IMAGE_REL_BASED_DIR64: {
          ULONGLONG *patch_address =
              reinterpret_cast<ULONGLONG *>(dest + offset);
          utils::hook::set(patch_address,
                           *patch_address + static_cast<ULONGLONG>(delta));
          break;
        }

        default:
          throw std::runtime_error("Unknown relocation type: " +
                                   std::to_string(type));
        }
      }

      relocation = offset_pointer<PIMAGE_BASE_RELOCATION>(
          relocation, relocation->SizeOfBlock);
    }
  }
}

void load_tls(const utils::nt::library &target) {
  if (target.get_optional_header()
          ->DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS]
          .Size) {
    PIMAGE_TLS_DIRECTORY target_tls = tls::allocate_tls_index();
    const PIMAGE_TLS_DIRECTORY source_tls =
        reinterpret_cast<PIMAGE_TLS_DIRECTORY>(
            target.get_ptr() + target.get_optional_header()
                                   ->DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS]
                                   .VirtualAddress);

    void *target_tls_start = PVOID(target_tls->StartAddressOfRawData);
    void *tls_start = PVOID(source_tls->StartAddressOfRawData);
    const ULONGLONG tls_size =
        source_tls->EndAddressOfRawData - source_tls->StartAddressOfRawData;
    const DWORD tls_index =
        *reinterpret_cast<DWORD *>(target_tls->AddressOfIndex);

    utils::hook::set<DWORD>(source_tls->AddressOfIndex, tls_index);

    if (target_tls->AddressOfCallBacks) {
      utils::hook::set<void *>(target_tls->AddressOfCallBacks, nullptr);
    }

    DWORD old_protect;
    VirtualProtect(target_tls_start, tls_size, PAGE_READWRITE, &old_protect);

    void *tls_base =
        *reinterpret_cast<LPVOID *>(__readgsqword(0x58) + 8ull * tls_index);
    std::memmove(tls_base, tls_start, tls_size);
    std::memmove(target_tls_start, tls_start, tls_size);

    VirtualProtect(target_tls, sizeof(*target_tls), PAGE_READWRITE,
                   &old_protect);
    *target_tls = *source_tls;
  }
}
} // namespace

utils::nt::library load_binary(const std::string_view &filename) {
  const utils::nt::library target(LoadLibraryW(
      (std::filesystem::current_path() / filename).c_str()));
  if (!target) {
    throw std::runtime_error{"Failed to map: " + std::string(filename)};
  }

  load_relocations(target);
  load_imports(target);
  load_tls(target);

  return target;
}
} // namespace loader

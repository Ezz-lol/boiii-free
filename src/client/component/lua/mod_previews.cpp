#include <std_include.hpp>

#include "launcher/launcher.hpp"
#include "mod_previews.hpp"

#include "component/lua/lua_state.hpp"
#include "component/scheduler.hpp"

#include <loader/component_loader.hpp>

#include <utils/http.hpp>
#include <utils/image.hpp>
#include <utils/io.hpp>

#include <semaphore>

#include <game/impl/ugc/ugc.hpp>

#pragma warning(push)
#pragma warning(disable : 4996)
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_resize2.h>
#include <stb_image_write.h>
#pragma warning(pop)

namespace mod_previews {
namespace {
using namespace game::lua;
using namespace game::lua::hks;
using game::db::xasset::XAssetType;

constexpr std::string_view IMAGE_PREFIX = "mod_preview_";
constexpr int32_t PREVIEW_WIDTH = 640;

enum class preview_state : uint8_t {
  downloading = 0x0,
  downloaded = 0x1,
  ready = 0x2,
  missing = 0x3
};

struct preview {
  preview_state state = preview_state::downloading;
  std::string image_name;
  game::gfx::GfxImage *image = nullptr;
};

std::mutex previews_mutex;
std::counting_semaphore<> download_slots{2};
typedef std::unordered_map<std::string, std::unique_ptr<preview>> previewMap_t;
previewMap_t previews;

std::filesystem::path cached_preview_path(const std::string &ugc_name) {
  return game::get_appdata_path() / "cache" / "mod_previews" /
         (ugc_name + ".png");
}

// Workshop items keep their preview next to the zone folder, under any of
// these names
std::optional<std::filesystem::path>
find_local_preview(const std::string &ugc_name,
                   const std::filesystem::path &folder) {
  std::error_code ec;
  for (const std::filesystem::path &base :
       {folder, game::get_game_path() / "mods" / ugc_name,
        game::get_game_path() / "usermaps" / ugc_name}) {
    if (base.empty()) {
      continue;
    }
    for (const std::filesystem::path &dir : {base, base / "zone"}) {
      for (const char *name :
           {"previewimage.png", "previewimage.jpg", "previewimage.jpeg"}) {
        if (std::filesystem::is_regular_file(dir / name, ec)) {
          return dir / name;
        }
      }
    }
  }
  return std::nullopt;
}

std::optional<std::string>
fetch_preview_data(const std::string &ugc_name,
                   const std::optional<std::filesystem::path> &local) {
  std::string data;
  if (local && utils::io::read_file(*local, &data)) {
    return data;
  }
  if (!ugc_name.empty() && std::ranges::all_of(ugc_name, ::isdigit)) {
    const std::string url = launcher::get_steam_workshop_preview_url(ugc_name);
    if (!url.empty()) {
      return utils::http::get_data(url);
    }
  }
  return std::nullopt;
}

// Mod updates replace previewimage, so a cache older than it is stale
bool is_cache_current(const std::filesystem::path &path,
                      const std::optional<std::filesystem::path> &local) {
  std::error_code ec;
  const std::filesystem::file_time_type cached =
      std::filesystem::last_write_time(path, ec);
  if (ec) {
    return false;
  }
  if (!local) {
    return true;
  }
  const std::filesystem::file_time_type source =
      std::filesystem::last_write_time(*local, ec);
  return ec || source <= cached;
}

bool cache_preview(const std::string &ugc_name,
                   const std::optional<std::filesystem::path> &local,
                   const std::filesystem::path &path) {
  const std::optional<std::string> data = fetch_preview_data(ugc_name, local);
  if (data) {
    try {
      const utils::image::image decoded = utils::image::load_image(*data);
      const int32_t width = static_cast<int32_t>(decoded.width);
      const int32_t height = static_cast<int32_t>(decoded.height);
      const int32_t scaled_width = std::min(width, PREVIEW_WIDTH);
      const int32_t scaled_height = std::max(1, height * scaled_width / width);
      std::string scaled(static_cast<size_t>(scaled_width) * scaled_height * 4,
                         '\0');
      if (stbir_resize_uint8_srgb(
              reinterpret_cast<const uint8_t *>(decoded.data.data()), width,
              height, 0, reinterpret_cast<uint8_t *>(scaled.data()),
              scaled_width, scaled_height, 0, STBIR_RGBA) != nullptr) {
        std::filesystem::create_directories(path.parent_path());
        return stbi_write_png(path.string().c_str(), scaled_width,
                              scaled_height, 4, scaled.data(),
                              scaled_width * 4) != 0;
      }
    } catch (const std::exception &) {
    }
  }

  return false;
}

void request_download(const std::string &ugc_name,
                      const std::filesystem::path &folder = {}) {
  std::unique_ptr<preview> &entry = previews[ugc_name];
  if (!entry) {
    entry = std::make_unique<preview>();
    entry->image_name = std::string(IMAGE_PREFIX) + ugc_name;
    // Not on the async pipeline: these downloads would block the server list
    std::thread([ugc_name, folder] {
      download_slots.acquire();
      const std::filesystem::path path = cached_preview_path(ugc_name);
      const std::optional<std::filesystem::path> local =
          find_local_preview(ugc_name, folder);
      const bool cached =
          is_cache_current(path, local) || cache_preview(ugc_name, local, path);
      download_slots.release();
      std::scoped_lock lock(previews_mutex);
      previews[ugc_name]->state =
          cached ? preview_state::downloaded : preview_state::missing;
    }).detach();
  }
}

void load_texture(const std::string &ugc_name, preview &entry) {
  const game::gfx::GfxImage *base =
      game::db::xasset::DB_FindXAssetHeader(XAssetType::IMAGE,
                                            "img_t7_mod_preview", false, 0)
          .image;
  if (base != nullptr) {
    const game::gfx::GfxTexture texture = game::gfx::Gfx_LoadTextureFromPng(
        cached_preview_path(ugc_name).string().c_str());
    if (texture.basemap != nullptr &&
        nonnull(game::db::xasset::pool::s_assetPools->pools[+XAssetType::IMAGE]
                    .freeHead)) {
      entry.image = static_cast<game::gfx::GfxImage *>(
          game::db::xasset::pool::DB_AssetPoolAlloc(XAssetType::IMAGE));
      *entry.image = *base;
      entry.image->texture = texture;
      entry.image->name = entry.image_name.c_str();
      entry.state = preview_state::ready;
    } else {
      entry.state = preview_state::missing;
    }
  }
}

std::filesystem::path item_folder(const game::ugc::UGCItem &item) {
  std::filesystem::path folder = std::string_view(item.absolutePathZoneFiles);
  if (folder.filename() == "zone") {
    folder = folder.parent_path();
  }
  return folder;
}

// Maps too, so the workshop menu can show every installed item instantly
void request_installed_items() {
  std::scoped_lock lock(previews_mutex);
  for (const game::ugc::UGCItem &item : game::ugc::modsPool.iter()) {
    request_download(item.publisherId, item_folder(item));
  }
  for (const game::ugc::UGCItem &item : game::ugc::usermapsPool.iter()) {
    request_download(item.publisherId, item_folder(item));
  }
}

luaReturnCount_e get_preview_image(lua_State *luaVM) {
  const char *ugc_name = lua_tostring(luaVM, 1);
  if (ugc_name != nullptr && ugc_name[0] != NULL) {
    std::scoped_lock lock(previews_mutex);
    request_download(ugc_name);
    preview &entry = *previews[ugc_name];
    if (entry.state == preview_state::downloaded) {
      load_texture(ugc_name, entry);
    }
    if (entry.state == preview_state::ready) {
      lua_pushstring(luaVM, entry.image_name);
      return luaReturnCount_e::ONE;
    }
  }

  lua_pushnil(luaVM);
  return luaReturnCount_e::ONE;
}

luaReturnCount_e delete_mod(lua_State *luaVM) {
  const char *ugc_name = lua_tostring(luaVM, 1);
  std::string error = "This mod could not be found.";
  if (game::ugc::UGC_ActiveMod_Loaded() || game::com::Com_IsInGame()) {
    error = "Unload mods before deleting one.";
  } else if (ugc_name != nullptr) {
    const game::ugc::OptionalUGCItemRef mod =
        game::ugc::UGC_GetModByPublisherId(ugc_name);
    if (mod.has_value()) {
      if (std::string_view(mod->get().publisherId) == ugc_name) {
        std::filesystem::path folder =
            std::string_view(mod->get().absolutePathZoneFiles);
        if (folder.filename() == "zone") {
          folder = folder.parent_path();
        }
        if (launcher::workshop_remove_by_path(folder.string(), error)) {
          lua_pushnil(luaVM);
          return luaReturnCount_e::ONE;
        }
      }
    } else {
      error = "Mod could not be found.";
    }
  }
  lua_pushstring(luaVM, error);
  return luaReturnCount_e::ONE;
}

} // namespace

game::gfx::GfxImage *find_image(const char *name) {
  if (name != nullptr && std::string_view(name).starts_with(IMAGE_PREFIX)) {
    std::scoped_lock lock(previews_mutex);
    const previewMap_t::iterator entry = previews.find(
        std::string(std::string_view(name).substr(IMAGE_PREFIX.size())));
    if (entry != previews.end() &&
        entry->second->state == preview_state::ready) {
      return entry->second->image;
    }
  }
  return nullptr;
}

class component final : public client_component {
  DEFINE_COMPONENT_NAME("lua/mod_previews");

public:
  void post_unpack() override {
    static constexpr const luaL_Reg MODS_MENU_LIBRARY[] = {
        lua_state::luaL_LoggedReg<"ModsMenu", "GetPreview",
                                  get_preview_image>(),
        lua_state::luaL_LoggedReg<"ModsMenu", "Delete", delete_mod>(),
        {.name = nullptr, .function = nullptr},
    };
    lua_state::register_library("ModsMenu", MODS_MENU_LIBRARY);
    scheduler::loop(request_installed_items, scheduler::pipeline::main, 1s);
  }
};
} // namespace mod_previews

REGISTER_COMPONENT(mod_previews::component)

#include <std_include.hpp>

#include "launcher/launcher.hpp"
#include "mod_previews.hpp"

#include "component/lua/lua_state.hpp"
#include "component/scheduler.hpp"
#include "launcher/console_settings.hpp"

#include <game/ui_scripting/execution.hpp>
#include <loader/component_loader.hpp>

#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <utils/http.hpp>
#include <utils/image.hpp>
#include <utils/io.hpp>
#include <utils/string.hpp>

#include <deque>
#include <semaphore>

#include <game/impl/ugc/ugc.hpp>

#pragma comment(lib, "d3dcompiler.lib")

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
constexpr std::string_view CAPTURE_PREFIX = "boiii_capture_";

struct neutral_highlight {
  std::string source;
  std::string name;
  game::gfx::GfxImage *image{};
  unsigned int colour{};
};

std::deque<neutral_highlight> menu_highlights{
    neutral_highlight{"uie_t7_menu_frontend_buttonfocusfull",
                      "boiii_neutral_buttonfocusfull"},
    neutral_highlight{"uie_t7_menu_frontend_buttonfocusarrow",
                      "boiii_neutral_buttonfocusarrow"},
    neutral_highlight{"uie_t7_cp_hud_enemytarget_glow",
                      "boiii_neutral_enemytarget_glow"},
};

bool neutralize(ID3D11ShaderResourceView *source,
                const std::filesystem::path &output_path, unsigned int colour) {
  D3D11_SHADER_RESOURCE_VIEW_DESC source_view{};
  source->GetDesc(&source_view);
  if (source_view.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
    return false;

  CComPtr<ID3D11Resource> resource;
  CComPtr<ID3D11Texture2D> input;
  source->GetResource(&resource);
  if (!resource || FAILED(resource.QueryInterface(&input)))
    return false;
  D3D11_TEXTURE2D_DESC description{};
  input->GetDesc(&description);
  const auto mip = source_view.Texture2D.MostDetailedMip;
  const UINT width = std::max(1u, description.Width >> mip);
  const UINT height = std::max(1u, description.Height >> mip);
  if (width > 2048 || height > 2048)
    return false;

  CComPtr<ID3D11Device> device;
  CComPtr<ID3D11DeviceContext> immediate;
  CComPtr<ID3D11DeviceContext> deferred;
  source->GetDevice(&device);
  if (!device || FAILED(device->CreateDeferredContext(0, &deferred)))
    return false;
  device->GetImmediateContext(&immediate);
  CComPtr<ID3D11Multithread> multithread;
  if (FAILED(immediate.QueryInterface(&multithread)))
    return false;
  multithread->SetMultithreadProtected(TRUE);

  const std::string code =
      std::format("#define ACCENT float3({:.8f}, {:.8f}, {:.8f})\n",
                  ((colour >> 16) & 255) / 255.0, ((colour >> 8) & 255) / 255.0,
                  (colour & 255) / 255.0) +
      R"(
Texture2D<float4> inputTexture : register(t0);
RWTexture2D<float4> outputTexture : register(u0);
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint width, height;
  outputTexture.GetDimensions(width, height);
  if (id.x >= width || id.y >= height) return;
  float4 original = inputTexture.Load(int3(id.xy, 0));
  float shade = max(original.r, max(original.g, original.b));
  outputTexture[id.xy] = float4(shade * ACCENT, original.a);
}
)";
  CComPtr<ID3DBlob> bytecode;
  CComPtr<ID3D11ComputeShader> shader;
  if (FAILED(D3DCompile(code.data(), code.size(), nullptr, nullptr, nullptr,
                        "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
                        &bytecode, nullptr)) ||
      FAILED(device->CreateComputeShader(bytecode->GetBufferPointer(),
                                         bytecode->GetBufferSize(), nullptr,
                                         &shader)))
    return false;

  D3D11_TEXTURE2D_DESC target{};
  target.Width = width;
  target.Height = height;
  target.MipLevels = 1;
  target.ArraySize = 1;
  target.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  target.SampleDesc.Count = 1;
  target.Usage = D3D11_USAGE_DEFAULT;
  target.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
  CComPtr<ID3D11Texture2D> output;
  CComPtr<ID3D11UnorderedAccessView> view;
  if (FAILED(device->CreateTexture2D(&target, nullptr, &output)) ||
      FAILED(device->CreateUnorderedAccessView(output, nullptr, &view)))
    return false;

  target.Usage = D3D11_USAGE_STAGING;
  target.BindFlags = 0;
  target.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  CComPtr<ID3D11Texture2D> staging;
  if (FAILED(device->CreateTexture2D(&target, nullptr, &staging)))
    return false;

  deferred->CSSetShader(shader, nullptr, 0);
  deferred->CSSetShaderResources(0, 1, &source);
  deferred->CSSetUnorderedAccessViews(0, 1, &view.p, nullptr);
  deferred->Dispatch((width + 7) / 8, (height + 7) / 8, 1);
  ID3D11UnorderedAccessView *clear_view = nullptr;
  deferred->CSSetUnorderedAccessViews(0, 1, &clear_view, nullptr);
  deferred->CopyResource(staging, output);
  CComPtr<ID3D11CommandList> commands;
  if (FAILED(deferred->FinishCommandList(FALSE, &commands)))
    return false;
  immediate->ExecuteCommandList(commands, TRUE);

  D3D11_MAPPED_SUBRESOURCE pixels{};
  if (FAILED(immediate->Map(staging, 0, D3D11_MAP_READ, 0, &pixels)))
    return false;
  const auto unmap = gsl_lite::finally([&] { immediate->Unmap(staging, 0); });
  return stbi_write_png(output_path.string().c_str(), width, height, 4,
                        pixels.pData, pixels.RowPitch) != 0;
}

luaReturnCount_e get_neutral_highlight(lua_State *vm) {
  const char *name = lua_tostring(vm, 1);
  const char *hex = lua_tostring(vm, 2);
  const auto colour = hex ? console_settings::parse_accent(hex) : std::nullopt;
  if (name && colour) {
    auto item =
        std::ranges::find_if(menu_highlights, [name](const auto &entry) {
          return std::string_view(name) == entry.source;
        });
    const std::string_view asset(name);
    if (item == menu_highlights.end() && menu_highlights.size() < 32 &&
        asset.starts_with("uie_t7_menu_") && asset.find("tab") != asset.npos &&
        asset.size() < 96 && std::ranges::all_of(asset, [](char c) {
          return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        })) {
      menu_highlights.push_back(
          {name, std::format("boiii_neutral_tab_{}", menu_highlights.size())});
      item = std::prev(menu_highlights.end());
    }
    if (item != menu_highlights.end()) {
      if (!item->image || item->colour != *colour) {
        const auto *source = game::db::xasset::DB_FindXAssetHeader(
                                 XAssetType::IMAGE, name, false, 0)
                                 .image;
        if (source && source->texture.basemap &&
            (item->image || nonnull(game::db::xasset::pool::s_assetPools
                                        ->pools[+XAssetType::IMAGE]
                                        .freeHead))) {
          const auto folder =
              game::get_appdata_path() / "cache" / "menu_highlights";
          std::error_code error;
          std::filesystem::create_directories(folder, error);
          const auto path = folder / std::format("{}-{}.png", item->name,
                                                 GetCurrentProcessId());
          if (!error && neutralize(reinterpret_cast<ID3D11ShaderResourceView *>(
                                       source->texture.basemap),
                                   path, *colour)) {
            const auto texture =
                game::gfx::Gfx_LoadTextureFromPng(path.string().c_str());
            if (texture.basemap) {
              if (!item->image) {
                item->image = static_cast<game::gfx::GfxImage *>(
                    game::db::xasset::pool::DB_AssetPoolAlloc(
                        XAssetType::IMAGE));
              } else {
                game::gfx::Gfx_TexturePool_ReleaseRef(item->image->texture, 0);
                item->image->texture.basemap->release();
              }
              *item->image = *source;
              item->image->texture = texture;
              item->image->name = item->name.c_str();
              item->image->useFallback = {};
              item->image->streaming = false;
              item->image->streamedPartCount = 0;
              item->colour = *colour;
            }
          }
          std::filesystem::remove(path, error);
        }
      }
      if (item->image && item->colour == *colour) {
        lua_pushstring(vm, item->name.c_str());
        return luaReturnCount_e::ONE;
      }
    }
  }
  lua_pushnil(vm);
  return luaReturnCount_e::ONE;
}

struct capture_item {
  std::string mode;
  std::string map;
  std::string date;
  std::string name;
  std::filesystem::path path;
};

struct capture_slot {
  std::string name;
  std::filesystem::path source;
  std::filesystem::path cached;
  game::gfx::GfxImage *image{};
  unsigned int generation{};
  bool loading{};
  bool failed{};
};

std::mutex captures_mutex;
std::vector<capture_item> captures;
std::array<capture_slot, 13> capture_slots;
bool capture_scan_pending{};
std::chrono::steady_clock::time_point capture_last_scan{};

std::string to_utf8(const std::filesystem::path &path) {
  const std::u8string text = path.generic_u8string();
  return {text.begin(), text.end()};
}

std::filesystem::path capture_root() {
  return game::get_game_path() / "Screenshots";
}

void refresh_captures() {
  const auto now = std::chrono::steady_clock::now();
  if (capture_scan_pending || now - capture_last_scan < 1s)
    return;
  capture_scan_pending = true;
  capture_last_scan = now;
  const auto root = capture_root();
  scheduler::once(
      [root] {
        std::vector<capture_item> found;
        std::error_code error;
        auto entries = std::filesystem::recursive_directory_iterator(
            root, std::filesystem::directory_options::skip_permission_denied,
            error);
        const auto end = std::filesystem::recursive_directory_iterator{};
        while (!error && entries != end) {
          const auto &entry = *entries;
          const auto path = entry.path();
          if (entry.is_regular_file(error) && !entry.is_symlink(error)) {
            const auto extension =
                utils::string::to_lower(to_utf8(path.extension()));
            const auto relative = path.lexically_relative(root);
            if ((extension == ".png" || extension == ".jpg" ||
                 extension == ".jpeg" || extension == ".bmp" ||
                 extension == ".tga") &&
                std::distance(relative.begin(), relative.end()) == 4) {
              auto part = relative.begin();
              auto mode = to_utf8(*part++);
              auto map = to_utf8(*part++);
              auto date = to_utf8(*part);
              found.push_back({std::move(mode), std::move(map), std::move(date),
                               to_utf8(path.filename()), path});
            }
          }
          error.clear();
          entries.increment(error);
        }
        std::ranges::sort(found, [](const auto &a, const auto &b) {
          return std::tie(a.date, a.name, a.path) >
                 std::tie(b.date, b.name, b.path);
        });
        std::scoped_lock lock(captures_mutex);
        captures = std::move(found);
        capture_scan_pending = false;
      },
      scheduler::pipeline::async);
}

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
                   const std::filesystem::path &path,
                   int32_t max_width = PREVIEW_WIDTH) {
  const std::optional<std::string> data = fetch_preview_data(ugc_name, local);
  if (data) {
    try {
      const utils::image::image decoded = utils::image::load_image(*data);
      const int32_t width = static_cast<int32_t>(decoded.width);
      const int32_t height = static_cast<int32_t>(decoded.height);
      const int32_t scaled_width = std::min(width, max_width);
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

luaReturnCount_e list_captures(lua_State *) {
  std::scoped_lock lock(captures_mutex);
  refresh_captures();
  ui_scripting::table list;
  int index = 1;
  for (const auto &capture : captures) {
    ui_scripting::table item;
    item.set("id", to_utf8(capture.path.lexically_relative(capture_root())));
    item.set("mode", capture.mode);
    item.set("map", capture.map);
    item.set("date", capture.date);
    item.set("name", capture.name);
    list.set(index++, item);
  }
  ui_scripting::push_value(list);
  return luaReturnCount_e::ONE;
}

luaReturnCount_e capture_image(lua_State *vm) {
  const char *id = lua_tostring(vm, 1);
  const auto number = lua_tointeger(vm, 2);
  if (!id || number < 1 || static_cast<size_t>(number) > capture_slots.size()) {
    lua_pushnil(vm);
    return luaReturnCount_e::ONE;
  }

  std::scoped_lock lock(captures_mutex);
  const auto found =
      std::ranges::find_if(captures, [id](const capture_item &item) {
        return to_utf8(item.path.lexically_relative(capture_root())) == id;
      });
  if (found == captures.end()) {
    lua_pushnil(vm);
    return luaReturnCount_e::ONE;
  }

  auto &slot = capture_slots[number - 1];
  if (slot.source != found->path) {
    slot.source = found->path;
    if (slot.name.empty())
      slot.name = std::format("{}{}", CAPTURE_PREFIX, number);
    slot.cached.clear();
    slot.loading = true;
    slot.failed = false;
    const auto generation = ++slot.generation;
    const auto source = slot.source;
    const auto cached =
        game::get_appdata_path() / "cache" / "screenshots" /
        std::format("{}-{}-{}.png", GetCurrentProcessId(), number, generation);
    scheduler::once(
        [number, generation, source, cached] {
          const bool ready =
              cache_preview("", source, cached, number == 13 ? 1600 : 400);
          std::scoped_lock lock(captures_mutex);
          auto &slot = capture_slots[number - 1];
          if (slot.generation == generation) {
            slot.loading = false;
            slot.failed = !ready;
            if (ready)
              slot.cached = cached;
          } else {
            std::error_code error;
            std::filesystem::remove(cached, error);
          }
        },
        scheduler::pipeline::async);
  }

  if (!slot.cached.empty()) {
    const auto *base = game::db::xasset::DB_FindXAssetHeader(
                           XAssetType::IMAGE, "img_t7_mod_preview", false, 0)
                           .image;
    if (base && (slot.image || nonnull(game::db::xasset::pool::s_assetPools
                                           ->pools[+XAssetType::IMAGE]
                                           .freeHead))) {
      const auto texture =
          game::gfx::Gfx_LoadTextureFromPng(slot.cached.string().c_str());
      if (texture.basemap) {
        if (!slot.image)
          slot.image = static_cast<game::gfx::GfxImage *>(
              game::db::xasset::pool::DB_AssetPoolAlloc(XAssetType::IMAGE));
        else {
          game::gfx::Gfx_TexturePool_ReleaseRef(slot.image->texture, 0);
          slot.image->texture.basemap->release();
        }
        *slot.image = *base;
        slot.image->texture = texture;
        slot.image->name = slot.name.c_str();
      } else {
        slot.failed = true;
      }
      std::error_code error;
      std::filesystem::remove(slot.cached, error);
      slot.cached.clear();
    } else {
      slot.failed = true;
    }
  }
  if (slot.failed) {
    lua_pushboolean(vm, false);
  } else if (!slot.loading && slot.cached.empty() && slot.image) {
    lua_pushstring(vm, slot.name);
  } else {
    lua_pushnil(vm);
  }
  return luaReturnCount_e::ONE;
}

luaReturnCount_e open_capture_folder(lua_State *vm) {
  const auto root = capture_root();
  std::error_code error;
  std::filesystem::create_directories(root, error);
  lua_pushboolean(vm, !error && reinterpret_cast<INT_PTR>(ShellExecuteW(
                                    nullptr, L"open", root.c_str(), nullptr,
                                    nullptr, SW_SHOWNORMAL)) > 32);
  return luaReturnCount_e::ONE;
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
  if (name != nullptr && std::string_view(name).starts_with("boiii_neutral_")) {
    const auto item =
        std::ranges::find_if(menu_highlights, [name](const auto &entry) {
          return std::string_view(name) == entry.name;
        });
    if (item != menu_highlights.end())
      return item->image;
  }
  if (name != nullptr && std::string_view(name).starts_with(CAPTURE_PREFIX)) {
    std::scoped_lock lock(captures_mutex);
    const auto slot =
        std::ranges::find(capture_slots, name, &capture_slot::name);
    return slot != capture_slots.end() ? slot->image : nullptr;
  }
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
    static constexpr const luaL_Reg MENU_ACCENT_LIBRARY[] = {
        lua_state::luaL_LoggedReg<"BoiiiMenuAccent", "NeutralImage",
                                  get_neutral_highlight>(),
        {.name = nullptr, .function = nullptr},
    };
    static constexpr const luaL_Reg CAPTURE_LIBRARY[] = {
        lua_state::luaL_LoggedReg<"BoiiiScreenshots", "List", list_captures>(),
        lua_state::luaL_LoggedReg<"BoiiiScreenshots", "Image", capture_image>(),
        lua_state::luaL_LoggedReg<"BoiiiScreenshots", "OpenFolder",
                                  open_capture_folder>(),
        {.name = nullptr, .function = nullptr},
    };
    lua_state::register_library("ModsMenu", MODS_MENU_LIBRARY);
    lua_state::register_library("BoiiiMenuAccent", MENU_ACCENT_LIBRARY);
    lua_state::register_library("BoiiiScreenshots", CAPTURE_LIBRARY);
    scheduler::loop(request_installed_items, scheduler::pipeline::main, 1s);
  }
};
} // namespace mod_previews

REGISTER_COMPONENT(mod_previews::component)

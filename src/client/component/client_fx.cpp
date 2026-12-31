#include <std_include.hpp>

#include <game/game.hpp>
#include <loader/component_loader.hpp>

#include <utils/hook.hpp>

#include "asset_limits.hpp"

namespace client_fx {
namespace {
using namespace game::bg::cache;
using game::db::xasset::XAssetType;

template <auto Table, XAssetType Type> struct fx_list {
  static constexpr int32_t STOCK_SIZE = static_cast<int32_t>(
      std::extent_v<std::remove_reference_t<
          decltype(std::declval<bgCacheDataSet>().*Table)>>);

  struct extra_list {
    std::vector<void *> assets;
    std::unordered_map<uint32_t, int32_t> indices;
  };

  static inline std::array<extra_list, +bgCacheInstance::COUNT> extra;
  static inline utils::hook::detour register_hook;
  static inline utils::hook::detour unregister_hook;
  static inline utils::hook::detour get_index_hook;
  static inline utils::hook::detour get_asset_hook;

  static bool is_stock(const bgCacheInstance inst, const uint32_t hash) {
    const volatile auto &table = s_bgCache->get(inst).dataSet.*Table;
    return !table[STOCK_SIZE - 1].nameHash ||
           std::any_of(std::begin(table), std::end(table),
                       [&](const volatile auto &entry) {
                         return entry.nameHash == hash;
                       });
  }

  static int32_t register_stub(const bgCacheInstance inst, const char *name,
                               const bool add_ref) {
    const uint32_t hash = hashName(name);
    if (is_stock(inst, hash)) {
      return register_hook.invoke<int32_t>(inst, name, add_ref);
    }
    extra_list &list = extra[+inst];
    const auto entry = list.indices.find(hash);
    if (entry != list.indices.end()) {
      return entry->second;
    }
    void *asset =
        game::db::xasset::DB_FindXAssetHeader(Type, name, true, -1).data;
    if (!asset) {
      return 0;
    }
    list.assets.push_back(asset);
    return list.indices[hash] =
               STOCK_SIZE + static_cast<int32_t>(list.assets.size()) - 1;
  }

  static void unregister_stub(const bgCacheInstance inst, const char *name) {
    if (is_stock(inst, hashName(name))) {
      unregister_hook.invoke<void>(inst, name);
    }
  }

  static int32_t get_index_stub(const bgCacheInstance inst, const char *name) {
    const uint32_t hash = hashName(name);
    if (is_stock(inst, hash)) {
      return get_index_hook.invoke<int32_t>(inst, name);
    }
    const auto entry = extra[+inst].indices.find(hash);
    return entry != extra[+inst].indices.end() ? entry->second : 0;
  }

  static void *get_asset_stub(const bgCacheInstance inst, const int32_t index) {
    return index < STOCK_SIZE ? get_asset_hook.invoke<void *>(inst, index)
                              : extra[+inst].assets.at(index - STOCK_SIZE);
  }

  static void reset(const bgCacheInstance inst) {
    extra[+inst].assets.clear();
    extra[+inst].indices.clear();
  }

  static void create(const char *setting_key, const auto &register_symbol,
                     const auto &unregister_symbol, const auto &index_symbol,
                     const auto &asset_symbol) {
    const uint32_t size =
        asset_limits::get_configured_size(setting_key, STOCK_SIZE);
    for (extra_list &list : extra) {
      list.assets.reserve(size > STOCK_SIZE ? size - STOCK_SIZE : 0);
    }
    register_hook.create(register_symbol.get(), register_stub);
    unregister_hook.create(unregister_symbol.get(), unregister_stub);
    get_index_hook.create(index_symbol.get(), get_index_stub);
    get_asset_hook.create(asset_symbol.get(), get_asset_stub);
  }
};

using effects = fx_list<&bgCacheDataSet::clientFX, XAssetType::FX>;
using tag_effects = fx_list<&bgCacheDataSet::clientTagFxSet, XAssetType::TAGFX>;

utils::hook::detour init_hook;
utils::hook::detour get_name_hook;

void init_stub(const bgCacheInstance inst) {
  effects::reset(inst);
  tag_effects::reset(inst);
  init_hook.invoke<void>(inst);
}

const char *get_name_stub(const bgCacheInstance inst, const int32_t index) {
  if (index < effects::STOCK_SIZE) {
    return get_name_hook.invoke<const char *>(inst, index);
  }
  return *static_cast<const char **>(effects::get_asset_stub(inst, index));
}
} // namespace

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("client_fx");

  void post_unpack() override {
    effects::create("ap_client_fx", BG_Cache_RegisterClientFx,
                    BG_Cache_UnregisterClientFx, BG_Cache_GetClientFxIndex,
                    BG_Cache_GetClientFxForIndex);
    tag_effects::create("ap_client_tagfx", BG_Cache_RegisterClientTagFxSet,
                        BG_Cache_UnregisterClientTagFxSet,
                        BG_Cache_GetClientTagFxSetIndex,
                        BG_Cache_GetClientTagFxSetForIndex);
    init_hook.create(BG_Cache_Init.get(), init_stub);
    get_name_hook.create(BG_Cache_GetClientFxNameForIndex.get(), get_name_stub);

    if (game::is_client()) {
      utils::hook::set<int32_t>(game::relocate(0x14036945D), INT32_MAX - 1);
      utils::hook::set<int32_t>(game::relocate(0x1403B8C59), INT32_MAX - 1);
    }
  }
};
} // namespace client_fx

REGISTER_COMPONENT(client_fx::component)

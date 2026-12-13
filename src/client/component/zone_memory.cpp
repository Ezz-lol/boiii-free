#include <std_include.hpp>

#include <loader/component_loader.hpp>

#include <game/game.hpp>

#include <utils/hook.hpp>

namespace zone_memory {
namespace {
constexpr uint64_t GIB = 0x40000000;

utils::hook::detour create_pool_hook;
utils::hook::detour init_page_budget_hook;

uint64_t create_pool_stub(const char *name, const uint32_t flags, uint64_t size,
                          void *region) {
  static bool main_seen = false;
  static bool prt_seen = false;
  const std::string_view pool = name ? name : "";
  if (pool == "main" && flags == 0x1E && size == 2 * GIB &&
      !std::exchange(main_seen, true)) {
    size = 4 * GIB;
  } else if (pool == "gpu_prt" && flags == 0x7E && size == 18 * GIB &&
             !std::exchange(prt_seen, true)) {
    size = 30 * GIB;
  }
  return create_pool_hook.invoke<uint64_t>(name, flags, size, region);
}

void init_page_budget_stub(uint64_t bytes, const uint64_t arg) {
  if (bytes == 5 * GIB) {
    bytes = 8 * GIB;
  }
  init_page_budget_hook.invoke<void>(bytes, arg);
}
} // namespace

struct component final : client_component {
  DEFINE_COMPONENT_NAME("zone_memory");

  void post_unpack() override {
    create_pool_hook.create(game::pmem::PMem_CreatePool, create_pool_stub);
    init_page_budget_hook.create(game::pmem::PMem_InitPageBudget,
                                 init_page_budget_stub);
  }
};
} // namespace zone_memory

REGISTER_COMPONENT(zone_memory::component)

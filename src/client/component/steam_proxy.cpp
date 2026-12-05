#include <std_include.hpp>

#include <loader/component_loader.hpp>

#include <utils/concurrency.hpp>
#include <utils/flags.hpp>
#include <utils/hook.hpp>
#include <utils/nt.hpp>
#include <utils/string.hpp>

#include <steam/interface.hpp>
#include <steam/steam.hpp>

#include "steam_account.hpp"
#include "steam_proxy.hpp"

#include "scheduler.hpp"

#define NO_CHECK

namespace steam_proxy {
namespace {
utils::nt::library steam_client_module{};
utils::nt::library steam_overlay_module{};

steam::HSteamPipe steam_pipe = 0;
steam::HSteamUser global_user = 0;

steam::interface client_engine{};
steam::interface client_user{};
steam::interface client_utils{};
steam::interface client_friends{};
steam::interface client_ugc{};

constexpr uint32_t workshop_app_id = 311210;
constexpr uint32_t launch_app_id = 311210;
std::atomic_bool presence_active{false};

// real ISteamFriends from steamclient64.dll for rich presence/invites
steam::interface steam_friends_real{};

steam::client *steam_client{};
steam::ugc *steam_ugc{};

utils::concurrency::container<subscribed_item_map> subscribed_items;

// Steam callback interception via hook
std::mutex pending_connect_mutex;
std::string pending_connect_addr;
uint64_t pending_connect_friend_id{0}; // steam ID of whoever invited us

// Steam callback message struct (matches Valve's CallbackMsg_t)
struct callback_msg_t {
  int32_t steam_user;
  int callback_id;
  uint8_t *data;
  int data_size;
};

// Callback IDs we care about
constexpr int k_GameRichPresenceJoinRequested =
    337; // k_iSteamFriendsCallbacks + 37

struct game_rich_presence_join_requested_t {
  uint64_t steam_id_friend;
  char connect[256];
};

void handle_callback(const callback_msg_t *msg) {
  if (msg->callback_id == k_GameRichPresenceJoinRequested && msg->data &&
      msg->data_size >=
          static_cast<int>(sizeof(game_rich_presence_join_requested_t))) {
    const game_rich_presence_join_requested_t *join =
        reinterpret_cast<const game_rich_presence_join_requested_t *>(
            msg->data);
    std::string connect_str(join->connect);
    if (!connect_str.empty()) {
      std::scoped_lock lock(pending_connect_mutex);
      pending_connect_addr = connect_str;
      pending_connect_friend_id = join->steam_id_friend;
    }
  }
}

__declspec(noinline) bool seh_next_callback(void *get, void *free_last,
                                            const int32_t pipe,
                                            callback_msg_t *msg) {
  __try {
    if (!reinterpret_cast<bool (*)(int32_t, callback_msg_t *)>(get)(pipe,
                                                                   msg))
      return false;
    handle_callback(msg);
    reinterpret_cast<bool (*)(int32_t)>(free_last)(pipe);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

void pump_callbacks() {
  if (!steam_client_module || !steam_pipe)
    return;

  static void *const get =
      steam_client_module.get_proc<void *>("Steam_BGetCallback");
  static void *const free_last =
      steam_client_module.get_proc<void *>("Steam_FreeLastCallback");
  if (!get || !free_last)
    return;

  callback_msg_t msg{};
  for (int i = 0; i < 64; ++i) {
    if (!seh_next_callback(get, free_last, steam_pipe, &msg))
      break;
  }
}

enum class ownership_state {
  success,
  unowned,
  nosteam,
  error,
};

void set_pipe_app_id(const uint32_t app_id) {
  if (!client_utils) {
    return;
  }

  try {
    client_utils.invoke<void>("SetAppIDForCurrentPipe", app_id, false);
  } catch (...) {
  }
}

std::vector<std::filesystem::path> get_bo3_workshop_content_paths() {
  std::vector<std::filesystem::path> result;
  std::error_code ec;

  const std::filesystem::path game_path = game::get_game_path();
  const std::filesystem::path game_workshop_path =
      game_path.parent_path().parent_path() / "workshop" / "content" /
      game::APP_ID_STR;
  if (std::filesystem::exists(game_workshop_path, ec)) {
    result.push_back(game_workshop_path);
  }

  const std::filesystem::path steam_path =
      steam::SteamAPI_GetSteamInstallPath();
  if (!steam_path.empty()) {
    const std::filesystem::path steam_workshop_path =
        steam_path / "steamapps" / "workshop" / "content" / game::APP_ID_STR;
    if (std::filesystem::exists(steam_workshop_path, ec) &&
        std::find(result.begin(), result.end(), steam_workshop_path) ==
            result.end()) {
      result.push_back(steam_workshop_path);
    }
  }

  return result;
}

void merge_local_workshop_content(subscribed_item_map &map) {
  std::error_code ec;

  for (const std::filesystem::path &workshop_root :
       get_bo3_workshop_content_paths()) {
    for (const std::filesystem::directory_entry &entry :
         std::filesystem::directory_iterator(workshop_root, ec)) {
      if (ec || !entry.is_directory(ec)) {
        continue;
      }

      const std::string folder_name = entry.path().filename().string();
      if (folder_name.empty() ||
          !std::all_of(
              folder_name.begin(), folder_name.end(),
              [](const unsigned char c) { return std::isdigit(c) != 0; })) {
        continue;
      }

      const unsigned long long workshop_id =
          std::strtoull(folder_name.c_str(), nullptr, 10);
      subscribed_item &item = map[workshop_id];
      item.available = true;
      item.path = entry.path().string();
      item.state |= 0x5;
    }
  }
}

void *load_client_engine() {
  if (!steam_client_module)
    return nullptr;

  for (int i = 1; i <= 999; ++i) {
    std::string name =
        utils::string::va("CLIENTENGINE_INTERFACE_VERSION%03i", i);
    void *const temp_client_engine = steam_client_module.invoke<void *>(
        "CreateInterface", name.data(), nullptr);
    if (temp_client_engine)
      return temp_client_engine;
  }

  return nullptr;
}

void load_client() {
  SetEnvironmentVariableA("SteamAppId", game::APP_ID_STR.data());

  const std::filesystem::path steam_path =
      steam::SteamAPI_GetSteamInstallPath();
  if (steam_path.empty())
    return;

  utils::nt::library::load(steam_path / "tier0_s64.dll");
  utils::nt::library::load(steam_path / "vstdlib_s64.dll");
  steam_overlay_module =
      utils::nt::library::load(steam_path / "gameoverlayrenderer64.dll");
  steam_client_module =
      utils::nt::library::load(steam_path / "steamclient64.dll");
  if (!steam_client_module)
    return;

  client_engine = load_client_engine();
  if (!client_engine)
    return;

  steam_pipe =
      steam_client_module.invoke<steam::HSteamPipe>("Steam_CreateSteamPipe");
  global_user = steam_client_module.invoke<steam::HSteamUser>(
      "Steam_ConnectToGlobalUser", steam_pipe);

  client_user = client_engine.invoke<void *>(8, global_user, steam_pipe);
  client_utils = client_engine.invoke<void *>(14, steam_pipe);
  client_friends = client_engine.invoke<void *>(13, global_user, steam_pipe);
  client_ugc = client_engine.invoke<void *>(62, global_user, steam_pipe);
  set_pipe_app_id(workshop_app_id);
}

void do_cleanup() {
  client_engine = nullptr;
  client_user = nullptr;
  client_utils = nullptr;
  client_friends = nullptr;
  client_ugc = nullptr;
  steam_friends_real = nullptr;

  steam_pipe = 0;
  global_user = 0;

  steam_client = nullptr;
  steam_ugc = nullptr;
}

bool perform_cleanup_if_needed() {
  if (steam_client)
    return true;

  if (steam_client_module && steam_pipe && global_user &&
      steam_client_module.invoke<bool>("Steam_BConnected", global_user,
                                       steam_pipe) &&
      steam_client_module.invoke<bool>("Steam_BLoggedOn", global_user,
                                       steam_pipe)) {
    return false;
  }

  do_cleanup();
  return true;
}

void clean_up_on_error() {
  scheduler::schedule(
      [] {
        if (perform_cleanup_if_needed()) {
          return scheduler::COND_END;
        }

        return scheduler::COND_CONTINUE;
      },
      scheduler::pipeline::main);
}

ownership_state start_mod_unsafe(const std::string &title, size_t app_id) {
  if (!client_utils || !client_user) {
    return ownership_state::nosteam;
  }

  app_id = launch_app_id;

  if (!steam_account::is_enabled()) {
    return ownership_state::success;
  }

  if (!steam_account::owns_game()) {
    return ownership_state::unowned;
  }

  set_pipe_app_id(static_cast<uint32_t>(app_id));
  const auto _0 = gsl_lite::finally([] { set_pipe_app_id(workshop_app_id); });

  char our_directory[MAX_PATH] = {0};
  GetCurrentDirectoryA(sizeof(our_directory), our_directory);

  const utils::nt::library self =
      utils::nt::library::get_by_address(start_mod_unsafe);
  const std::filesystem::path path = self.get_path();
  const char *cmdline = utils::string::va(
      "\"%s\" -proc %d", path.generic_string().data(), GetCurrentProcessId());

  steam::game_id game_id;
  game_id.raw.type = 0; // k_EGameIDTypeApp
  game_id.raw.app_id = app_id & 0xFFFFFF;
  game_id.raw.mod_id = 0;

  client_user.invoke<bool>("SpawnProcess", path.generic_string().data(),
                           cmdline, our_directory, &game_id.bits, title.data(),
                           0, 0, 0);

  presence_active = true;
  return ownership_state::success;
}

ownership_state start_mod(const std::string &title, const size_t app_id) {
  __try {
    return start_mod_unsafe(title, app_id);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    do_cleanup();
    return ownership_state::error;
  }
}

void evaluate_ownership_state(const ownership_state state) {
#if defined(DEV_BUILD) || defined(NO_CHECK)
  (void)state;
#else
  switch (state) {
  case ownership_state::nosteam:
  // throw std::runtime_error("Steam must be running to play this game!");
  case ownership_state::unowned:
  // throw std::runtime_error("You must own the game on steam to play this
  // mod!");
  case ownership_state::error:
  // throw std::runtime_error("Failed to verify ownership of the game!");
  case ownership_state::success:
    break;
  }
#endif
}
} // namespace

struct component final : client_component {
  DEFINE_COMPONENT_NAME("steam_proxy");

  void post_load() override {
    load_client();
    perform_cleanup_if_needed();
  }

  void post_unpack() override {
    const ownership_state res = start_mod("\xE2\x98\x84\xEF\xB8\x8F"
                                          " BOIII"s,
                                          steam::SteamUtils()->GetAppID());
    evaluate_ownership_state(res);
    clean_up_on_error();
  }

  void pre_destroy() override {
    if (steam_client) {
      if (global_user) {
        steam_client->ReleaseUser(steam_pipe, global_user);
      }

      steam_client->BReleaseSteamPipe(steam_pipe);
    } else if (steam_client_module && steam_pipe) {
      if (global_user) {
        steam_client_module.invoke<void>("Steam_ReleaseUser", steam_pipe,
                                         global_user);
      }

      (void)steam_client_module.invoke<bool>("Steam_BReleaseSteamPipe",
                                             steam_pipe);
    }
  }

  component_priority priority() const override {
    return component_priority::steam_proxy;
  }
};

const utils::nt::library &get_overlay_module() { return steam_overlay_module; }

bool is_presence_active() { return presence_active; }

bool set_rich_presence(const std::string &key, const std::string &value) {
  if (!presence_active)
    return false;
  if (steam_friends_real) {
    try {
      return steam_friends_real.invoke<bool>(43, key.c_str(), value.c_str());
    } catch (...) {
    }
  }
  if (client_friends) {
    try {
      return client_friends.invoke<bool>("SetRichPresence", launch_app_id,
                                         key.c_str(), value.c_str());
    } catch (...) {
    }
  }
  return false;
}

void clear_rich_presence() {
  if (!presence_active)
    return;
  if (steam_friends_real) {
    try {
      steam_friends_real.invoke<void>(44);
      return;
    } catch (...) {
    }
  }
  if (client_friends) {
    try {
      client_friends.invoke<void>("ClearRichPresence", launch_app_id);
    } catch (...) {
    }
  }
}

const char *get_player_name() {
  if (client_friends) {
    return client_friends.invoke<const char *>("GetPersonaName");
  }

  return "";
}

void initialize() {
  if (!steam_client_module)
    return;

  steam_client = steam_client_module.invoke<steam::client *>(
      "CreateInterface", "SteamClient017", nullptr);
  if (!steam_client)
    return;

  steam_pipe = steam_client->CreateSteamPipe();
  global_user = steam_client->ConnectToGlobalUser(steam_pipe);

  steam::interface rc(static_cast<void *>(steam_client));
  void *fp = rc.invoke<void *>(8, global_user, steam_pipe, "SteamFriends015");
  if (fp)
    steam_friends_real = steam::interface(fp);
}

void create_ugc() {
  if (!steam_client)
    return;

  void *ugc = steam_client->GetISteamUGC(global_user, steam_pipe,
                                         "STEAMUGC_INTERFACE_VERSION008");
  steam_ugc = static_cast<steam::ugc *>(ugc);
}

void update_map_client(subscribed_item_map &map) {
  const uint32_t app_id = workshop_app_id;
  const unsigned int num_items =
      client_ugc.invoke<uint32_t>("GetNumSubscribedItems", app_id);

  if (!num_items) {
    return;
  }

  std::vector<uint64_t> ids;
  ids.resize(num_items);

  unsigned int result = client_ugc.invoke<uint32_t>(
      "GetSubscribedItems", app_id, ids.data(), num_items);
  result = std::min(num_items, result);

  for (uint32_t i = 0; i < result; ++i) {
    char buffer[0x1000] = {0};
    subscribed_item item{};

    item.state = client_ugc.invoke<uint32_t>("GetItemState", app_id, ids[i]);
    item.available = client_ugc.invoke<bool>("GetItemInstallInfo", app_id,
                                             ids[i], &item.size_on_disk, buffer,
                                             sizeof(buffer), &item.time_stamp);
    item.path = buffer;

    map[ids[i]] = std::move(item);
  }
}

void update_map_steam(subscribed_item_map &map) {
  const uint32_t num_items = steam_ugc->GetNumSubscribedItems();

  if (!num_items) {
    return;
  }

  std::vector<uint64_t> ids;
  ids.resize(num_items);

  uint32_t result = steam_ugc->GetSubscribedItems(ids.data(), num_items);
  result = std::min(num_items, result);

  for (uint32_t i = 0; i < result; ++i) {
    char buffer[0x1000] = {0};
    subscribed_item item{};

    item.state = steam_ugc->GetItemState(ids[i]);
    item.available = steam_ugc->GetItemInstallInfo(
        ids[i], &item.size_on_disk, buffer, sizeof(buffer), &item.time_stamp);
    item.path = buffer;

    map[ids[i]] = std::move(item);
  }
}

void update_subscribed_items() {
  subscribed_item_map map{};

  const auto _ = gsl_lite::finally([&] {
    subscribed_items.access(
        [&](subscribed_item_map &items) { items = std::move(map); });
  });

  try {
    if (client_ugc) {
      update_map_client(map);
    } else if (steam_ugc) {
      update_map_steam(map);
    }

    merge_local_workshop_content(map);
  } catch (...) {
    client_ugc = {};
    merge_local_workshop_content(map);
  }
}

void access_subscribed_items(
    const std::function<void(const subscribed_item_map &)> &callback) {
  subscribed_items.access(callback);
}

std::string get_pending_game_invite(uint64_t *out_friend_id) {
  if (out_friend_id)
    *out_friend_id = 0;

  pump_callbacks();

  {
    std::scoped_lock lock(pending_connect_mutex);
    if (!pending_connect_addr.empty()) {
      const std::string result = std::move(pending_connect_addr);
      pending_connect_addr.clear();
      if (out_friend_id)
        *out_friend_id = pending_connect_friend_id;
      pending_connect_friend_id = 0;
      return result;
    }
  }

  return "";
}

std::string get_pending_game_invite() {
  return get_pending_game_invite(nullptr);
}

} // namespace steam_proxy

REGISTER_COMPONENT(steam_proxy::component)

#include <std_include.hpp>

#include <component/lua/lua_state.hpp>
#include <loader/component_loader.hpp>

// Adds stubbed variations of miscellaneous lua library API functions seen in
// T7Recharged. These would be useless in boiii, so can be safely stubbed.
namespace lualibs {
using namespace game::lua::hks;
using namespace game::lua;
luaReturnCount_e lua_stub_func([[maybe_unused]] lua_State *s) {

  return luaReturnCount_e::NONE;
}

luaReturnCount_e lua_return_true(lua_State *s) {
  lua_pushboolean(s, htrue);
  return luaReturnCount_e::ONE;
}

luaReturnCount_e lua_return_empty(lua_State *s) {
  lua_pushstring(s, "");
  return luaReturnCount_e::ONE;
}

class component final : public generic_component {
  DEFINE_COMPONENT_NAME("lua/lualibs");

public:
  void post_unpack() override {
    static constexpr const luaL_Reg HotReloadLibrary[] = {
        lua_state::luaL_LoggedReg<"HotReload", "Start", lua_stub_func>(),
        {nullptr, nullptr},
    };
    lua_state::register_library("HotReload", HotReloadLibrary);

    // The game makes no web requests. An empty answer is what these gave when a
    // request failed
    static constexpr const luaL_Reg AxiosLibrary[] = {
        lua_state::luaL_LoggedReg<"Axios", "Get", lua_return_empty>(),
        lua_state::luaL_LoggedReg<"Axios", "GetEncrypted", lua_return_empty>(),
        lua_state::luaL_LoggedReg<"Axios", "GetRetrieve", lua_return_empty>(),
        lua_state::luaL_LoggedReg<"Axios", "GetUpdate", lua_return_empty>(),
        lua_state::luaL_LoggedReg<"Axios", "GetUpdateEncrypted",
                                  lua_return_empty>(),
        lua_state::luaL_LoggedReg<"Axios", "Ping", lua_return_empty>(),
        lua_state::luaL_LoggedReg<"Axios", "Post", lua_return_empty>(),
        lua_state::luaL_LoggedReg<"Axios", "PostEncrypted", lua_return_empty>(),
        {nullptr, nullptr},
    };
    lua_state::register_library("Axios", AxiosLibrary);

    static constexpr const luaL_Reg DiscordRPCLibrary[] = {
        lua_state::luaL_LoggedReg<"DiscordRPC", "ClearPresence",
                                  lua_return_true>(),
        lua_state::luaL_LoggedReg<"DiscordRPC", "Enable", lua_return_true>(),
        lua_state::luaL_LoggedReg<"DiscordRPC", "GetJoinSecret",
                                  lua_return_true>(),
        lua_state::luaL_LoggedReg<"DiscordRPC", "IsAvailable",
                                  lua_return_true>(),
        lua_state::luaL_LoggedReg<"DiscordRPC", "OpenInvitePlayers",
                                  lua_return_true>(),
        lua_state::luaL_LoggedReg<"DiscordRPC", "Shutdown", lua_return_true>(),
        {nullptr, nullptr},
    };
    lua_state::register_library("DiscordRPC", DiscordRPCLibrary);

    static constexpr const luaL_Reg UIErrorHashLibrary[] = {
        lua_state::luaL_LoggedReg<"UIErrorHash", "Remove", lua_stub_func>(),
        {nullptr, nullptr},
    };
    lua_state::register_library("UIErrorHash", UIErrorHashLibrary);

    static constexpr const luaL_Reg VideoLibrary[] = {
        lua_state::luaL_LoggedReg<"Video", "HookVideoPath", lua_return_true>(),
        {nullptr, nullptr},
    };
    lua_state::register_library("Video", VideoLibrary);
  }
};
} // namespace lualibs

REGISTER_COMPONENT(lualibs::component)

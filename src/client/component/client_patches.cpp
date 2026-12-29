#include <std_include.hpp>

#include <atomic>
#include <cstdint>
#include <loader/component_loader.hpp>

#include "command.hpp"
#include "party.hpp"
#include "scheduler.hpp"

#include <game/impl/cg/cg.hpp>
#include <game/impl/cl/cl.hpp>
#include <game/impl/in/in.hpp>
#include <game/impl/snd/sd/sd.hpp>
#include <game/impl/snd/snd.hpp>
#include <game/impl/sv/sv.hpp>
#include <game/utils.hpp>

#include <utils/hook.hpp>
#include <utils/string.hpp>

#include <mmsystem.h>
#include <wbemcli.h>

namespace client_patches {
namespace {

utils::hook::detour preload_map_hook;

game::EngineDependentDvar cl_yaw_speed;
game::EngineDependentDvar cl_pitch_speed;
game::EngineDependentDvar cg_splitscreen_letterbox;

// Views are only resized when the screen layout changes, so refresh them the
// same way the engine does when splitscreen_horizontal changes
void handle_splitscreen_letterbox_toggle(
    [[maybe_unused]] game::EngineDependentDvarMut dvar) {
  game::cg::CG_ResolutionChanged(true);
  game::cl::CL_SetupScreenPlacements();
}

const game::cg::ClientViewParams *
CG_GetLocalClientViewParams_Stub(game::LocalClientNum_t localClientNum,
                                 int32_t viewIndex, int32_t viewCount) {
  return game::cg::CG_GetLocalClientViewParams_Impl(
      localClientNum, viewIndex, viewCount,
      cg_splitscreen_letterbox.get_bool());
}

void stop_intro_if_needed() {
  if (game::com::Com_SessionMode_GetMode() == game::eModes::ZOMBIES ||
      game::com::Com_SessionMode_GetMode() == game::eModes::CAMPAIGN) {
    scheduler::once(
        [] {
          scheduler::schedule(
              [] {
                if (game::sys::Sys_IsDatabaseReady()) {
                  game::cinematic::Cinematic_StopPlayback(0, true);
                  return scheduler::COND_END;
                }
                return scheduler::COND_CONTINUE;
              },
              scheduler::pipeline::main);
        },
        scheduler::pipeline::main, 15s);
  }
}

// Playlist matches throw away gametype settings that change mid-match, but a
// dedicated server's own rules are the real ones, so after a map vote to
// another mode we'd keep its stock settings instead
bool is_playlist_game_mode_stub() {
  return !party::cl_connected_to_dedi.get_bool() &&
         game::com::Com_SessionMode_IsPlaylistGameMode();
}

void preload_map_stub(game::LocalClientNum_t local_client_num,
                      const char *mapname, const char *gametype) {
  game::com::gts::Com_GametypeSettings_SetGametype(gametype, true);
  stop_intro_if_needed();
  preload_map_hook.invoke(local_client_num, mapname, gametype);
}

void reduce_process_affinity() {
  const DWORD_PTR affinity =
      (1ULL << std::min(std::thread::hardware_concurrency(), 4U)) - 1;
  SetProcessAffinityMask(GetCurrentProcess(), affinity);
}

void reset_process_affinity() {
  DWORD_PTR affinity_proc = 0;
  DWORD_PTR affinity_sys = 0;
  GetProcessAffinityMask(GetCurrentProcess(), &affinity_proc, &affinity_sys);
  SetProcessAffinityMask(GetCurrentProcess(), affinity_sys);
}

void fix_amd_cpu_stuttering() {
  scheduler::once(
      [] {
        reduce_process_affinity();
        scheduler::once(reset_process_affinity, scheduler::pipeline::main, 1s);
      },
      scheduler::pipeline::main);
}

void *get_hero_loadout_item_stub(const int32_t hero_index,
                                 const int32_t item_type,
                                 const int32_t item_index, const int32_t mode) {
  static uint8_t empty_item[0xA8]{};
  void *item =
      game::bg::BG_GetHeroLoadoutItem(hero_index, item_type, item_index, mode);
  return item ? item : empty_item;
}

void *get_character_body_type_stub(const game::eModes mode,
                                   const uint32_t index) {
  static uint8_t empty_bodies[64 * 0xA8]{};
  static void *empty_type[0x1C0 / sizeof(void *)]{};
  empty_type[0xB0 / sizeof(void *)] = empty_bodies;
  void *type = game::bg::BG_GetCharacterBodyType(mode, index);
  return type ? type : empty_type;
}

bool is_mod_loaded_stub() { return false; }

void patch_is_mod_loaded_checks() {
  static constexpr uintptr_t IS_MOD_LOADED_ADDRESSES[] = {
      0x1420EAD04, 0x1420EAD24, 0x1420EAC64, 0x1420EAC34, 0x1420EA6D7,
      0x1413E6A74, 0x1415E7EDB, 0x1415E87DB, 0x1415EBAE9, 0x1415F1F29,
      0x1415F1FD9, 0x1415F20A0, 0x1415F7F60, 0x141A80D1D, 0x141A9AD29,
      0x141E93C6B, 0x141E9C1EE, 0x141EA4FA9, 0x141EBF00D, 0x1420EA69D,
  };

  for (const uintptr_t &address : IS_MOD_LOADED_ADDRESSES) {
    utils::hook::call(game::relocate(address), is_mod_loaded_stub);
  }
}

float cl_key_state_yaw_speed_stub(void *key) {
  return game::cl::CL_KeyState(key) * cl_yaw_speed.get_float();
}

float cl_key_state_pitch_speed_stub(void *key) {
  return game::cl::CL_KeyState(key) * cl_pitch_speed.get_float();
}

void stub_func() {}

utils::hook::detour sd_alloc_block_hook;

utils::hook::detour sd_free_hook;

utils::hook::detour sd_alloc_sanity_hook;

/*
  The sound driver's aligned allocation pool is well-optimized and generally
  effective.

  However, when a high quantity of sounds are loaded with tail padding,
  allocation blocks can become highly fragmented. This can result in an
  attempted allocation to fail where there is sufficient remaining capacity in
  the pool, but insufficient contiguous free space to satisfy the allocation
  request.

  To resolve this, the best approach would be to implement a defragmentation
  routine that can be called when an allocation fails due to fragmentation. This
  routine would consolidate free blocks in the pool to create larger contiguous
  free spaces, allowing subsequent allocation attempts to succeed.

  Unfortunately, this is not feasible with the SD allocator pool, as
  pointers to allocations are passed directly to the caller. Defragmentation
  would therefore cause all existing pointers to become invalid, leading to
  crashes and other undefined behavior.

  The best way to have implemented the pool would have been to either:
  1. Store the allocation pointers in an acting allocator struct, and instead
     return `sd_byte**` to callers, allowing the allocator to defragment as
  needed
  2. To use an allocation ID-based system where unique identifiers are returned
     to callers for a given allocation and can then be passed to the allocator
  to receive the pointer to the _current_ allocation address
  3. To implement a more traditional heap allocator with headers for each block
  that could be moved around in memory as needed.

  Because an allocator was not used in the engine which would allow
  defragmentation, and manually re-implementing and patching a large portion of
  the entire sound driver architecture to use e.g. `sd_byte**` allocation
  pointers is infeasible outside of a full decompilation project, the
  time-sensitive solution seems to be to replace the pool allocator entirely
  with a standard heap allocator (malloc/free).
*/
void replace_sd_allocator() {
  // Don't do sanity checks on the engine's sound allocation
  // pool, as we are replacing the allocator entirely
  sd_alloc_sanity_hook.create(game::snd::sd::SD_AllocSanity.get(), stub_func);
  sd_alloc_block_hook.create(game::snd::sd::SD_Alloc.get(),
                             game::snd::sd::SD_HeapAlloc);
  sd_free_hook.create(game::snd::sd::SD_Free.get(), game::snd::sd::SD_HeapFree);
}

utils::hook::detour snd_queue_add_hook;
void snd_queue_add_stub(game::snd::SndQueue *queue,
                        game::snd::cmd::SndCommandType cmd, uint32_t size,
                        game::snd::cmd::SndCommand *data) {
  game::snd::cmd::SndQueueBuffers *const buffers = queue->buffers;
  if (buffers != nullptr && buffers->freeList == nullptr) {
    game::snd::cmd::SndCommandBuffer *const buffer =
        static_cast<game::snd::cmd::SndCommandBuffer *>(
            _aligned_malloc(sizeof(game::snd::cmd::SndCommandBuffer), 64));
    if (buffer != nullptr) {
      std::memset(buffer, 0, sizeof(*buffer));
      buffer->buffers = buffers;
      game::snd::SND_QueueBufferFree(buffers, buffer);
    }
  }
  snd_queue_add_hook.invoke(queue, cmd, size, data);
}

utils::hook::detour live_delayed_com_error_hook;
void live_delayed_com_error_stub(const char *comErrorString, int32_t code) {
  void *return_address = _ReturnAddress();
  game::println(
      "Live_DelayedComError called from 0x{} with message: {} and code: {}",
      return_address, comErrorString, code);

  live_delayed_com_error_hook.invoke(comErrorString, code);
}

utils::hook::detour CG_SightTrace_Safe_hook;
bool CG_SightTrace_Safe(int32_t *hitNum, const game::vec3_t *start,
                        const game::vec3_t *end, game::contents_t mask,
                        game::cm::trace_t *trace) {
  game::cm::clipMap_t *cm = *game::cm::cm;
  if (cm == nullptr) {
    return *hitNum != 0;
  }

  return CG_SightTrace_Safe_hook.invoke<bool>(hitNum, start, end, mask, trace);
}

utils::hook::detour CM_SightTraceThroughTree_Safe_hook;
int32_t CM_SightTraceThroughTree_Safe(const game::cm::traceWork_t *tw,
                                      int32_t clipmapNodeNum,
                                      const game::vec3_t *p1_,
                                      const game::vec3_t *p2,
                                      game::cm::trace_t *trace) {
  game::cm::clipMap_t *cm = *game::cm::cm;
  if (cm == nullptr || (clipmapNodeNum >= 0 && cm->nodes == nullptr) ||
      std::cmp_greater(clipmapNodeNum, cm->numNodes)) {
    return 0;
  }

  return CM_SightTraceThroughTree_Safe_hook.invoke<int32_t>(tw, clipmapNodeNum,
                                                            p1_, p2, trace);
}

template <auto &allocation,
          typename T = std::remove_reference_t<decltype(allocation)>>
T *return_static_alloc([[maybe_unused]] size_t size) {
  assert(sizeof(T) >= size &&
         "Size of static allocation must be >= size of heap allocation");

  // NOLINTNEXTLINE(readability-redundant-parentheses)
  return &allocation;
}

template <auto &allocation,
          typename T = std::remove_reference_t<decltype(allocation)>>
T *Hunk_UserAlloc_ReturnStaticAllocation(
    [[maybe_unused]] game::hunk::HunkUser *user, [[maybe_unused]] size_t size,
    [[maybe_unused]] int32_t alignment, [[maybe_unused]] const char *name) {

  assert(sizeof(T) >= size + alignment_size(size, alignment) &&
         "Size of static allocation must be >= size of heap allocation");

  // NOLINTNEXTLINE(readability-redundant-parentheses)
  return &allocation;
}

template <auto &allocation, typename T = std::remove_extent_t<
                                std::remove_reference_t<decltype(allocation)>>>

T *Hunk_UserAlloc_ReturnStaticAllocation_FirstNull(
    [[maybe_unused]] game::hunk::HunkUser *user, [[maybe_unused]] size_t size,
    [[maybe_unused]] int32_t alignment, [[maybe_unused]] const char *name) {
  assert(sizeof(T) >= size + alignment_size(size, alignment) &&
         "Size of static allocation must be >= size of heap allocation");
  static std::atomic_uint32_t next_alloc_index = 0;

  // NOLINTNEXTLINE(readability-redundant-parentheses)
  T *result = &allocation[next_alloc_index.load(std::memory_order_acquire)];

  next_alloc_index.fetch_add(1, std::memory_order_release);
  // NOLINTNEXTLINE(readability-redundant-parentheses)
  uint32_t storage_len = std::size(allocation);
  next_alloc_index.compare_exchange_strong(
      storage_len, 0, std::memory_order_release, std::memory_order_acquire);

  return result;
}

template <auto &allocation,
          typename T = std::remove_reference_t<decltype(allocation)>>
void Hunk_UserFree_ResetGlobal([[maybe_unused]] game::hunk::HunkUser *user,
                               T *ptr) {
  memset(ptr, 0, sizeof(T));
}

// TODO: use when TAC protection removed
// utils::hook::detour AllocatePerLocalClientMemory_hook;

/*
  Store allocation pointers protected by Treyarch's anticheat (TAC) in our own
  globals.

  Allocation pointers protected by TAC are stored on the stack with de/encrypted
  stack offset computed with original, unprotected address where the allocation
  pointer would usually be stored.

  As such, and where de/encryption routines vary at each access and allocation,
  and are dependent on access occurring in the specific location of
  de/encryption, we cannot feasibly access these globals in boiii.

  To circumvent this, rather than allocate these pools at a varying address on
  the heap, we can instead statically allocate each pool and return the address
  to our allocation where the pool would be dynamically allocated in the base
  game.

  We then clear each pool with `memset(pool, 0, sizeof(pool));` where it would
  be freed in the basegame by hooking its corresponding free call in the engine.
*/
void store_tac_protected_allocs() {
  /*
     TODO: remove TAC protection and use this re-implementation
    AllocatePerLocalClientMemory_hook.create(
      game::cl::AllocatePerLocalClientMemory.get(),
      game::cl::AllocatePerLocalClientMemory_Impl);
  */

  /*
     TODO: remove this block and the `Hunk_UserAlloc_ReturnStaticAllocation` and
    `Hunk_UserAlloc_ReturnStaticAllocation_FirstNull` functions after TAC
    protection removed
  */
  {
    utils::hook::call(game::cg::CG_AllocateClientMemory.offset(0x39),
                      Hunk_UserAlloc_ReturnStaticAllocation<game::cg::cgArray>);
    utils::hook::call(
        game::cg::CG_AllocateClientMemory.offset(0x18D3),

        Hunk_UserAlloc_ReturnStaticAllocation<game::cg::cgsArray>);
    utils::hook::call(
        game::cg::CG_AllocateClientMemory.offset(0x315F),
        Hunk_UserAlloc_ReturnStaticAllocation<game::cg::cg_viewModelArray>);
    utils::hook::call(
        game::cg::CG_AllocateClientMemory.offset(0x3180),
        Hunk_UserAlloc_ReturnStaticAllocation<game::cg::cg_attachmentsArray>);
    utils::hook::call(game::cg::CG_InitAndAllocCGEntsArray.offset(0x65),

                      Hunk_UserAlloc_ReturnStaticAllocation_FirstNull<
                          game::cg::cg_entitiesArray>);
  }

  // CG global hunk frees
  {
    utils::hook::call(game::cg::CG_FreeClientMemory.offset(0x83),
                      Hunk_UserFree_ResetGlobal<game::cg::cg_attachmentsArray>);
    utils::hook::call(game::cg::CG_FreeClientMemory.offset(0x92),

                      Hunk_UserFree_ResetGlobal<game::cg::cg_viewModelArray>);
    utils::hook::call(game::cg::CG_FreeClientMemory.offset(0x1998),

                      Hunk_UserFree_ResetGlobal<game::cg::cgsArray>);
    utils::hook::call(game::cg::CG_FreeClientMemory.offset(0x3133),
                      Hunk_UserFree_ResetGlobal<game::cg::cgArray>);

    utils::hook::jump(game::cg::CG_FreeCGEnts.get(),
                      game::cg::CG_FreeCGEnts_Impl);
    utils::hook::jump(game::cg::CG_ClearCGEnts.get(),
                      game::cg::CG_ClearCGEnts_Impl);
  }

  /*
     SV game level allocations.
     These never seem to be freed as far as I can tell. They would be
     automatically freed on application exit, so most likely this is how they
     are being freed.
  */
  {
    utils::hook::call(
        game::G_InitGame.offset(game::select(0x1CAE, 0x0)),
        return_static_alloc<game::level::g_entities_cl_allocation>);
  }
}

template <const int32_t NonZeroVal>
  requires(NonZeroVal != 0)
int32_t Dvar_GetInt_NonZero(game::EngineDependentDvar dvar) {
  const int32_t val = game::Dvar_GetInt(dvar);
  return val ? val : NonZeroVal;
}

utils::hook::detour TaskManager2_ProcessDemonwareTask_hook;
void TaskManager2_ProcessDemonwareTask_Safe(game::dw::TaskRecord *task) {
  if (task != nullptr &&
      (task->state != game::dw::TaskState::INPROGRESS ||
       (task->remoteTask.m_ptr != nullptr &&
        task->remoteTask.m_ptr->vtbl != nullptr &&
        task->remoteTask.m_ptr->vtbl->checkTimeout != nullptr))) {
    TaskManager2_ProcessDemonwareTask_hook.invoke(task);
  }
}

void fix_mapswitch_crashes() {
  /*
   Ensure level clipmap nodes non-null prior to access attempt in trace.
   Fixes rare crash on access attempt during map switch.
 */
  CM_SightTraceThroughTree_Safe_hook.create(
      game::cm::CM_SightTraceThroughTree.get(), CM_SightTraceThroughTree_Safe);
  /*
    Ensure level clipmap non-null prior to access attempt in trace.
    Fixes rare crash on access attempt during map switch.
  */
  CG_SightTrace_Safe_hook.create(game::cg::CG_SightTracePoint.get(),
                                 CG_SightTrace_Safe);
  /*
    Fix divide by zero error triggered by `netchan_emergencyfreepercent` value
    set to 0
  */
  constexpr const int32_t NETCHAN_EMERGENCYFREEPERCENT_DEFAULT_VAL = 10;
  utils::hook::call(
      game::net::Netchan_AllocMessage.offset(0x31),
      reinterpret_cast<void *>(
          Dvar_GetInt_NonZero<NETCHAN_EMERGENCYFREEPERCENT_DEFAULT_VAL>));

  TaskManager2_ProcessDemonwareTask_hook.create(
      game::dw::task::TaskManager2_ProcessDemonwareTask.get(),
      TaskManager2_ProcessDemonwareTask_Safe);
}

utils::hook::detour SV_MapRestart_f_hook;

// The Zombies lobby can leave com_maxclients marked modified even when the
// server already allocated that many slots. Ignore the stale flag only here
// so fast_restart can reuse the map without changing the dvar for other users.
bool restart_requires_client_resize(const game::encryptedDvar_t *dvar) {
  if (!dvar) {
    return false;
  }

  const auto *limit = dvar->resolve();
  const bool modified = limit->modified();
  if (!modified || !game::com::Com_SessionMode_IsMode(game::eModes::ZOMBIES)) {
    return modified;
  }

  const auto allocated = game::sv::svs->clientCount;
  return !game::validate_count(allocated) || allocated == 0 ||
         limit->current().integer() != allocated ||
         limit->latched().integer() != allocated;
}

inline constexpr std::string_view TDM_GAMETYPE = "tdm";
inline constexpr std::string_view ZCLASSIC_GAMETYPE = "zclassic";
inline constexpr std::string_view CAMPAIGN_GAMETYPE = "cp";
inline constexpr std::string_view MULTIPLAYER_MAP_PREFIX = "mp_";
inline constexpr std::string_view ZOMBIES_MAP_PREFIX = "zm_";
inline constexpr std::string_view CAMPAIGN_MAP_PREFIX = "cp_";
void SV_MapRestart_f_RotateOrDefault() {
  if (game::get_sv_running() &&
      !game::com::Com_SessionMode_IsMode(game::eModes::COUNT) /* main menu */) {
    std::string_view curr_gametype = TDM_GAMETYPE;
    const std::string_view curr_mapname =
        game::get_mapname().value_or("mp_nuketown");

    const std::optional<std::string_view> gametype_dvar_val = game::gametype();
    if (gametype_dvar_val.has_value()) {
      curr_gametype = gametype_dvar_val.value();

    } else if (!utils::string::starts_with(curr_mapname,
                                           MULTIPLAYER_MAP_PREFIX)) {

      if (utils::string::starts_with(curr_mapname, ZOMBIES_MAP_PREFIX)) {
        curr_gametype = ZCLASSIC_GAMETYPE;
      } else if (utils::string::starts_with(curr_mapname,
                                            CAMPAIGN_MAP_PREFIX)) {
        curr_gametype = CAMPAIGN_GAMETYPE;
      }
    }

    const char *rotate_cmd = utils::string::va(
        "gametype %s map %s", curr_gametype.data(), curr_mapname.data());
    game::sv_maprotation->set(rotate_cmd);
    game::sv::SV_MapRotate_f();
  } else {
    game::sv::SV_MapRestart(game::RestartMethod_t::FULL);
  }
}

template <const auto Val> decltype(Val) return_const() { return Val; }

utils::hook::detour CL_CompositeRender_hook;
// The game cancels a player emblem's job when it drops that emblem from its
// cache, which happens every frame once more than 18 are in use. The job only
// checks for that while queued and never gives its image back, so the pool's
// 24 images run out and no new emblem is drawn until the game restarts
void CL_CompositeRender_stub() {
  using game::cl::CompositeJobState;
  for (game::cl::CompositeJob &job : *game::cl::compositeJobs) {
    if (!job.cancelled || (job.state != CompositeJobState::QUEUED &&
                           job.state != CompositeJobState::DONE)) {
      continue;
    }
    if (job.ownsImage && job.image) {
      game::cl::CL_CompositeRender_ReleaseImage(job.image);
      job.image = nullptr;
    }
    job.state = CompositeJobState::FREE;
  }
  CL_CompositeRender_hook.invoke<void>();
}

utils::hook::detour IN_SetActiveDevice_hook;
void IN_SetActiveDevice_stub(const game::ControllerIndex_t controllerIndex,
                             const int32_t device, const bool force) {
  if (!game::validate(controllerIndex)) {
    return;
  }
  if (game::sys::Sys_IsMainThread()) {
    IN_SetActiveDevice_hook.invoke<void>(controllerIndex, device, force);
    return;
  }
  scheduler::once(
      [=] {
        IN_SetActiveDevice_hook.invoke<void>(controllerIndex, device, force);
      },
      scheduler::pipeline::main);
}

utils::hook::detour Com_FPSLimit_hook;

// The FPS limiter waits with Sleep(1), which can take up to 15 ms unless the
// window gets a raised timer resolution, so borderless and windowed lose FPS
void WINAPI frame_limiter_sleep(const DWORD milliseconds) {
  static const HANDLE timer = CreateWaitableTimerExW(
      nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
      TIMER_ALL_ACCESS);
  if (timer == nullptr) {
    Sleep(milliseconds);
    return;
  }
  LARGE_INTEGER due{};
  due.QuadPart = -static_cast<LONGLONG>(milliseconds) * 10'000;
  SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
  WaitForSingleObject(timer, INFINITE);
}

game::EngineDependentDvarMut cl_log_config_strings;
void register_config_string_print_stub(const game::consoleChannel_e channel,
                                       const game::consoleLabel_e label,
                                       const char *fmt, const int32_t index,
                                       const char *data) {
  if (cl_log_config_strings && cl_log_config_strings.get_bool()) {
    game::com::Com_Printf(channel, label, fmt, index, data);
  }
}

inline void disable_dw_userfile_writes() {
  utils::hook::jump(game::dw::task::fs::dwWriteAndValidateFile,
                    reinterpret_cast<void *>(return_const<nullptr>));
  utils::hook::jump(game::live::storage::LiveStorage_WriteDWUserFile,
                    reinterpret_cast<void *>(return_const<nullptr>));
}

bool process_elevated() {
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
    return false;
  }
  TOKEN_ELEVATION elevation{};
  DWORD size = 0;
  const bool ok = GetTokenInformation(token, TokenElevation, &elevation,
                                      sizeof(elevation), &size) != FALSE;
  CloseHandle(token);
  return ok && elevation.TokenIsElevated != 0;
}

class bitlocker_locator final : public IWbemLocator {
public:
  explicit bitlocker_locator(IWbemLocator *real) : real_(real) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
    if (!out) {
      return E_POINTER;
    }
    if (IsEqualIID(iid, IID_IUnknown) ||
        IsEqualIID(iid, __uuidof(IWbemLocator))) {
      *out = static_cast<IWbemLocator *>(this);
      AddRef();
      return S_OK;
    }
    return real_->QueryInterface(iid, out);
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG left = --refs_;
    if (left == 0) {
      real_->Release();
      delete this;
    }
    return left;
  }
  HRESULT STDMETHODCALLTYPE ConnectServer(const BSTR resource, const BSTR user,
                                          const BSTR password,
                                          const BSTR locale, const long flags,
                                          const BSTR authority,
                                          IWbemContext *context,
                                          IWbemServices **services) override {
    if (resource &&
        utils::string::to_lower(utils::string::convert(resource))
                .find("microsoftvolumeencryption") != std::string::npos &&
        !process_elevated()) {
      if (services) {
        *services = nullptr;
      }
      return WBEM_E_ACCESS_DENIED;
    }
    return real_->ConnectServer(resource, user, password, locale, flags,
                                authority, context, services);
  }

private:
  IWbemLocator *real_;
  std::atomic<ULONG> refs_{1};
};

using co_create_instance_t = HRESULT(WINAPI *)(REFCLSID, LPUNKNOWN, DWORD,
                                               REFIID, LPVOID *);
co_create_instance_t game_co_create_instance = nullptr;

HRESULT WINAPI co_create_instance_stub(REFCLSID clsid, LPUNKNOWN outer,
                                       const DWORD context, REFIID iid,
                                       LPVOID *out) {
  const HRESULT result =
      game_co_create_instance(clsid, outer, context, iid, out);
  if (FAILED(result) || !out || !*out || outer ||
      !IsEqualCLSID(clsid, __uuidof(WbemLocator)) ||
      (!IsEqualIID(iid, IID_IUnknown) &&
       !IsEqualIID(iid, __uuidof(IWbemLocator)))) {
    return result;
  }
  IUnknown *created = static_cast<IUnknown *>(*out);
  IWbemLocator *real = nullptr;
  if (FAILED(created->QueryInterface(__uuidof(IWbemLocator),
                                     reinterpret_cast<void **>(&real))) ||
      !real) {
    return result;
  }
  auto *locator = new (std::nothrow) bitlocker_locator(real);
  if (!locator) {
    real->Release();
    return result;
  }
  created->Release();
  *out = static_cast<IWbemLocator *>(locator);
  return result;
}

void stream_sort_stub(uint32_t *first, uint32_t *last, const uint8_t order) {
  std::stable_sort(first, last, [order](const uint32_t a, const uint32_t b) {
    return game::r::R_StreamSortCompare(&order, a, b);
  });
}

utils::hook::detour R_ReleaseTechniqueSet_hook;
void R_ReleaseTechniqueSet_stub(
    game::db::xasset::MaterialTechniqueSet *technique_set) {
  static bool keeping_shaders = false;
  if (!keeping_shaders && GetModuleHandleW(L"SpecialK64.dll")) {
    for (const size_t skip_release : {0x64, 0x87, 0xAA, 0xCE, 0xF2, 0x116}) {
      utils::hook::set<uint8_t>(
          game::r::R_ReleaseTechniqueSet.offset(skip_release), 0xEB);
    }
    keeping_shaders = true;
  }
  R_ReleaseTechniqueSet_hook.invoke<void>(technique_set);
}

void skip_bitlocker_query() {
  for (const char *module : {"ole32.dll", "combase.dll"}) {
    if (const auto entry = utils::hook::iat(
            utils::nt::library{}, module, "CoCreateInstance",
            reinterpret_cast<void *>(co_create_instance_stub))) {
      game_co_create_instance =
          static_cast<co_create_instance_t>(entry->second);
      return;
    }
  }
}
} // namespace

class component final : public client_component {
  DEFINE_COMPONENT_NAME("client_patches");

public:
  void post_load() override { skip_bitlocker_query(); }

  void post_unpack() override {
    utils::hook::call(game::r::R_StreamSortLists.offset(0x31C),
                      stream_sort_stub);
    utils::hook::call(game::r::R_StreamSortLists.offset(0x345),
                      stream_sort_stub);

    store_tac_protected_allocs();
    replace_sd_allocator();
    disable_dw_userfile_writes();

    snd_queue_add_hook.create(game::snd::SND_QueueAdd.get(),
                              snd_queue_add_stub);
    fix_mapswitch_crashes();
    CL_CompositeRender_hook.create(game::cl::CL_CompositeRender,
                                   CL_CompositeRender_stub);
    if (game::is_client()) {
      IN_SetActiveDevice_hook.create(game::in::IN_SetActiveDevice,
                                     IN_SetActiveDevice_stub);
      R_ReleaseTechniqueSet_hook.create(game::r::R_ReleaseTechniqueSet.get(),
                                        R_ReleaseTechniqueSet_stub);
      utils::hook::jump(game::in::GPad_IsDurangoGamepad.get(),
                        game::in::GPad_IsDurangoGamepad_Impl);
    }

    fix_amd_cpu_stuttering();

    // Log location of caller to allow straightforward debugging
    live_delayed_com_error_hook.create(game::live::Live_DelayedComError.get(),
                                       live_delayed_com_error_stub);

    // Don't modify process priority
    utils::hook::nop(game::select(0x1422BBB28, 0x0), 6);

    preload_map_hook.create(game::cl::CL_PreloadMap, preload_map_stub);
    utils::hook::call(game::com::gts::_Com_GametypeSettings_Read.offset(0x159),
                      is_playlist_game_mode_stub);
    utils::hook::call(game::com::gts::_Com_GametypeSettings_Read2.offset(0x17B),
                      is_playlist_game_mode_stub);

    // Keep client ranked when mod loaded
    utils::hook::jump(game::scr::Scr_IsModLoaded, is_mod_loaded_stub);

    patch_is_mod_loaded_checks();

    // Kill Client/Server Index Mismatch error
    utils::hook::set<uint8_t>(
        game::bg::cache::BG_Cache_CheckForChecksumMismatchForClient.offset(
            0x18),
        0xEB);

    // Always get loadscreen gametype from s_gametype
    utils::hook::set<uint8_t>(game::select(0x142232ABC, 0x0), 0xEB);

    // Show bots' ranks on the scoreboard and next to their overhead names.
    // Bots have no XUID, and custom games aren't public online games.
    // XUID lookups, only checked for 0
    utils::hook::call(
        game::lua::cod::api::Lua_CoD_LuaCall_GetRankIconForClient.offset(0x82),
        return_const<true>);
    utils::hook::call(
        game::lua::cod::api::Lua_CoD_LuaCall_GetRankStringForClient.offset(
            0x8E),
        return_const<true>);
    // `Com_SessionMode_IsPublicOnlineGame` calls
    utils::hook::call(
        game::lua::cod::api::Lua_CoD_LuaCall_GetRankIconForClient.offset(0x61),
        return_const<true>);
    utils::hook::call(
        game::lua::cod::api::Lua_CoD_LuaCall_GetRankStringForClient.offset(
            0x65),
        return_const<true>);
    // Overhead names: `Com_SessionMode_IsPublicOnlineGame` call and XUID check
    utils::hook::call(game::select(0x14069D8BB, 0x0), return_const<true>);
    utils::hook::set<uint8_t>(game::select(0x14069D8D7, 0x0), 0xEB);

    // Don't drop clients with MP_HOST_COMMS_FAILURE when a stat changes more
    // than the anti-boosting limits allow (65536 XP, 300 kills, etc), which
    // long matches or XP scales can hit. Treat the changes as valid instead
    if (game::is_client()) {
      utils::hook::call(
          game::live::stats::LiveStats_CompareStatsVsStableBuffer.offset(0x130),
          return_const<0>);
      utils::hook::call(
          game::bg::SetHeroForCACType_GetHeroLoadoutItemCall.get(),
          get_hero_loadout_item_stub);
      for (const uintptr_t address : {0x1411D2576, 0x140A5FF25}) {
        utils::hook::call(game::relocate(address), get_hero_loadout_item_stub);
      }
      for (const uintptr_t address :
           {0x14024940C, 0x140283A65, 0x140283B33, 0x140283C02, 0x140CF8559,
            0x1415DF0DB, 0x1417287D2, 0x14172D802, 0x141743733}) {
        utils::hook::call(game::relocate(address),
                          get_character_body_type_stub);
      }
    }

    cl_yaw_speed = game::register_dvar_float(
        "cl_yawspeed", 140.0f, std::numeric_limits<float>::min(),
        std::numeric_limits<float>::max(), game::dvarFlags_e::NONE,
        "Max yaw speed in degrees for game pad and keyboard");
    cl_pitch_speed = game::register_dvar_float(
        "cl_pitchspeed", 140.0f, std::numeric_limits<float>::min(),
        std::numeric_limits<float>::max(), game::dvarFlags_e::NONE,
        "Max pitch speed in degrees for game pad");
    cg_splitscreen_letterbox = game::register_dvar_bool(
        "cg_splitscreen_letterbox", true, game::DvarFlags{.archive = 1},
        "Shrink split screen views with black bars like the base game. Turn "
        "off to fill the screen");
    utils::hook::jump(game::cg::CG_GetLocalClientViewParams.get(),
                      CG_GetLocalClientViewParams_Stub);
    // Registered once the saved value is loaded, so loading it at startup
    // doesn't resize views before the UI exists
    scheduler::once(
        [] {
          game::Dvar_SetModifiedCallback(cg_splitscreen_letterbox,
                                         handle_splitscreen_letterbox_toggle);
        },
        scheduler::pipeline::dvars_loaded);

    // CL_AdjustAngles
    utils::hook::call(game::select(0x1412F3344, 0x0),
                      cl_key_state_yaw_speed_stub); // cl_yawspeed
    utils::hook::call(game::select(0x1412F3364, 0x0),
                      cl_key_state_yaw_speed_stub); // ^^

    utils::hook::call(game::select(0x1412F33A0, 0x0),
                      cl_key_state_pitch_speed_stub); // cl_pitchspeed
    utils::hook::call(game::select(0x1412F33C1, 0x0),
                      cl_key_state_pitch_speed_stub); // ^^

    /*
      CL_CheckForResend inexplicably, inconsistently triggers a segmentation
      fault when pushing its localClientNum argument onto the stack.

      The root cause of the segmentation fault is presently unclear. In a dump
      of the executable just after arxan unpack and subsequent integrity check
      stub patches, all calls to the function are correct, as is the instruction
      used by CL_CheckForResend to push the localClientNum argument onto the
      stack. The analyzed binary would not trigger this segmentation fault.

      As such, this instruction is almost certainly being mutated at runtime by
      arxan.

      This segmentation fault was previously resolved by patching the first byte
      of the corresponding instruction (`mov [rsp-8+arg_18], rbx`) to be 0xC3
      (retn). Likely as a result of some other arxan runtime binary mutation,
      this does not trigger an immediate return, but instead causes normal
      function execution, without the aforementioned segmentation fault.

      This also causes the `localClientNum` argument to always be
      set to 0, breaking server connection for non-primary, local clients.

      This crash, as well as a few other patches required to be made to
      CL_CheckForResend's internal logic, presented the need for total
      replacement of the function.
    */
    utils::hook::jump(game::cl::CL_CheckForResend.get(),
                      game::cl::CL_CheckForResend_Impl);
    utils::hook::jump(game::sv::SV_GetUniqueClientMachineCount.get(),
                      game::sv::SV_GetUniqueClientMachineCount_Impl);
    SV_MapRestart_f_hook.create(game::sv::SV_MapRestart_f.get(),
                                SV_MapRestart_f_RotateOrDefault);
    utils::hook::call(game::sv::SV_MapRestart.offset(0xA4),
                      restart_requires_client_resize);
    // Remove hard-coded FPS limiting - always defer to `com_maxfps` dvar value
    Com_FPSLimit_hook.create(
        game::com::Com_FPSLimit.get(),
        return_const<std::numeric_limits<uint32_t>::max()>);
    utils::hook::call(game::com::Com_Frame_Try_Block_Function.offset(0x113),
                      frame_limiter_sleep);

    command::add("unmuteall", game::lobby::voice::UnMuteAllClients);
    command::add("muteall", game::lobby::voice::MuteAllClients);

    if (game::is_client()) {
      utils::hook::call(0x1400AAB93_g, register_config_string_print_stub);
      cl_log_config_strings = game::register_dvar_bool(
          "cl_logConfigStrings", false, game::dvarFlags_e::NONE,
          "Print every config string the client registers");
    }
  }
};
} // namespace client_patches

REGISTER_COMPONENT(client_patches::component)

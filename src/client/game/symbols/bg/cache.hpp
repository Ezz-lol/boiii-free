#pragma once

#include <game/symbols/sym_include.hpp>

namespace game {
namespace bg {
namespace cache {
WEAK symbol<const char *(bgCacheInstance inst, int32_t index)>
    BG_Cache_GetModelNameForIndex{0x1400A7C60, 0x140044430};
WEAK symbol<void(LocalClientNum_t localClientNum)>
    BG_Cache_CheckForChecksumMismatchForClient{0x1400A7570, 0x0};

WEAK symbol<int32_t(bgCacheInstance inst, const char *name)>
    BG_Cache_GetScriptMenuIndex{0x1400A7DA0, 0x140044570};
inline bool BG_Cache_IsCachedScriptMenuIndex(bgCacheInstance inst,
                                             const char *name) {
  return BG_Cache_GetScriptMenuIndex(inst, name) > 0;
}
WEAK symbol<int32_t(bgCacheInstance inst, const char *name)>
    BG_Cache_GetLocStringIndex{0x1400A7A70, 0x140044270};
inline bool BG_Cache_IsCachedLocalizedString(const char *name) {
  return BG_Cache_GetLocStringIndex(bgCacheInstance::SERVER, name) > 0;
}
inline std::optional<int32_t>
BG_Cache_GetLocStringIndex_Optional(bgCacheInstance inst, const char *name) {
  const int32_t idx = BG_Cache_GetLocStringIndex(inst, name);
  return idx > 0 ? std::optional(idx) : std::nullopt;
}
WEAK symbol<int32_t(ConfigStringStart configStringStart, const char *val)>
    BG_Cache_RegisterAndSetConfigString{0x1400AA290, 0x140046800};
WEAK symbol<void(LocalClientNum_t localClientNum, int32_t index)>
    BG_Cache_HandleConfigStringChange{0x1400A81B0, 0x140047090};

WEAK symbol<void(bgCacheInstance inst)> BG_Cache_Init{0x1400A8310, 0x140044AC0};
WEAK symbol<int32_t(bgCacheInstance inst, const char *name, bool addRef)>
    BG_Cache_RegisterClientFx{0x1400A9F20, 0x140046490};
WEAK symbol<void(bgCacheInstance inst, const char *name)>
    BG_Cache_UnregisterClientFx{0x1400A4550, 0x140043030};
WEAK symbol<int32_t(bgCacheInstance inst, const char *name)>
    BG_Cache_GetClientFxIndex{0x1400A7730, 0x140043F90};
WEAK symbol<void *(bgCacheInstance inst, int32_t index)>
    BG_Cache_GetClientFxForIndex{0x1400A7710, 0x140043F70};
WEAK symbol<const char *(bgCacheInstance inst, int32_t index)>
    BG_Cache_GetClientFxNameForIndex{0x1400A7770, 0x140043FD0};
WEAK symbol<int32_t(bgCacheInstance inst, const char *name, bool addRef)>
    BG_Cache_RegisterClientTagFxSet{0x1400A9FC0, 0x140046530};
WEAK symbol<void(bgCacheInstance inst, const char *name)>
    BG_Cache_UnregisterClientTagFxSet{0x1400A45C0, 0x1400430A0};
WEAK symbol<int32_t(bgCacheInstance inst, const char *name)>
    BG_Cache_GetClientTagFxSetIndex{0x1400A77C0, 0x140044020};
WEAK symbol<void *(bgCacheInstance inst, int32_t index)>
    BG_Cache_GetClientTagFxSetForIndex{0x1400A77A0, 0x140044000};

WEAK symbol<volatile BGCacheTypePool<bgCacheTypeInfo>> s_bgCacheTypeInfo{
    0x143256720, 0x14106B720};
WEAK symbol<volatile bgCachePool> s_bgCache{0x1436051F0, 0x1413862A0};
} // namespace cache
} // namespace bg
} // namespace game

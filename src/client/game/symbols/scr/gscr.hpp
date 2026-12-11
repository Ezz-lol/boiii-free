#pragma once

#include <game/symbols/sym_include.hpp>

namespace game {
namespace scr {
namespace gscr {
WEAK symbol<void(scriptInstance_t inst)> GScr_CodeGetWorldClientField{0x141A5FBE0,
                                                                 0x1402C43F0};
WEAK symbol<void(scriptInstance_t inst)>
    GScr_CodeSetWorldClientField{0x141A604A0, 0x1402C4CB0};
WEAK symbol<void(scriptInstance_t inst)>
    GScr_CodeIncrementWorldClientField{0x141A60020, 0x1402C4830};

WEAK symbol<void(scriptInstance_t inst, scr_entref_t entref)>
    GScr_SetWorldFogActiveBank{0x141AB21C0, 0x1402DF580};

WEAK symbol<void(scriptInstance_t inst, scr_entref_t entref)>
    GScr_GetBGBTokensRemaining{0x141A80830, 0x1402D2310};
WEAK symbol<void(scriptInstance_t inst)> GScr_PIXBeginEvent{0x141AA6680,
                                                            0x1402DA730};
WEAK symbol<void(scriptInstance_t inst)> GScr_PIXEndEvent{0x141AA66A0,
                                                          0x140515B60};
WEAK symbol<void()> GScr_LoadConsts{0x141C28FE0, 0x14032E640};
// Client only
WEAK symbol<void(scriptInstance_t inst)> GScr_BBPrint{0x142243E20, 0x0};

WEAK symbol<int32_t(const char *pszMenu)> GScr_GetScriptMenuIndex{0x141A878D0,
                                                                  0x1402D4590};
WEAK symbol<bool(ClientNum_t clientNum, int32_t itemIndex)>
    GScr_IsItemPurchasedForClientNum{0x1415F14B0, 0x140252A20};
WEAK symbol<float(ClientNum_t clientNum)> GetXPScale{0x1415F78B0, 0x140257BE0};
WEAK symbol<ddl::statValue_t(ClientNum_t clientNum, ddl::statValue_t value)>
    GScr_GetGunXPScaled{0x1415ECA90, 0x140251210};

} // namespace gscr
} // namespace scr
} // namespace game

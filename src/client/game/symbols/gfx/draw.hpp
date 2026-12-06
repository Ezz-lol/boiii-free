#pragma once

#include <game/symbols/sym_include.hpp>

namespace game {
namespace gfx {
namespace draw {
WEAK symbol<GfxCmdArray *> s_cmdList{0x14F64FDB8, 0x0};
WEAK symbol<void()> RB_CheckVertexType{0x141CECF00, 0x0};
} // namespace draw
} // namespace gfx
} // namespace game

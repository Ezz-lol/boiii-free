#pragma once
#include <game/game.hpp>

namespace game {

extern EngineDependentDvar com_pauseSupported;

dvarStrHash_t Dvar_GenerateHash_Impl(const char *str);
} // namespace game

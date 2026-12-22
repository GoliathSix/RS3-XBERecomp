// Black Arrow's split screen beyond the Xbox's: side by side views (split_layout.cpp), three and four players
// (split_players.cpp). config/game.toml places their hooks inside game functions
#pragma once
#include <cstdint>

#include "xdk/hle.h"

namespace split {

inline constexpr uint32_t kOn = 0x5A7E2C;  // guest: split screen is on
extern bool g_side;       // the views are not the Xbox's two bands: side by side, or a quarter each
extern uint32_t g_quad;   // guest: the client (its views: +0x30 the list, +0x34 how many) while more than two play, else 0

uint32_t WantedPlayers();                       // Settings::split_players
void PlaceQuarters(uint8_t* base);              // more than two play: each view its quarter
void PlayersTick(X86Context& ctx, uint8_t* base);  // as each HUD is drawn

}  // namespace split

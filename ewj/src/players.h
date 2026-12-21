#pragma once

#include <cstdint>

namespace rex::kernel {
class TitleRuntime;
}

namespace ewj {

// From OnTitleLaunch: sign in changes are announced to the game from then on.
void StartLocalPlayers(rex::kernel::TitleRuntime& title);

// Local co-op (players.cpp): the SDK signs in one profile, for player 1. Players 2 to 4 get a local profile of their
// own while their controller is connected, so they can press A in the Local Lobby and join.

// The pad hook (hooks_input.cpp) reports each read: whether player `user`'s controller answered.
void NotePad(uint32_t user, bool connected);
bool PadConnected(uint32_t user);

// The XUID and name of local player 2 to 4 (user 1 to 3).
uint64_t LocalPlayerXuid(uint32_t user);

}  // namespace ewj

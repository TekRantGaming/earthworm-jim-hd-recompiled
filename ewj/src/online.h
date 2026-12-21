// Online co-op (issue #14): the game's own Xbox LIVE match menus, played over Steam or a direct UDP connection.

#pragma once

#include <cstdint>
#include <string>

namespace rex::kernel {
class TitleRuntime;
}

namespace ewj {

// Starts Steam or the direct connection when the launcher's Online setting asks for one (before the game runs).
// Starts Steam, when the Online setting asks for it, before the window and the graphics device exist, so Steam's
// overlay can hook into the renderer. Call once the settings are final; StartOnline does it otherwise.
void PrepareOnline();
void StartOnline(rex::kernel::TitleRuntime& title);
// Stops delivering what other players send (it reaches the title's memory): before the title unloads.
void StopOnlinePump();
void StopOnline();

// Player 1 counts as signed in to Xbox LIVE while online play is set up, so the game's Xbox LIVE menus open. Nothing
// reaches Microsoft's services: the game's sessions and traffic go to the other players through the port.
bool LiveSignedIn();

// Player 1's name as other players see it: their Steam name, or the launcher's Online name on a direct connection
// ("Player" when it is empty). Letters, digits and simple punctuation only, at most 15 characters (a gamertag's room).
std::string OnlineName();

// Player 1's online XUID, the same every time for the same Steam account.
uint64_t OnlineXuid();

}  // namespace ewj

// Button prompts for keyboard players (issue #11): prompts.cpp.
#pragma once

#include <filesystem>

namespace rex {
class SettingsRegistry;
}
namespace rex::kernel {
class TitleRuntime;
}

namespace ewj {

// Starts following the last used device (the button_prompts setting) once the title runs. game is the game's
// folder (title.game_root), where the prompt sheet and the font are read from.
void StartButtonPrompts(rex::kernel::TitleRuntime& title, rex::SettingsRegistry& settings,
                        const std::filesystem::path& game);

// Stops looking at the title's memory: before the title unloads.
void StopButtonPrompts();

}  // namespace ewj

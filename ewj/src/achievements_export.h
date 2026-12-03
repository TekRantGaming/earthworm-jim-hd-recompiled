#pragma once

#include <filesystem>

namespace rex::kernel {
class TitleRuntime;
}

namespace ewj {

// Writes the achievement list and icons the launcher shows into <game_root>/achievements, once (see the .cpp).
void ExportAchievements(rex::kernel::TitleRuntime& title, const std::filesystem::path& game_root);

}  // namespace ewj

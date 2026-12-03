#pragma once

#include <filesystem>

#include <rex/settings_registry.h>

namespace ewj {

// The game's data folder when it is not the program's folder (RecompLauncher,
// a Linux AppImage); empty otherwise. See paths.cpp.
std::filesystem::path PortableRoot();

// Points app.root (and with it the config file, logs, saves and shader cache)
// at PortableRoot(), at the title layer.
void ApplyPortableRoot(rex::SettingsRegistry& registry);

}  // namespace ewj

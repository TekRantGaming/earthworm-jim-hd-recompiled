// The launcher's Achievements page lists the game's achievements: names, descriptions, gamerscore and icons. The
// launcher cannot read them from the encrypted default.xex, so on the first run after installing the game writes
// them out of its own XDBF resource into <game folder>/achievements (achievements.toml and icons/<image>.png), the
// format of the TRG Launcher's game_side/shared/achievements_export.cpp, here on ReXGlue SDK v0.12. Which ones are
// unlocked the launcher reads from the runtime's own unlock file (<user data>/achievements/584109E2.toml).

#include "achievements_export.h"

#include <cstdint>
#include <fstream>
#include <memory>
#include <string>

#include <rex/filesystem/xdbf.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/logger.h>

namespace ewj {

namespace {

std::string Quote(const std::string& s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    if (static_cast<unsigned char>(c) >= 0x20) out += c;
  }
  return out + "\"";
}

}  // namespace

void ExportAchievements(rex::kernel::TitleRuntime& title, const std::filesystem::path& game_root) {
  if (game_root.empty()) return;
  const std::filesystem::path dir = game_root / "achievements";
  std::error_code ec;
  if (std::filesystem::exists(dir / "achievements.toml", ec)) return;
  const std::unique_ptr<rex::filesystem::IXDBFTitleData> db = title.GetTitleXDBF();
  if (!db || !db->IsValid()) return;
  const auto achievements = db->GetAchievements();
  if (achievements.empty()) return;
  std::filesystem::create_directories(dir / "icons", ec);
  if (ec) return;
  const rex::kernel::XLanguage lang = db->GetSupportedLanguage(rex::kernel::XLanguage::kEnglish);
  // Written beside the list and renamed into place last, so a run cut short leaves no half list behind.
  const std::filesystem::path part = dir / "achievements.toml.part";
  {
    std::ofstream toml(part, std::ios::binary);
    for (const auto& a : achievements) {
      const uint32_t image = a.image_id;
      toml << "[[achievements]]\n"
           << "id = " << uint32_t(a.id) << "\n"
           << "label = " << Quote(db->GetStringTableEntry(lang, a.label_id)) << "\n"
           << "description = " << Quote(db->GetStringTableEntry(lang, a.description_id)) << "\n"
           << "unachieved_description = " << Quote(db->GetStringTableEntry(lang, a.unachieved_id)) << "\n"
           << "gamerscore = " << uint32_t(a.gamerscore) << "\n"
           << "image_id = " << image << "\n"
           << "icon_path = \"icons/" << image << ".png\"\n\n";
      const rex::filesystem::XDBFBlock block = db->GetEntry(rex::filesystem::XDBFSection::kImage, image);
      if (block && block.size) {
        std::ofstream png(dir / "icons" / (std::to_string(image) + ".png"), std::ios::binary);
        png.write(reinterpret_cast<const char*>(block.buffer), std::streamsize(block.size));
      }
    }
    if (!toml) return;
  }
  std::filesystem::rename(part, dir / "achievements.toml", ec);
  if (!ec) REXLOG_INFO("EWJ: wrote the {} achievements and their icons for the launcher", achievements.size());
}

}  // namespace ewj

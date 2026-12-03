// "Can't Read Gamer Profile" fix: the game keeps its progress and options in the
// profile's three title-specific settings (0x63E83FFF, 0x63E83FFE, 0x63E83FFD).
//
// sub_82F34B50 is its XamUserReadProfileSettings wrapper (title, user index,
// count, setting ids, buffer size ptr, buffer, overlapped). The result parser
// sub_82B54688 rejects the read unless each returned X_USER_PROFILE_SETTING
// (0x28 bytes) has from = 1 or 2 and a non-zero 8-byte user field at +8
// (sub_82B54AD0 compares it with 0). A console fills that field with the
// player's XUID; ReXGlue (v0.10 and v0.12 alike) writes the user index (0) when
// the title reads by index, and from = 0 for a title setting never written, so a
// new profile always failed.
//
// ReXGlue completes the read before returning, so the buffer is final when the
// call returns. Here each entry gets the profile's XUID, and an unwritten
// title-specific setting reads as present and empty (from 2, binary, 0 bytes),
// as a console's new profile does. The game writes them on its first save.
// (v0.9 did the second half by adding empty settings to the runtime's profile;
// SDK v0.12 no longer lets a title reach the profile object.)

#include <bit>
#include <cstdint>
#include <cstring>

#include <rex/logging/logger.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

namespace {

template <typename T>
T LoadBE(const uint8_t* base, uint32_t addr) {
  T v;
  std::memcpy(&v, base + addr, sizeof(v));
  return std::byteswap(v);
}

template <typename T>
void StoreBE(uint8_t* base, uint32_t addr, T v) {
  v = std::byteswap(v);
  std::memcpy(base + addr, &v, sizeof(v));
}

constexpr uint32_t kErrorSuccess = 0;
constexpr uint32_t kErrorIoPending = 0x3E5;
constexpr uint32_t kSettingSize = 0x28;  // X_USER_PROFILE_SETTING
// The runtime's one profile (rex::xam::UserProfile, user_profile.cpp in the SDK).
constexpr uint64_t kXuid = 0xB13EBABEBABEBABEull;

bool IsTitleSpecific(uint32_t id) { return id == 0x63E83FFF || id == 0x63E83FFE || id == 0x63E83FFD; }

}  // namespace

REX_EXTERN(__imp__sub_82F34B50);
REX_HOOK_RAW(sub_82F34B50) {
  const uint32_t buffer = ctx.r8.u32;
  __imp__sub_82F34B50(ctx, base);
  const uint32_t result = ctx.r3.u32;
  if (!buffer || (result != kErrorSuccess && result != kErrorIoPending)) return;

  // X_USER_READ_PROFILE_SETTINGS: setting_count, settings_ptr.
  const uint32_t count = LoadBE<uint32_t>(base, buffer);
  const uint32_t settings = LoadBE<uint32_t>(base, buffer + 4);
  if (!settings || count > 32) return;
  int created = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t entry = settings + i * kSettingSize;
    if (LoadBE<uint64_t>(base, entry + 8) == 0) StoreBE<uint64_t>(base, entry + 8, kXuid);
    // from (+0) 0: never written. +0x10 setting id, +0x18 data: type byte, +0x20 size, +0x24 pointer.
    if (LoadBE<uint32_t>(base, entry) == 0 && IsTitleSpecific(LoadBE<uint32_t>(base, entry + 0x10))) {
      StoreBE<uint32_t>(base, entry, 2);
      base[entry + 0x18] = 6;  // XUSER_DATA_TYPE_BINARY
      StoreBE<uint32_t>(base, entry + 0x20, 0);
      StoreBE<uint32_t>(base, entry + 0x24, 0);
      ++created;
    }
  }
  static bool logged = false;
  if (!logged || created) {
    logged = true;
    REXLOG_INFO("EWJ: profile read of {} settings ({} new and empty), XUID {:016X} filled in", count, created, kXuid);
  }
}

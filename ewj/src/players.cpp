// Local co-op for up to four players (issue #14).
//
// The game's Local Lobby lets each controller join with A, but only a signed in profile can join: an unsigned pad's
// A press asks for the sign in screen (XamShowSigninUI). ReXGlue v0.12 has one profile, for player 1, and answers
// "no such user" for players 2 to 4. So the port answers the profile imports for those three itself: while a
// player's controller is connected that player is signed in locally (as a console profile not on Xbox LIVE is),
// with an offline XUID and the name "Player N". Player 1 stays the SDK's own profile, saves included.
//
// Imports answered (imports.h), each passing player 1 and any other index to the SDK unchanged:
//   XamUserGetSigninState(user)                  -> 1 (signed in locally)
//   XamUserGetSigninInfo(user, flags, info*)     -> XUID, state and name
//   XamUserGetXUID(user, type mask, xuid*)       -> the offline XUID (type 1, offline, or any mask with it)
//   XamUserGetName(user, buffer, length)         -> "Player N"
//   XamUserCheckPrivilege(user, mask, result*)   -> allowed
//   XamUserReadProfileSettings / XamUserWriteProfileSettings -> that player's own title settings (below)
// A connected or disconnected pad sends XN_SYS_SIGNINCHANGED, as a console does when a profile signs in or out.
//
// Profile settings: the game keeps progress and options in each profile's three title settings (profile_fix.cpp)
// and reads them for every player who joins ("Can't Read Gamer Profile" otherwise). Players 2 to 4 keep theirs in
// user/584109E2/local_players/player<N>.dat beside player 1's saves, so a co-op partner's progress stays. A read is
// done by the SDK as player 1 (so its asynchronous completion is the SDK's own) and the entries are then filled with
// that player's values; a write is stored here and handed to the SDK with every entry marked unset, which the SDK
// skips while completing the call as a success. Player 1's profile is never touched by either.

#include "players.h"

#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include <rex/kernel/object/notification_broadcaster.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/logger.h>
#include <rex/path_settings.h>
#include <rex/ppc/recompiled_code.h>

#include "imports.h"
#include "online.h"

REX_EXTERN(__imp__XamUserGetSigninState);
REX_EXTERN(__imp__XamUserGetSigninInfo);
REX_EXTERN(__imp__XamUserGetXUID);
REX_EXTERN(__imp__XamUserGetName);
REX_EXTERN(__imp__XamUserCheckPrivilege);
REX_EXTERN(__imp__XamUserReadProfileSettings);
REX_EXTERN(__imp__XamUserWriteProfileSettings);

namespace ewj {
namespace {

using Clock = std::chrono::steady_clock;

// A pad counts as connected until it has not answered for two seconds (the game reads every pad every frame in its
// menus, less often in play).
std::array<std::atomic<int64_t>, 4> g_last_seen{};
std::array<std::atomic<bool>, 4> g_signed_in{};
std::atomic<rex::kernel::TitleRuntime*> g_title{nullptr};

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}

bool IsLocalGuest(uint32_t user) { return user >= 1 && user <= 3 && PadConnected(user); }

void StoreBE32(uint8_t* base, uint32_t addr, uint32_t v) {
  v = std::byteswap(v);
  std::memcpy(base + addr, &v, 4);
}
void StoreBE64(uint8_t* base, uint32_t addr, uint64_t v) {
  v = std::byteswap(v);
  std::memcpy(base + addr, &v, 8);
}

std::string Name(uint32_t user) {
  if (user == 0 && LiveSignedIn()) return OnlineName();
  return "Player " + std::to_string(user + 1);
}

constexpr uint32_t kSuccess = 0;

void GetSigninState(PPCContext& ctx, uint8_t* base) {
  const uint32_t user = ctx.r3.u32;
  if (user == 0 && LiveSignedIn()) {
    ctx.r3.u64 = 2;  // eXUserSigninState_SignedInToLive
    return;
  }
  if (!IsLocalGuest(user)) return __imp__XamUserGetSigninState(ctx, base);
  ctx.r3.u64 = 1;  // eXUserSigninState_SignedInLocally
}

void GetSigninInfo(PPCContext& ctx, uint8_t* base) {
  const uint32_t user = ctx.r3.u32, info = ctx.r5.u32;
  if (user == 0 && LiveSignedIn() && info) {
    __imp__XamUserGetSigninInfo(ctx, base);
    if (ctx.r3.u32 == kSuccess) {
      StoreBE64(base, info, OnlineXuid());
      StoreBE32(base, info + 12, 2);
      const std::string name = Name(0);
      std::memset(base + info + 24, 0, 16);
      std::memcpy(base + info + 24, name.data(), std::min<size_t>(name.size(), 15));
    }
    return;
  }
  if (!IsLocalGuest(user) || !info) return __imp__XamUserGetSigninInfo(ctx, base);
  // X_USER_SIGNIN_INFO: xuid, unk08, signin_state, unk10, unk14, name[16].
  std::memset(base + info, 0, 40);
  StoreBE64(base, info, LocalPlayerXuid(user));
  StoreBE32(base, info + 12, 1);
  const std::string name = Name(user);
  std::memcpy(base + info + 24, name.data(), std::min<size_t>(name.size(), 15));
  ctx.r3.u64 = kSuccess;
}

void GetXuid(PPCContext& ctx, uint8_t* base) {
  const uint32_t user = ctx.r3.u32, mask = ctx.r4.u32, out = ctx.r5.u32;
  if (user == 0 && LiveSignedIn() && out) {
    StoreBE64(base, out, OnlineXuid());
    ctx.r3.u64 = kSuccess;
    return;
  }
  if (!IsLocalGuest(user) || !out) return __imp__XamUserGetXUID(ctx, base);
  if (!(mask & 1)) {  // an online XUID was asked for: a local profile has none
    ctx.r3.u64 = 0x80070525;  // X_E_NO_SUCH_USER
    return;
  }
  StoreBE64(base, out, LocalPlayerXuid(user));
  ctx.r3.u64 = kSuccess;
}

void GetName(PPCContext& ctx, uint8_t* base) {
  const uint32_t user = ctx.r3.u32, buffer = ctx.r4.u32, length = ctx.r5.u32;
  if (!(IsLocalGuest(user) || (user == 0 && LiveSignedIn())) || !buffer || !length)
    return __imp__XamUserGetName(ctx, base);
  const std::string name = Name(user);
  const size_t n = std::min<size_t>(name.size(), std::min<uint32_t>(length, 16) - 1);
  std::memcpy(base + buffer, name.data(), n);
  base[buffer + n] = 0;
  ctx.r3.u64 = kSuccess;
}

void CheckPrivilege(PPCContext& ctx, uint8_t* base) {
  const uint32_t user = ctx.r3.u32, out = ctx.r5.u32;
  if (((user == 0 || user == 0xFF) && LiveSignedIn()) && out) {
    StoreBE32(base, out, 1);  // multiplayer, communications and the rest allowed
    ctx.r3.u64 = kSuccess;
    return;
  }
  if (!IsLocalGuest(user) || !out) return __imp__XamUserCheckPrivilege(ctx, base);
  StoreBE32(base, out, 1);
  ctx.r3.u64 = kSuccess;
}

uint32_t LoadBE32(const uint8_t* base, uint32_t addr) {
  uint32_t v;
  std::memcpy(&v, base + addr, 4);
  return std::byteswap(v);
}

// Players 2 to 4's title settings: setting id -> bytes, loaded once and written back on every change.
std::mutex g_store_mutex;
std::map<uint32_t, std::vector<uint8_t>> g_store[4];
bool g_store_loaded[4] = {};

std::filesystem::path StoreFile(uint32_t user) {
  return std::filesystem::path(REX_PATHS().user_root.Get()) / "584109E2" / "local_players" /
         ("player" + std::to_string(user + 1) + ".dat");
}

// File: repeated [setting id, size] (big endian u32 each) and the bytes.
std::map<uint32_t, std::vector<uint8_t>>& Store(uint32_t user) {
  if (!g_store_loaded[user]) {
    g_store_loaded[user] = true;
    std::ifstream in(StoreFile(user), std::ios::binary);
    uint8_t head[8];
    while (in.read(reinterpret_cast<char*>(head), 8)) {
      const uint32_t id = LoadBE32(head, 0), size = LoadBE32(head, 4);
      if (size > 0x10000) break;
      std::vector<uint8_t> bytes(size);
      if (!in.read(reinterpret_cast<char*>(bytes.data()), size)) break;
      g_store[user][id] = std::move(bytes);
    }
  }
  return g_store[user];
}

void SaveStore(uint32_t user) {
  const std::filesystem::path file = StoreFile(user);
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  const std::filesystem::path temp = file.string() + ".new";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    for (const auto& [id, bytes] : g_store[user]) {
      uint8_t head[8];
      StoreBE32(head, 0, id);
      StoreBE32(head, 4, uint32_t(bytes.size()));
      out.write(reinterpret_cast<const char*>(head), 8);
      out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    }
    if (!out) {
      REXLOG_WARN("EWJ: could not save player {}'s progress to {}", user + 1, file.string());
      return;
    }
  }
  std::filesystem::rename(temp, file, ec);
  if (ec) REXLOG_WARN("EWJ: could not save player {}'s progress to {}", user + 1, file.string());
}

constexpr uint32_t kSettingSize = 0x28;  // X_USER_PROFILE_SETTING
constexpr uint8_t kTypeBinary = 6;
bool IsTitleSpecific(uint32_t id) { return id == 0x63E83FFF || id == 0x63E83FFE || id == 0x63E83FFD; }

// XamUserReadProfileSettings(title, user, xuid count, xuids, count, ids, size*, buffer, overlapped)
void ReadProfileSettings(PPCContext& ctx, uint8_t* base) {
  const uint32_t user = ctx.r4.u32, xuid_count = ctx.r5.u32, count = ctx.r7.u32, buffer = ctx.r10.u32;
  if (!IsLocalGuest(user) || xuid_count) return __imp__XamUserReadProfileSettings(ctx, base);
  ctx.r4.u64 = 0;
  __imp__XamUserReadProfileSettings(ctx, base);
  const uint32_t result = ctx.r3.u32;
  if (!buffer || (result != 0 && result != 0x3E5) || count == 0 || count > 32) return;
  const uint32_t settings = LoadBE32(base, buffer + 4);
  uint32_t data = buffer + 8 + count * kSettingSize;  // the data area after the entries, as the SDK lays it out
  std::lock_guard lock(g_store_mutex);
  auto& store = Store(user);
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t entry = settings + i * kSettingSize;
    const uint32_t id = LoadBE32(base, entry + 0x10);
    StoreBE64(base, entry + 8, LocalPlayerXuid(user));
    // The SDK keeps room in the data area for each text (type 4) and binary (type 6) setting, in order.
    const uint32_t room = ((id >> 28) == 4 || (id >> 28) == 6) ? (id >> 16) & 0xFFF : 0;
    if (!IsTitleSpecific(id)) {  // the profile's gamer settings stay player 1's
      data += room;
      continue;
    }
    auto it = store.find(id);
    const uint32_t size = it == store.end() ? 0 : std::min<uint32_t>(uint32_t(it->second.size()), room);
    // Present and empty when never written, as a console's new profile reads (profile_fix.cpp).
    StoreBE32(base, entry, 2);
    std::memset(base + entry + 0x18, 0, 0x10);
    base[entry + 0x18] = kTypeBinary;
    StoreBE32(base, entry + 0x20, size);
    StoreBE32(base, entry + 0x24, size ? data : 0);
    if (size) std::memcpy(base + data, it->second.data(), size);
    data += room;
  }
}

// XamUserWriteProfileSettings(title, user, count, settings, overlapped)
void WriteProfileSettings(PPCContext& ctx, uint8_t* base) {
  const uint32_t user = ctx.r4.u32, count = ctx.r5.u32, settings = ctx.r6.u32;
  if (!IsLocalGuest(user) || !count || !settings || count > 32) return __imp__XamUserWriteProfileSettings(ctx, base);
  std::vector<uint8_t> types(count);
  {
    std::lock_guard lock(g_store_mutex);
    auto& store = Store(user);
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t entry = settings + i * kSettingSize;
      types[i] = base[entry + 0x18];
      const uint32_t id = LoadBE32(base, entry + 0x10);
      if (types[i] == kTypeBinary && IsTitleSpecific(id)) {
        const uint32_t size = std::min<uint32_t>(LoadBE32(base, entry + 0x20), 0x10000);
        const uint32_t ptr = LoadBE32(base, entry + 0x24);
        store[id].assign(ptr ? base + ptr : base, ptr ? base + ptr + size : base);
      }
      base[entry + 0x18] = 0;  // unset: the SDK skips it
    }
    SaveStore(user);
  }
  ctx.r4.u64 = 0;
  __imp__XamUserWriteProfileSettings(ctx, base);
  for (uint32_t i = 0; i < count; ++i) base[settings + i * kSettingSize + 0x18] = types[i];
}

}  // namespace

void NotePad(uint32_t user, bool connected) {
  if (user > 3) return;
  if (connected) g_last_seen[user].store(NowMs(), std::memory_order_relaxed);
  const bool now = PadConnected(user);
  if (user && g_signed_in[user].exchange(now) != now) {
    REXLOG_INFO("EWJ: player {} {} (local profile \"{}\")", user + 1, now ? "signed in" : "signed out", Name(user));
    // XN_SYS_SIGNINCHANGED, with the signed in players as a mask, as a console sends it.
    if (auto* title = g_title.load()) {
      uint32_t mask = 1;
      for (uint32_t u = 1; u < 4; ++u)
        if (PadConnected(u)) mask |= 1u << u;
      title->GetNotificationBroadcaster().BroadcastNotification(0x0000000A, mask);
    }
  }
}

void StartLocalPlayers(rex::kernel::TitleRuntime& title) { g_title.store(&title); }

bool PadConnected(uint32_t user) {
  if (user > 3) return false;
  const int64_t seen = g_last_seen[user].load(std::memory_order_relaxed);
  return seen && NowMs() - seen < 2000;
}

uint64_t LocalPlayerXuid(uint32_t user) {
  // Offline XUIDs start with 0xE000 (the SDK's own profile is B13EBABEBABEBABE).
  return 0xE000000045574A00ull | (user & 3);  // "EWJ" and the player
}

}  // namespace ewj

EWJ_OVERRIDE_IMPORT(XamUserGetSigninState, ewj::GetSigninState);
EWJ_OVERRIDE_IMPORT(XamUserGetSigninInfo, ewj::GetSigninInfo);
EWJ_OVERRIDE_IMPORT(XamUserGetXUID, ewj::GetXuid);
EWJ_OVERRIDE_IMPORT(XamUserGetName, ewj::GetName);
EWJ_OVERRIDE_IMPORT(XamUserCheckPrivilege, ewj::CheckPrivilege);
EWJ_OVERRIDE_IMPORT(XamUserReadProfileSettings, ewj::ReadProfileSettings);
EWJ_OVERRIDE_IMPORT(XamUserWriteProfileSettings, ewj::WriteProfileSettings);

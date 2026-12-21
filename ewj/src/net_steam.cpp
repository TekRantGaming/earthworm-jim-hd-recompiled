// Online co-op through Steam (issue #14), as Spacewar (app 480, Valve's free test app) so no store page is needed.
// A host's match is a friends-only Steam lobby holding the session's advert; friends join it from the Steam overlay's
// invite or the friends list, or find it from the game's own search. Players send to each other directly with
// ISteamNetworkingMessages, through Valve's relays (no port forwarding, and no one sees another player's IP address).
//
// steam_api64.dll / libsteam_api.so ship beside the game and are loaded only when the launcher's Online setting is
// Steam, so the game runs the same without Steam. App 480 is shared by every test program on Steam, so a lobby is
// only ours when its data says so (ewj_product), and only friends' lobbies are ever looked at.

#include "net_link.h"

#if EWJ_HAS_STEAM

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <steam/steam_api.h>
#include <steam/steam_api_flat.h>

#include <rex/logging/logger.h>

namespace ewj::net {
namespace {

constexpr const char* kProduct = "ewjhd-coop-1";  // changes when players of two builds could not play together
constexpr int kMaxPlayers = 4;

#define EWJ_STEAM_EXPORTS(X)                                                                                         \
  X(SteamAPI_InitFlat) X(SteamAPI_Shutdown) X(SteamAPI_GetHSteamPipe) X(SteamAPI_ManualDispatch_Init)               \
  X(SteamAPI_ManualDispatch_RunFrame) X(SteamAPI_ManualDispatch_GetNextCallback)                                     \
  X(SteamAPI_ManualDispatch_FreeLastCallback) X(SteamAPI_ManualDispatch_GetAPICallResult)                            \
  X(SteamAPI_SteamUser_v023) X(SteamAPI_SteamFriends_v018) X(SteamAPI_SteamUtils_v011)                              \
  X(SteamAPI_SteamMatchmaking_v009) X(SteamAPI_SteamNetworkingMessages_SteamAPI_v002)                                \
  X(SteamAPI_SteamNetworkingUtils_SteamAPI_v004) X(SteamAPI_ISteamUser_GetSteamID) X(SteamAPI_ISteamUser_BLoggedOn) \
  X(SteamAPI_ISteamUtils_GetAppID) X(SteamAPI_ISteamUtils_IsOverlayEnabled) X(SteamAPI_ISteamFriends_GetFriendCount)                                          \
  X(SteamAPI_ISteamFriends_GetFriendByIndex) X(SteamAPI_ISteamFriends_GetFriendGamePlayed)                           \
  X(SteamAPI_ISteamFriends_GetFriendRelationship) X(SteamAPI_ISteamFriends_SetRichPresence)                          \
  X(SteamAPI_ISteamFriends_GetPersonaName)                          \
  X(SteamAPI_ISteamFriends_ClearRichPresence) X(SteamAPI_ISteamFriends_ActivateGameOverlay)                          \
  X(SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog) X(SteamAPI_ISteamMatchmaking_CreateLobby)                \
  X(SteamAPI_ISteamMatchmaking_JoinLobby) X(SteamAPI_ISteamMatchmaking_LeaveLobby)                                   \
  X(SteamAPI_ISteamMatchmaking_RequestLobbyData) X(SteamAPI_ISteamMatchmaking_GetLobbyData)                          \
  X(SteamAPI_ISteamMatchmaking_SetLobbyData) X(SteamAPI_ISteamMatchmaking_GetNumLobbyMembers)                        \
  X(SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex) X(SteamAPI_ISteamMatchmaking_SetLobbyJoinable)                 \
  X(SteamAPI_ISteamNetworkingMessages_SendMessageToUser)                                                             \
  X(SteamAPI_ISteamNetworkingMessages_ReceiveMessagesOnChannel)                                                      \
  X(SteamAPI_ISteamNetworkingMessages_AcceptSessionWithUser)                                                         \
  X(SteamAPI_ISteamNetworkingMessages_CloseSessionWithUser)                                                          \
  X(SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess) X(SteamAPI_ISteamNetworkingUtils_SetConfigValue)

struct Api {
#define EWJ_DECLARE(name) decltype(&::name) name = nullptr;
  EWJ_STEAM_EXPORTS(EWJ_DECLARE)
#undef EWJ_DECLARE
  void* module = nullptr;  // kept until the game exits: Steam's overlay stays hooked in

  bool Load() {
#ifdef _WIN32
    wchar_t path[MAX_PATH];
    const DWORD size = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!size || size >= MAX_PATH) return false;
    const std::filesystem::path folder = std::filesystem::path(path).parent_path();
    module = LoadLibraryExW((folder / "steam_api64.dll").c_str(), nullptr,
                           LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto symbol = [&](const char* name) {
      return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(module), name));
    };
#else
    std::error_code ec;
    const std::filesystem::path folder = std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
    if (ec) return false;
    module = dlopen((folder / "libsteam_api.so").c_str(), RTLD_NOW | RTLD_LOCAL);
    auto symbol = [&](const char* name) { return dlsym(module, name); };
#endif
    if (!module) return false;
#define EWJ_RESOLVE(name)                                          \
  name = reinterpret_cast<decltype(name)>(symbol(#name));          \
  if (!name) {                                                     \
    REXLOG_WARN("EWJ online: the Steam library has no {}", #name); \
    return false;                                                  \
  }
    EWJ_STEAM_EXPORTS(EWJ_RESOLVE)
#undef EWJ_RESOLVE
    return true;
  }
};

template <class T>
bool As(const CallbackMsg_t& m, T& out) {
  if (m.m_iCallback != T::k_iCallback || m.m_cubParam != int(sizeof(T)) || !m.m_pubParam) return false;
  std::memcpy(&out, m.m_pubParam, sizeof(T));
  return true;
}

std::string Hex(std::span<const uint8_t> bytes) {
  static const char* digits = "0123456789abcdef";
  std::string out;
  out.reserve(bytes.size() * 2);
  for (uint8_t b : bytes) {
    out += digits[b >> 4];
    out += digits[b & 15];
  }
  return out;
}

std::vector<uint8_t> Unhex(const char* text) {
  std::vector<uint8_t> out;
  auto nibble = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
  };
  for (; text && text[0] && text[1]; text += 2) {
    const int hi = nibble(text[0]), lo = nibble(text[1]);
    if (hi < 0 || lo < 0) return {};
    out.push_back(uint8_t(hi << 4 | lo));
  }
  return out;
}

class SteamLink final : public Link {
 public:
  bool Start() {
#ifdef _WIN32
    SetEnvironmentVariableW(L"SteamAppId", L"480");
    SetEnvironmentVariableW(L"SteamGameId", L"480");
#else
    setenv("SteamAppId", "480", 1);
    setenv("SteamGameId", "480", 1);
#endif
    if (!api_.Load()) {
      REXLOG_WARN("EWJ online: the Steam library is missing beside the game");
      return false;
    }
    SteamErrMsg error{};
    if (api_.SteamAPI_InitFlat(&error) != k_ESteamAPIInitResult_OK) {
      REXLOG_WARN("EWJ online: Steam did not start ({}). Is Steam running and signed in?", error);
      return false;
    }
    api_.SteamAPI_ManualDispatch_Init();
    pipe_ = api_.SteamAPI_GetHSteamPipe();
    user_ = api_.SteamAPI_SteamUser_v023();
    friends_ = api_.SteamAPI_SteamFriends_v018();
    utils_ = api_.SteamAPI_SteamUtils_v011();
    matchmaking_ = api_.SteamAPI_SteamMatchmaking_v009();
    messages_ = api_.SteamAPI_SteamNetworkingMessages_SteamAPI_v002();
    networking_ = api_.SteamAPI_SteamNetworkingUtils_SteamAPI_v004();
    if (!pipe_ || !user_ || !friends_ || !utils_ || !matchmaking_ || !messages_ || !networking_ ||
        api_.SteamAPI_ISteamUtils_GetAppID(utils_) != 480 || !api_.SteamAPI_ISteamUser_BLoggedOn(user_)) {
      REXLOG_WARN("EWJ online: Steam is not signed in");
      return false;
    }
    self_ = api_.SteamAPI_ISteamUser_GetSteamID(user_);
    // Valve's relays only: players never learn each other's IP address.
    const int32_t no_ice = 0;
    api_.SteamAPI_ISteamNetworkingUtils_SetConfigValue(networking_, k_ESteamNetworkingConfig_P2P_Transport_ICE_Enable,
                                                       k_ESteamNetworkingConfig_Global, 0,
                                                       k_ESteamNetworkingConfig_Int32, &no_ice);
    api_.SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess(networking_);
    api_.SteamAPI_ISteamFriends_SetRichPresence(friends_, "status", "Earthworm Jim HD");
    REXLOG_INFO("EWJ online: Steam is ready (as Spacewar, app 480)");
    return true;
  }

  ~SteamLink() override {
    if (!self_) return;
    Leave();
    if (lobby_) api_.SteamAPI_ISteamMatchmaking_LeaveLobby(matchmaking_, lobby_);
    api_.SteamAPI_ISteamFriends_ClearRichPresence(friends_);
    api_.SteamAPI_Shutdown();
  }

  const char* Name() const override { return "Steam"; }
  uint64_t Self() const override { return self_; }
  std::string PlayerName() const override {
    const char* name = api_.SteamAPI_ISteamFriends_GetPersonaName(friends_);
    return name ? name : "";
  }

  void Host(std::span<const uint8_t> advert) override {
    std::lock_guard lock(mutex_);
    if (advert.empty()) {
      advert_.clear();
      if (hosting_ && lobby_) LeaveLobbyLocked();
      if (hosting_) AbandonCallsLocked();
      hosting_ = false;
      return;
    }
    advert_.assign(advert.begin(), advert.end());
    if (hosting_) {
      if (lobby_) PublishLocked();
      return;
    }
    if (lobby_) LeaveLobbyLocked();  // a lobby joined as a guest
    AbandonCallsLocked();
    create_call_ = api_.SteamAPI_ISteamMatchmaking_CreateLobby(matchmaking_, k_ELobbyTypeFriendsOnly, kMaxPlayers);
    if (!create_call_) {
      REXLOG_WARN("EWJ online: Steam could not start making a lobby (is Steam online?)");
      return;
    }
    hosting_ = true;
    REXLOG_INFO("EWJ online: creating a Steam lobby for friends");
  }

  std::vector<Found> Search() override {
    std::set<uint64_t> lobbies;
    {
      std::lock_guard lock(mutex_);
      const int count = api_.SteamAPI_ISteamFriends_GetFriendCount(friends_, k_EFriendFlagImmediate);
      for (int i = 0; i < count; ++i) {
        const uint64_t id = api_.SteamAPI_ISteamFriends_GetFriendByIndex(friends_, i, k_EFriendFlagImmediate);
        FriendGameInfo_t game{};
        if (!api_.SteamAPI_ISteamFriends_GetFriendGamePlayed(friends_, id, &game)) continue;
        if (game.m_gameID.AppID() != 480 || !game.m_steamIDLobby.IsValid()) continue;
        const uint64_t lobby = game.m_steamIDLobby.ConvertToUint64();
        if (api_.SteamAPI_ISteamMatchmaking_RequestLobbyData(matchmaking_, lobby)) lobbies.insert(lobby);
      }
      data_ready_.clear();
    }
    std::vector<Found> found;
    if (lobbies.empty()) return found;
    std::unique_lock lock(mutex_);
    ready_.wait_for(lock, std::chrono::milliseconds(1200), [&] {
      for (uint64_t lobby : lobbies)
        if (!data_ready_.count(lobby)) return false;
      return true;
    });
    for (uint64_t lobby : lobbies) {
      Found f;
      if (ReadLobbyLocked(lobby, f)) found.push_back(std::move(f));
    }
    return found;
  }

  bool Join(const Found& session) override {
    std::lock_guard lock(mutex_);
    if (!session.room) return false;
    if (lobby_ == session.room) return true;
    if (lobby_) LeaveLobbyLocked();
    AbandonCallsLocked();
    hosting_ = false;
    join_call_ = api_.SteamAPI_ISteamMatchmaking_JoinLobby(matchmaking_, session.room);
    if (!join_call_) {
      REXLOG_WARN("EWJ online: Steam could not start joining the lobby (is Steam online?)");
      return false;
    }
    host_ = session.host;
    // The host can be sent to at once; the rest come with the lobby.
    AddPeerLocked(session.host);
    REXLOG_INFO("EWJ online: joining a friend's Steam lobby");
    return true;
  }

  void Leave() override {
    std::lock_guard lock(mutex_);
    if (!hosting_ && lobby_) LeaveLobbyLocked();
    if (!hosting_) AbandonCallsLocked();  // a join still on its way: its lobby is left when it arrives
    if (!hosting_ && host_) {
      RemovePeerLocked(host_);
      host_ = 0;
    }
  }

  uint64_t Relay() const override { return 0; }

  bool Send(uint64_t peer, std::span<const uint8_t> bytes, bool reliable) override {
    SteamNetworkingIdentity id{};
    id.SetSteamID64(peer);
    return api_.SteamAPI_ISteamNetworkingMessages_SendMessageToUser(
               messages_, id, bytes.data(), uint32(bytes.size()),
               (reliable ? k_nSteamNetworkingSend_ReliableNoNagle : k_nSteamNetworkingSend_UnreliableNoNagle) |
                   k_nSteamNetworkingSend_AutoRestartBrokenSession,
               0) == k_EResultOK;
  }

  bool Poll(Event& out) override {
    std::unique_lock lock(mutex_);
    if (!events_.empty()) {
      out = std::move(events_.front());
      events_.pop_front();
      return true;
    }
    api_.SteamAPI_ManualDispatch_RunFrame(pipe_);
    CallbackMsg_t m{};
    while (api_.SteamAPI_ManualDispatch_GetNextCallback(pipe_, &m)) {
      Dispatch(m);
      api_.SteamAPI_ManualDispatch_FreeLastCallback(pipe_);
    }
    SteamNetworkingMessage_t* message = nullptr;
    while (api_.SteamAPI_ISteamNetworkingMessages_ReceiveMessagesOnChannel(messages_, 0, &message, 1) > 0 &&
           message) {
      const uint64_t from = message->m_identityPeer.GetSteamID64();
      // A joiner talks to the host before the host hears it joined the lobby (as on UDP, its first packet
      // introduces it); other players are known once they are in the lobby.
      if (!peers_.count(from) && lobby_ && (hosting_ || IsMemberLocked(from))) AddPeerLocked(from);
      if (peers_.count(from) && message->m_cbSize > 0) {
        const auto* p = static_cast<const uint8_t*>(message->m_pData);
        events_.push_back({Event::kMessage, from, std::vector<uint8_t>(p, p + message->m_cbSize)});
      }
      message->Release();
      message = nullptr;
    }
    if (events_.empty()) return false;
    out = std::move(events_.front());
    events_.pop_front();
    return true;
  }

  void ShowInvite() override {
    std::lock_guard lock(mutex_);
    if (!api_.SteamAPI_ISteamUtils_IsOverlayEnabled(utils_))
      REXLOG_WARN("EWJ online: the Steam overlay is off (Steam settings, In Game): invite from Steam's friends list");
    if (lobby_) api_.SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog(friends_, lobby_);
    else api_.SteamAPI_ISteamFriends_ActivateGameOverlay(friends_, "friends");
  }
  void ShowFriends() override {
    // The lobby's "Invite Friends" asks for the friends list: in a lobby, Steam's invite window does that job.
    {
      std::lock_guard lock(mutex_);
      if (!lobby_) {
        api_.SteamAPI_ISteamFriends_ActivateGameOverlay(friends_, "friends");
        return;
      }
    }
    ShowInvite();
  }

 private:
  void PublishLocked() {
    api_.SteamAPI_ISteamMatchmaking_SetLobbyData(matchmaking_, lobby_, "ewj_product", kProduct);
    api_.SteamAPI_ISteamMatchmaking_SetLobbyData(matchmaking_, lobby_, "ewj_host", std::to_string(self_).c_str());
    api_.SteamAPI_ISteamMatchmaking_SetLobbyData(matchmaking_, lobby_, "ewj_advert", Hex(advert_).c_str());
  }

  void LeaveLobbyLocked() {
    api_.SteamAPI_ISteamMatchmaking_LeaveLobby(matchmaking_, lobby_);
    api_.SteamAPI_ISteamFriends_SetRichPresence(friends_, "connect", nullptr);
    for (uint64_t peer : std::set<uint64_t>(peers_)) RemovePeerLocked(peer);
    waiting_sessions_.clear();
    lobby_ = 0;
  }

  bool ReadLobbyLocked(uint64_t lobby, Found& out) {
    const char* product = api_.SteamAPI_ISteamMatchmaking_GetLobbyData(matchmaking_, lobby, "ewj_product");
    if (!product || std::strcmp(product, kProduct) != 0) return false;
    const char* host = api_.SteamAPI_ISteamMatchmaking_GetLobbyData(matchmaking_, lobby, "ewj_host");
    out.host = host ? std::strtoull(host, nullptr, 10) : 0;
    out.room = lobby;
    out.advert = Unhex(api_.SteamAPI_ISteamMatchmaking_GetLobbyData(matchmaking_, lobby, "ewj_advert"));
    return out.host && out.host != self_ && !out.advert.empty();
  }

  void AddPeerLocked(uint64_t id) {
    if (!id || id == self_ || !peers_.insert(id).second) return;
    events_.push_back({Event::kPeerJoined, id});
  }
  void RemovePeerLocked(uint64_t id) {
    if (!peers_.erase(id)) return;
    SteamNetworkingIdentity identity{};
    identity.SetSteamID64(id);
    api_.SteamAPI_ISteamNetworkingMessages_CloseSessionWithUser(messages_, identity);
    events_.push_back({Event::kPeerLeft, id});
  }

  void RefreshMembersLocked() {
    std::set<uint64_t> members;
    const int count = api_.SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(matchmaking_, lobby_);
    for (int i = 0; i < count; ++i) members.insert(api_.SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex(matchmaking_, lobby_, i));
    if (!hosting_ && host_ && !members.count(host_)) {  // the host left: the match is over
      REXLOG_INFO("EWJ online: the host left the Steam lobby");
      LeaveLobbyLocked();
      host_ = 0;
      return;
    }
    for (uint64_t peer : std::set<uint64_t>(peers_))
      if (!members.count(peer)) RemovePeerLocked(peer);
    for (uint64_t member : members) {
      AddPeerLocked(member);
      if (waiting_sessions_.erase(member)) AcceptSessionLocked(member);
    }
  }

  bool IsMemberLocked(uint64_t id) {
    if (!lobby_) return false;
    const int count = api_.SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(matchmaking_, lobby_);
    for (int i = 0; i < count; ++i)
      if (api_.SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex(matchmaking_, lobby_, i) == id) return true;
    return false;
  }

  void AcceptSessionLocked(uint64_t id) {
    SteamNetworkingIdentity identity{};
    identity.SetSteamID64(id);
    api_.SteamAPI_ISteamNetworkingMessages_AcceptSessionWithUser(messages_, identity);
  }

  // Lobby calls no longer wanted: whatever lobby they end up in is left when they complete.
  void AbandonCallsLocked() {
    if (create_call_) abandoned_.insert(create_call_);
    if (join_call_) abandoned_.insert(join_call_);
    create_call_ = join_call_ = 0;
  }

  void Dispatch(const CallbackMsg_t& m) {
    SteamAPICallCompleted_t completed{};
    if (As(m, completed)) {
      bool failed = true;
      if (abandoned_.erase(completed.m_hAsyncCall)) {
        uint64_t stray = 0;
        if (completed.m_iCallback == LobbyCreated_t::k_iCallback) {
          LobbyCreated_t created{};
          if (api_.SteamAPI_ManualDispatch_GetAPICallResult(pipe_, completed.m_hAsyncCall, &created, sizeof(created),
                                                            LobbyCreated_t::k_iCallback, &failed) &&
              !failed && created.m_eResult == k_EResultOK)
            stray = created.m_ulSteamIDLobby;
        } else if (completed.m_iCallback == LobbyEnter_t::k_iCallback) {
          LobbyEnter_t entered{};
          if (api_.SteamAPI_ManualDispatch_GetAPICallResult(pipe_, completed.m_hAsyncCall, &entered, sizeof(entered),
                                                            LobbyEnter_t::k_iCallback, &failed) &&
              !failed && entered.m_EChatRoomEnterResponse == k_EChatRoomEnterResponseSuccess)
            stray = entered.m_ulSteamIDLobby;
        }
        if (stray && stray != lobby_) api_.SteamAPI_ISteamMatchmaking_LeaveLobby(matchmaking_, stray);
        return;
      }
      if (create_call_ && completed.m_hAsyncCall == create_call_) {
        create_call_ = 0;
        LobbyCreated_t created{};
        if (api_.SteamAPI_ManualDispatch_GetAPICallResult(pipe_, completed.m_hAsyncCall, &created, sizeof(created),
                                                          LobbyCreated_t::k_iCallback, &failed) &&
            !failed && created.m_eResult == k_EResultOK) {
          if (!hosting_) {  // stopped hosting while Steam made it
            api_.SteamAPI_ISteamMatchmaking_LeaveLobby(matchmaking_, created.m_ulSteamIDLobby);
            return;
          }
          lobby_ = created.m_ulSteamIDLobby;
          PublishLocked();
          const std::string connect = "+connect_lobby " + std::to_string(lobby_);
          api_.SteamAPI_ISteamFriends_SetRichPresence(friends_, "connect", connect.c_str());
          REXLOG_INFO("EWJ online: Steam lobby ready; friends can join from the invite or the friends list");
        } else {
          hosting_ = false;
          REXLOG_WARN("EWJ online: Steam could not create a lobby");
        }
      } else if (join_call_ && completed.m_hAsyncCall == join_call_) {
        join_call_ = 0;
        LobbyEnter_t entered{};
        if (api_.SteamAPI_ManualDispatch_GetAPICallResult(pipe_, completed.m_hAsyncCall, &entered, sizeof(entered),
                                                          LobbyEnter_t::k_iCallback, &failed) &&
            !failed && entered.m_EChatRoomEnterResponse == k_EChatRoomEnterResponseSuccess) {
          lobby_ = entered.m_ulSteamIDLobby;
          RefreshMembersLocked();
          REXLOG_INFO("EWJ online: in the Steam lobby with {} other player(s)", peers_.size());
        } else {
          REXLOG_WARN("EWJ online: the Steam lobby could not be joined (it may be full or gone)");
          if (host_) RemovePeerLocked(host_);
          host_ = 0;
        }
      }
      return;
    }
    LobbyDataUpdate_t data{};
    if (As(m, data)) {
      if (data.m_ulSteamIDLobby == data.m_ulSteamIDMember) {
        data_ready_.insert(data.m_ulSteamIDLobby);
        ready_.notify_all();
        if (data.m_ulSteamIDLobby == pending_invite_) {
          pending_invite_ = 0;
          Event e{Event::kInvite};
          if (ReadLobbyLocked(data.m_ulSteamIDLobby, e.invite)) events_.push_back(std::move(e));
          else REXLOG_WARN("EWJ online: the invite was not to an Earthworm Jim HD match of this version");
        }
      }
      return;
    }
    LobbyChatUpdate_t chat{};
    if (As(m, chat)) {
      if (chat.m_ulSteamIDLobby == lobby_) RefreshMembersLocked();
      return;
    }
    GameLobbyJoinRequested_t join{};
    if (As(m, join)) {
      AcceptInviteLocked(join.m_steamIDLobby.ConvertToUint64());
      return;
    }
    GameRichPresenceJoinRequested_t rich{};
    if (As(m, rich)) {
      const char* prefix = "+connect_lobby ";
      if (std::strncmp(rich.m_rgchConnect, prefix, std::strlen(prefix)) == 0)
        AcceptInviteLocked(std::strtoull(rich.m_rgchConnect + std::strlen(prefix), nullptr, 10));
      return;
    }
    SteamNetworkingMessagesSessionRequest_t request{};
    if (As(m, request)) {
      // Players in the match, friends, and anyone in this lobby; anyone else is left waiting (not refused, which
      // would break the session of a player whose lobby entry is still on its way) and accepted if they join it.
      const uint64_t id = request.m_identityRemote.GetSteamID64();
      if (peers_.count(id) || IsMemberLocked(id) ||
          api_.SteamAPI_ISteamFriends_GetFriendRelationship(friends_, id) == k_EFriendRelationshipFriend)
        api_.SteamAPI_ISteamNetworkingMessages_AcceptSessionWithUser(messages_, request.m_identityRemote);
      else if (waiting_sessions_.size() < 16)
        waiting_sessions_.insert(id);
      return;
    }
    if (m.m_iCallback == SteamServersDisconnected_t::k_iCallback) {
      REXLOG_WARN("EWJ online: lost the connection to Steam");
    }
  }

  void AcceptInviteLocked(uint64_t lobby) {
    if (!lobby) return;
    REXLOG_INFO("EWJ online: accepted a Steam invite");
    pending_invite_ = lobby;
    api_.SteamAPI_ISteamMatchmaking_RequestLobbyData(matchmaking_, lobby);
  }

  Api api_;
  HSteamPipe pipe_ = 0;
  ISteamUser* user_ = nullptr;
  ISteamFriends* friends_ = nullptr;
  ISteamUtils* utils_ = nullptr;
  ISteamMatchmaking* matchmaking_ = nullptr;
  ISteamNetworkingMessages* messages_ = nullptr;
  ISteamNetworkingUtils* networking_ = nullptr;
  uint64_t self_ = 0;

  std::mutex mutex_;
  std::condition_variable ready_;
  std::set<uint64_t> data_ready_;
  bool hosting_ = false;
  std::vector<uint8_t> advert_;
  uint64_t lobby_ = 0, host_ = 0, pending_invite_ = 0;
  SteamAPICall_t create_call_ = 0, join_call_ = 0;
  std::set<uint64_t> peers_;
  std::set<uint64_t> waiting_sessions_;
  std::set<SteamAPICall_t> abandoned_;
  std::deque<Event> events_;
};

}  // namespace

std::unique_ptr<Link> MakeSteamLink() {
  auto link = std::make_unique<SteamLink>();
  if (!link->Start()) return nullptr;
  return link;
}

}  // namespace ewj::net

#else  // EWJ_HAS_STEAM

namespace ewj::net {
std::unique_ptr<Link> MakeSteamLink() { return nullptr; }
}  // namespace ewj::net

#endif  // EWJ_HAS_STEAM

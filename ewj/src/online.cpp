// Online co-op (issue #14): the game's own Xbox LIVE menus (Quick Match, Custom Match, Create Match and invites),
// played over Steam or a direct UDP connection (net_link.h) in place of Microsoft's services.
//
// The game sees a console signed in to Xbox LIVE and talks to it the way it always did:
//   - XSession calls (XMsgStartIORequest to XGI, app 0xFB) are answered here. Creating a session as host publishes
//     an advert (its XSESSION_INFO, slots, player 1's contexts and properties, its QoS data); a search returns the
//     adverts the link finds (friends' Steam lobbies, or the session at the launcher's address); joining one joins
//     the host on the link. An accepted Steam invite is XN_LIVE_INVITE_ACCEPTED and XSessionGetInvitationData.
//   - XNet: each player has a made up address, 10.x.y.z, from their link id, in an XNADDR that holds the id itself
//     (abOnline), so any player's address and XNADDR follow from their id alone.
//   - The game's datagrams to a 10.x.y.z address (sendto) travel on the link to that player and come out of the
//     socket bound to the same port there (recvfrom). On a direct connection players reach each other through the
//     host, which passes on what is not for itself.
// Everything else (the game's own protocol, voice, stats) is the game's, unchanged.

#include "online.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <rex/kernel/heap.h>
#include <rex/kernel/object/event_object.h>
#include <rex/kernel/object/notification_broadcaster.h>
#include <rex/kernel/object/object_table.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/logger.h>
#include <rex/ppc/context.h>
#include <rex/ppc/recompiled_code.h>

#include "imports.h"
#include "net_link.h"
#include "settings.h"

namespace ewj {
namespace {

// ---------------------------------------------------------------------------------------------------------------
// Guest memory (big endian).

uint32_t Get32(const uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return std::byteswap(v);
}
uint16_t Get16(const uint8_t* base, uint32_t a) {
  uint16_t v;
  std::memcpy(&v, base + a, 2);
  return std::byteswap(v);
}
uint64_t Get64(const uint8_t* base, uint32_t a) {
  uint64_t v;
  std::memcpy(&v, base + a, 8);
  return std::byteswap(v);
}
void Put32(uint8_t* base, uint32_t a, uint32_t v) {
  v = std::byteswap(v);
  std::memcpy(base + a, &v, 4);
}
void Put16(uint8_t* base, uint32_t a, uint16_t v) {
  v = std::byteswap(v);
  std::memcpy(base + a, &v, 2);
}
void Put64(uint8_t* base, uint32_t a, uint64_t v) {
  v = std::byteswap(v);
  std::memcpy(base + a, &v, 8);
}
// The 9th and later arguments of a call, from the caller's stack.
uint32_t StackArg(const PPCContext& ctx, const uint8_t* base, int slot) {
  return Get32(base, ctx.r1.u32 + 0x50 + uint32_t(slot - 8) * 8 + 4);
}

// ---------------------------------------------------------------------------------------------------------------
// Sizes and values from the Xbox 360 SDK headers.

constexpr uint32_t kXnAddrSize = 36;      // XNADDR
constexpr uint32_t kSessionInfoSize = 60; // XSESSION_INFO: XNKID, XNADDR host, XNKEY
constexpr uint32_t kSearchResultSize = 92;
constexpr uint32_t kPropertySize = 24;    // XUSER_PROPERTY
constexpr uint32_t kContextSize = 8;      // XUSER_CONTEXT
constexpr uint32_t kCreateHost = 0x1;     // XSESSION_CREATE_HOST
constexpr uint16_t kGamePort = 1000;      // the port in every player's XNADDR
constexpr uint32_t kInviteAccepted = 0x02000002;  // XN_LIVE_INVITE_ACCEPTED
constexpr uint32_t kFailMessage = 0x000B00FF;     // a message XGI does not know: the request fails
constexpr uint32_t kQuietMessage = 0x000B0071;    // one it completes as a success and nothing else

enum class Mode { kOff, kSteam, kIp };

struct Datagram {
  uint32_t from = 0;
  uint16_t from_port = 0;
  std::vector<uint8_t> data;
};

// One of the game's XSession objects, by its guest object pointer.
struct Session {
  bool host = false;
  uint32_t flags = 0, max_public = 0, max_private = 0;
  uint8_t info[kSessionInfoSize] = {};
  uint64_t nonce = 0;
  uint32_t members = 0;
};

struct Advert {
  uint8_t info[kSessionInfoSize] = {};
  uint64_t nonce = 0, host = 0;
  uint32_t flags = 0, max_public = 0, max_private = 0, members = 0;
  std::vector<std::pair<uint32_t, uint32_t>> contexts;
  std::vector<std::pair<uint32_t, uint64_t>> properties;
  std::vector<uint8_t> qos;
};

constexpr uint32_t kAdvertMagic = 0x454A4831;  // "EJH1"

std::vector<uint8_t> Encode(const Advert& a) {
  std::vector<uint8_t> out;
  auto put = [&](const void* p, size_t n) {
    const auto* b = static_cast<const uint8_t*>(p);
    out.insert(out.end(), b, b + n);
  };
  auto u32 = [&](uint32_t v) { put(&v, 4); };
  auto u64 = [&](uint64_t v) { put(&v, 8); };
  u32(kAdvertMagic);
  put(a.info, kSessionInfoSize);
  u64(a.nonce);
  u64(a.host);
  u32(a.flags);
  u32(a.max_public);
  u32(a.max_private);
  u32(a.members);
  u32(uint32_t(a.contexts.size()));
  for (auto [id, v] : a.contexts) u32(id), u32(v);
  u32(uint32_t(a.properties.size()));
  for (auto [id, v] : a.properties) u32(id), u64(v);
  u32(uint32_t(a.qos.size()));
  put(a.qos.data(), a.qos.size());
  return out;
}

bool Decode(std::span<const uint8_t> in, Advert& a) {
  size_t at = 0;
  auto get = [&](void* p, size_t n) {
    if (at + n > in.size()) return false;
    std::memcpy(p, in.data() + at, n);
    at += n;
    return true;
  };
  uint32_t magic = 0, count = 0;
  if (!get(&magic, 4) || magic != kAdvertMagic || !get(a.info, kSessionInfoSize) || !get(&a.nonce, 8) ||
      !get(&a.host, 8) || !get(&a.flags, 4) || !get(&a.max_public, 4) || !get(&a.max_private, 4) ||
      !get(&a.members, 4) || !get(&count, 4) || count > 64)
    return false;
  a.contexts.resize(count);
  for (auto& [id, v] : a.contexts)
    if (!get(&id, 4) || !get(&v, 4)) return false;
  if (!get(&count, 4) || count > 64) return false;
  a.properties.resize(count);
  for (auto& [id, v] : a.properties)
    if (!get(&id, 4) || !get(&v, 8)) return false;
  if (!get(&count, 4) || count > 1024) return false;
  a.qos.resize(count);
  return get(a.qos.data(), count);
}

// ---------------------------------------------------------------------------------------------------------------
// State.

struct GameSocket {
  uint16_t port = 0;
};

struct Core {
  Mode mode = Mode::kOff;
  std::unique_ptr<net::Link> link;
  bool prepared = false;  // PrepareOnline ran
  rex::kernel::TitleRuntime* title = nullptr;
  uint64_t self = 0;
  uint32_t self_ip = 0;

  std::mutex mutex;
  std::map<uint16_t, std::deque<Datagram>> inbox;  // by the port it is for
  std::set<uint64_t> peers;                         // players the link reaches directly
  std::map<uint32_t, uint64_t> ids;                 // a player's address -> their link id
  std::map<uint32_t, Session> sessions;
  uint32_t hosted = 0;  // the session this player hosts (its object), or 0
  std::map<uint64_t, net::Found> found;  // sessions found by a search or an invite, by their XNKID
  std::optional<net::Found> invite;
  std::map<uint32_t, uint32_t> contexts;       // player 1's
  std::map<uint32_t, uint64_t> properties;     // player 1's, 4 or 8 byte values
  std::vector<uint8_t> qos;                    // XNetQosListen data
  std::map<uint32_t, GameSocket> sockets;      // the game's sockets, by handle

  std::thread pump;
  std::atomic<bool> stop{false};
};

Core& C() {
  static Core core;
  return core;
}

bool Active() { return C().link != nullptr; }

uint32_t AddressOf(uint64_t id) {
  uint64_t h = id * 0x9E3779B97F4A7C15ull;
  h ^= h >> 31;
  uint32_t low = uint32_t(h >> 40) & 0xFFFFFF;
  if ((low & 0xFF) == 0 || (low & 0xFF) == 0xFF) low ^= 0x01;
  return 0x0A000000u | low;
}
bool IsPlayerAddress(uint32_t ip) { return (ip >> 24) == 10; }

void WriteXnAddr(uint8_t* base, uint32_t at, uint64_t id) {
  std::memset(base + at, 0, kXnAddrSize);
  Put32(base, at, AddressOf(id));      // ina
  Put32(base, at + 4, AddressOf(id));  // inaOnline
  Put16(base, at + 8, kGamePort);      // wPortOnline
  base[at + 10] = 0x02;                // abEnet: a locally made MAC address
  for (int i = 0; i < 5; ++i) base[at + 11 + i] = uint8_t(id >> (8 * i));
  Put64(base, at + 16, id);            // abOnline: the link id, then "EWJ"
  std::memcpy(base + at + 24, "EWJ", 3);
}
std::optional<uint64_t> IdOfXnAddr(const uint8_t* base, uint32_t at) {
  if (std::memcmp(base + at + 24, "EWJ", 3) != 0) return std::nullopt;
  return Get64(base, at + 16);
}

uint64_t Random64() {
  static std::mt19937_64 rng{std::random_device{}() ^ uint64_t(std::chrono::steady_clock::now().time_since_epoch().count())};
  static std::mutex m;
  std::lock_guard lock(m);
  return rng();
}

uint64_t KidOf(const uint8_t* info) {
  uint64_t v;
  std::memcpy(&v, info, 8);
  return v;
}

// ---------------------------------------------------------------------------------------------------------------
// Traffic.

// 'G', from address, from port, to address, to port (big endian), then the game's datagram.
constexpr size_t kDatagramHeader = 13;

void SendToPlayer(uint32_t to, std::span<const uint8_t> message) {
  Core& c = C();
  uint64_t target = 0;
  {
    std::lock_guard lock(c.mutex);
    const auto it = c.ids.find(to);
    if (it != c.ids.end() && c.peers.count(it->second)) target = it->second;
  }
  if (!target) target = c.link->Relay();
  if (target) c.link->Send(target, message, false);
}

void Deliver(uint64_t sender, std::vector<uint8_t>& bytes) {
  Core& c = C();
  if (bytes.size() < kDatagramHeader || bytes[0] != 'G') return;
  const uint8_t* p = bytes.data();
  const uint32_t from = Get32(p, 1), to = Get32(p, 7);
  const uint16_t from_port = Get16(p, 5), to_port = Get16(p, 11);
  {
    std::lock_guard lock(c.mutex);
    if (!c.ids.count(from)) c.ids[from] = sender;
  }
  if (to != c.self_ip) {
    // A direct connection's host passes on what players send each other.
    if (!c.link->Relay()) SendToPlayer(to, bytes);
    return;
  }
  std::lock_guard lock(c.mutex);
  auto& queue = c.inbox[to_port];
  if (queue.size() >= 512) queue.pop_front();
  queue.push_back({from, from_port, std::vector<uint8_t>(bytes.begin() + kDatagramHeader, bytes.end())});
}

void Pump() {
  Core& c = C();
  while (!c.stop.load()) {
    net::Event e;
    bool any = false;
    while (c.link->Poll(e)) {
      any = true;
      switch (e.kind) {
        case net::Event::kMessage:
          Deliver(e.peer, e.bytes);
          break;
        case net::Event::kPeerJoined: {
          std::lock_guard lock(c.mutex);
          c.peers.insert(e.peer);
          c.ids[AddressOf(e.peer)] = e.peer;
          break;
        }
        case net::Event::kPeerLeft: {
          std::lock_guard lock(c.mutex);
          c.peers.erase(e.peer);
          break;
        }
        case net::Event::kInvite: {
          Advert advert;
          if (!Decode(e.invite.advert, advert)) break;
          {
            std::lock_guard lock(c.mutex);
            c.found[KidOf(advert.info)] = e.invite;
            c.invite = e.invite;
          }
          REXLOG_INFO("EWJ online: invite accepted; the game takes it from here");
          if (c.title) c.title->GetNotificationBroadcaster().BroadcastNotification(kInviteAccepted, 0);
          break;
        }
      }
    }
    if (!any) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
}

// ---------------------------------------------------------------------------------------------------------------
// XSession (XGI messages).

void Republish() {
  Core& c = C();
  std::vector<uint8_t> bytes;
  {
    std::lock_guard lock(c.mutex);
    const auto it = c.sessions.find(c.hosted);
    if (it == c.sessions.end()) return;
    const Session& s = it->second;
    Advert a;
    std::memcpy(a.info, s.info, kSessionInfoSize);
    a.nonce = s.nonce;
    a.host = c.self;
    a.flags = s.flags;
    a.max_public = s.max_public;
    a.max_private = s.max_private;
    a.members = s.members;
    a.contexts.assign(c.contexts.begin(), c.contexts.end());
    a.properties.assign(c.properties.begin(), c.properties.end());
    a.qos = c.qos;
    bytes = Encode(a);
  }
  c.link->Host(bytes);
}

// XSessionCreate: {object, flags, public slots, private slots, user index, XSESSION_INFO*, nonce*}
bool CreateSession(uint8_t* base, uint32_t args) {
  Core& c = C();
  const uint32_t obj = Get32(base, args), flags = Get32(base, args + 4), info = Get32(base, args + 20),
                 nonce = Get32(base, args + 24);
  Session s;
  s.flags = flags;
  s.max_public = Get32(base, args + 8);
  s.max_private = Get32(base, args + 12);
  if (flags & kCreateHost) {
    s.host = true;
    uint64_t kid = Random64();
    std::memcpy(s.info, &kid, 8);
    s.info[0] = uint8_t(0x80 | (s.info[0] & 0x0F));  // an online peer session
    WriteXnAddr(s.info, 8, c.self);
    const uint64_t key0 = Random64(), key1 = Random64();
    std::memcpy(s.info + 44, &key0, 8);
    std::memcpy(s.info + 52, &key1, 8);
    s.nonce = Random64();
    if (info) std::memcpy(base + info, s.info, kSessionInfoSize);
    if (nonce) Put64(base, nonce, s.nonce);
    {
      std::lock_guard lock(c.mutex);
      c.sessions[obj] = s;
      c.hosted = obj;
    }
    REXLOG_INFO("EWJ online: hosting a match ({} public, {} private slots) on {}", s.max_public, s.max_private,
                c.link->Name());
    Republish();
    return true;
  }
  if (!info) return false;
  std::memcpy(s.info, base + info, kSessionInfoSize);
  std::optional<net::Found> target;
  {
    std::lock_guard lock(c.mutex);
    const auto it = c.found.find(KidOf(s.info));
    if (it != c.found.end()) target = it->second;
  }
  if (!target) {
    REXLOG_WARN("EWJ online: the game joined a session this player never found");
    return false;
  }
  Advert advert;
  if (Decode(target->advert, advert)) s.nonce = advert.nonce;
  if (nonce) Put64(base, nonce, s.nonce);
  if (!c.link->Join(*target)) {
    REXLOG_WARN("EWJ online: could not reach the host");
    return false;
  }
  {
    std::lock_guard lock(c.mutex);
    c.sessions[obj] = s;
    c.ids[AddressOf(target->host)] = target->host;
    c.invite.reset();
  }
  REXLOG_INFO("EWJ online: joined a match on {}", c.link->Name());
  return true;
}

void DeleteSession(uint8_t* base, uint32_t args) {
  Core& c = C();
  const uint32_t obj = Get32(base, args);
  bool was_host = false, known = false;
  {
    std::lock_guard lock(c.mutex);
    const auto it = c.sessions.find(obj);
    if (it == c.sessions.end()) return;
    known = true;
    was_host = it->second.host;
    c.sessions.erase(it);
    if (c.hosted == obj) c.hosted = 0;
  }
  if (!known) return;
  if (was_host) c.link->Host({});
  else c.link->Leave();
  REXLOG_INFO("EWJ online: the match ended");
}

// XSessionJoinLocal/Remote and XSessionLeaveLocal/Remote: {object, count, xuids*, ...}
void CountMembers(uint8_t* base, uint32_t args, bool join) {
  Core& c = C();
  const uint32_t obj = Get32(base, args), count = std::min<uint32_t>(Get32(base, args + 4), 16);
  bool hosted = false;
  {
    std::lock_guard lock(c.mutex);
    const auto it = c.sessions.find(obj);
    if (it == c.sessions.end()) return;
    Session& s = it->second;
    s.members = join ? s.members + count : (s.members > count ? s.members - count : 0);
    hosted = s.host;
  }
  if (hosted) Republish();
}

// XSessionSearch(Ex): {procedure, user, max results, property count (16 bits), context count (16 bits), properties*,
// contexts*, results buffer size, results*}
void Search(uint8_t* base, uint32_t args) {
  Core& c = C();
  const uint32_t max_results = std::min<uint32_t>(Get32(base, args + 8), 50);
  const uint32_t size = Get32(base, args + 24), out = Get32(base, args + 28);
  if (!out || size < 8) return;
  std::vector<net::Found> found = c.link->Search();
  std::vector<Advert> adverts;
  {
    std::lock_guard lock(c.mutex);
    for (auto& f : found) {
      Advert a;
      if (!Decode(f.advert, a) || a.host == c.self) continue;
      c.found[KidOf(a.info)] = f;
      adverts.push_back(std::move(a));
    }
  }
  // Header, then the results, then their properties and contexts.
  uint32_t count = std::min<uint32_t>(uint32_t(adverts.size()), max_results);
  auto need = [&](uint32_t n) {
    uint32_t total = 8 + n * kSearchResultSize;
    for (uint32_t i = 0; i < n; ++i)
      total += uint32_t(adverts[i].properties.size()) * kPropertySize + uint32_t(adverts[i].contexts.size()) * kContextSize;
    return total;
  };
  while (count && need(count) > size) --count;
  std::memset(base + out, 0, 8);
  Put32(base, out, count);
  Put32(base, out + 4, count ? out + 8 : 0);
  uint32_t extra = out + 8 + count * kSearchResultSize;
  for (uint32_t i = 0; i < count; ++i) {
    const Advert& a = adverts[i];
    const uint32_t r = out + 8 + i * kSearchResultSize;
    std::memset(base + r, 0, kSearchResultSize);
    std::memcpy(base + r, a.info, kSessionInfoSize);
    const uint32_t filled = std::min(a.members, a.max_public);
    Put32(base, r + 60, a.max_public - filled);
    Put32(base, r + 64, a.max_private);
    Put32(base, r + 68, filled);
    Put32(base, r + 72, 0);
    Put32(base, r + 76, uint32_t(a.properties.size()));
    Put32(base, r + 80, uint32_t(a.contexts.size()));
    Put32(base, r + 84, a.properties.empty() ? 0 : extra);
    for (auto [id, v] : a.properties) {
      std::memset(base + extra, 0, kPropertySize);
      Put32(base, extra, id);
      base[extra + 8] = uint8_t(id >> 28);  // the XUSER_DATA type is the id's top nibble
      if ((id >> 28) == 2 || (id >> 28) == 3 || (id >> 28) == 7) Put64(base, extra + 16, v);
      else Put32(base, extra + 16, uint32_t(v));
      extra += kPropertySize;
    }
    Put32(base, r + 88, a.contexts.empty() ? 0 : extra);
    for (auto [id, v] : a.contexts) {
      Put32(base, extra, id);
      Put32(base, extra + 4, v);
      extra += kContextSize;
    }
  }
  REXLOG_INFO("EWJ online: the search found {} match(es)", count);
}

// XSessionGetInvitationData: {user, XSESSION_INFO*}
bool InvitationData(uint8_t* base, uint32_t args) {
  Core& c = C();
  const uint32_t info = Get32(base, args + 4);
  std::lock_guard lock(c.mutex);
  if (!c.invite || !info) return false;
  Advert a;
  if (!Decode(c.invite->advert, a)) return false;
  std::memcpy(base + info, a.info, kSessionInfoSize);
  return true;
}

// XSessionGetDetails: {object, size*, XSESSION_LOCAL_DETAILS*}
bool Details(uint8_t* base, uint32_t args) {
  Core& c = C();
  const uint32_t obj = Get32(base, args), out = Get32(base, args + 8);
  std::lock_guard lock(c.mutex);
  const auto it = c.sessions.find(obj);
  if (it == c.sessions.end() || !out) return false;
  const Session& s = it->second;
  std::memset(base + out, 0, 128);
  Put32(base, out, s.host ? 0 : 0xFE);
  Put32(base, out + 4, c.contexts.count(0x800A) ? c.contexts[0x800A] : 0);  // X_CONTEXT_GAME_TYPE
  Put32(base, out + 8, c.contexts.count(0x800B) ? c.contexts[0x800B] : 0);  // X_CONTEXT_GAME_MODE
  Put32(base, out + 12, s.flags);
  Put32(base, out + 16, s.max_public);
  Put32(base, out + 20, s.max_private);
  Put32(base, out + 24, s.max_public > s.members ? s.max_public - s.members : 0);
  Put32(base, out + 28, s.max_private);
  Put32(base, out + 32, s.members);
  Put32(base, out + 40, 1);  // XSESSION_STATE_LOBBY
  Put64(base, out + 48, s.nonce);
  std::memcpy(base + out + 56, s.info, kSessionInfoSize);
  return true;
}

REX_EXTERN(__imp__XMsgStartIORequest);

void StartIORequest(PPCContext& ctx, uint8_t* base) {
  if (!Active() || ctx.r3.u32 != 0xFB) return __imp__XMsgStartIORequest(ctx, base);
  Core& c = C();
  const uint32_t message = ctx.r4.u32, args = ctx.r6.u32;
  bool ok = true;
  switch (message) {
    case 0x000B0006:  // XUserSetContextEx: {user, pad[12], id, value}
      if (Get32(base, args) == 0) {
        std::lock_guard lock(c.mutex);
        c.contexts[Get32(base, args + 16)] = Get32(base, args + 20);
      }
      break;
    case 0x000B0007: {  // XUserSetPropertyEx: {user, pad[12], id, size, value*}
      const uint32_t size = Get32(base, args + 20), value = Get32(base, args + 24);
      if (Get32(base, args) == 0 && value && (size == 4 || size == 8)) {
        std::lock_guard lock(c.mutex);
        c.properties[Get32(base, args + 16)] = size == 4 ? Get32(base, value) : Get64(base, value);
      }
      break;
    }
    case 0x000B0010:
      ok = CreateSession(base, args);
      break;
    case 0x000B0011:
      DeleteSession(base, args);
      break;
    case 0x000B0012:
      CountMembers(base, args, true);
      break;
    case 0x000B0013:  // XSessionLeaveLocal/Remote: XGI has no answer for it
      CountMembers(base, args, false);
      ctx.r4.u64 = kQuietMessage;
      break;
    case 0x000B0016:
    case 0x000B001C:
      Search(base, args);
      break;
    case 0x000B0019:
      ok = InvitationData(base, args);
      break;
    case 0x000B001D:
      ok = Details(base, args);
      break;
    default:
      break;
  }
  if (!ok) ctx.r4.u64 = kFailMessage;
  __imp__XMsgStartIORequest(ctx, base);
}

// ---------------------------------------------------------------------------------------------------------------
// XNet.

#define EWJ_NET_IMPORT(name) REX_EXTERN(__imp__NetDll_##name)
EWJ_NET_IMPORT(XNetGetTitleXnAddr);
EWJ_NET_IMPORT(XNetGetEthernetLinkStatus);
EWJ_NET_IMPORT(XNetXnAddrToMachineId);
EWJ_NET_IMPORT(XNetXnAddrToInAddr);
EWJ_NET_IMPORT(XNetInAddrToXnAddr);
EWJ_NET_IMPORT(XNetRegisterKey);
EWJ_NET_IMPORT(XNetUnregisterKey);
EWJ_NET_IMPORT(XNetCreateKey);
EWJ_NET_IMPORT(XNetConnect);
EWJ_NET_IMPORT(XNetGetConnectStatus);
EWJ_NET_IMPORT(XNetUnregisterInAddr);
EWJ_NET_IMPORT(XNetQosListen);
EWJ_NET_IMPORT(XNetQosLookup);
EWJ_NET_IMPORT(socket);
EWJ_NET_IMPORT(bind);
EWJ_NET_IMPORT(closesocket);
EWJ_NET_IMPORT(sendto);
EWJ_NET_IMPORT(recvfrom);
REX_EXTERN(__imp__XamShowGameInviteUI);
REX_EXTERN(__imp__XamShowFriendsUI);

// XNetGetTitleXnAddr(caller, XNADDR*)
void GetTitleXnAddr(PPCContext& ctx, uint8_t* base) {
  if (!Active() || !ctx.r4.u32) return __imp__NetDll_XNetGetTitleXnAddr(ctx, base);
  WriteXnAddr(base, ctx.r4.u32, C().self);
  ctx.r3.u64 = 0x04 | 0x20 | 0x40 | 0x80;  // static address, gateway, DNS, online
}

void GetEthernetLinkStatus(PPCContext& ctx, uint8_t* base) {
  if (!Active()) return __imp__NetDll_XNetGetEthernetLinkStatus(ctx, base);
  ctx.r3.u64 = 0x01 | 0x02 | 0x08;  // active, 100 Mbps, full duplex
}

// XNetXnAddrToMachineId(caller, XNADDR*, machine id*)
void XnAddrToMachineId(PPCContext& ctx, uint8_t* base) {
  if (!Active() || !ctx.r4.u32 || !ctx.r5.u32) return __imp__NetDll_XNetXnAddrToMachineId(ctx, base);
  const auto id = IdOfXnAddr(base, ctx.r4.u32);
  Put64(base, ctx.r5.u32, 0xFA00000000000000ull | ((id ? *id : 0) & 0x00FFFFFFFFFFFFFFull));
  ctx.r3.u64 = 0;
}

// XNetXnAddrToInAddr(caller, XNADDR*, XNKID*, IN_ADDR*)
void XnAddrToInAddr(PPCContext& ctx, uint8_t* base) {
  if (!Active() || !ctx.r4.u32 || !ctx.r6.u32) return __imp__NetDll_XNetXnAddrToInAddr(ctx, base);
  const auto id = IdOfXnAddr(base, ctx.r4.u32);
  if (!id) return __imp__NetDll_XNetXnAddrToInAddr(ctx, base);
  {
    std::lock_guard lock(C().mutex);
    if (!C().ids.count(AddressOf(*id))) C().ids[AddressOf(*id)] = *id;
  }
  Put32(base, ctx.r6.u32, AddressOf(*id));
  ctx.r3.u64 = 0;
}

// XNetInAddrToXnAddr(caller, IN_ADDR, XNADDR*, XNKID*)
void InAddrToXnAddr(PPCContext& ctx, uint8_t* base) {
  if (!Active()) return __imp__NetDll_XNetInAddrToXnAddr(ctx, base);
  Core& c = C();
  const uint32_t ip = ctx.r4.u32;
  uint64_t id = 0;
  uint8_t kid[8] = {};
  {
    std::lock_guard lock(c.mutex);
    if (ip == c.self_ip) id = c.self;
    for (const auto& [address, player] : c.ids)
      if (address == ip && AddressOf(player) == ip) id = player;
    for (const auto& [obj, s] : c.sessions) std::memcpy(kid, s.info, 8);
  }
  if (!id) {
    ctx.r3.u64 = 0x80070057;  // E_INVALIDARG
    return;
  }
  if (ctx.r5.u32) WriteXnAddr(base, ctx.r5.u32, id);
  if (ctx.r6.u32) std::memcpy(base + ctx.r6.u32, kid, 8);
  ctx.r3.u64 = 0;
}

void Succeed(PPCContext& ctx, uint8_t*) { ctx.r3.u64 = 0; }

#define EWJ_SUCCEED_ONLINE(name)                                    \
  void name(PPCContext& ctx, uint8_t* base) {                       \
    if (!Active()) return __imp__NetDll_XNet##name(ctx, base);      \
    Succeed(ctx, base);                                             \
  }
EWJ_SUCCEED_ONLINE(RegisterKey)
EWJ_SUCCEED_ONLINE(UnregisterKey)
EWJ_SUCCEED_ONLINE(Connect)
EWJ_SUCCEED_ONLINE(UnregisterInAddr)

// XNetCreateKey(caller, XNKID*, XNKEY*)
void CreateKey(PPCContext& ctx, uint8_t* base) {
  if (!Active()) return __imp__NetDll_XNetCreateKey(ctx, base);
  if (ctx.r4.u32) {
    Put64(base, ctx.r4.u32, Random64());
    base[ctx.r4.u32] = uint8_t(0x80 | (base[ctx.r4.u32] & 0x0F));
  }
  if (ctx.r5.u32) {
    Put64(base, ctx.r5.u32, Random64());
    Put64(base, ctx.r5.u32 + 8, Random64());
  }
  ctx.r3.u64 = 0;
}

void GetConnectStatus(PPCContext& ctx, uint8_t* base) {
  if (!Active()) return __imp__NetDll_XNetGetConnectStatus(ctx, base);
  ctx.r3.u64 = 2;  // XNET_CONNECT_STATUS_CONNECTED
}

// XNetQosListen(caller, XNKID*, data*, size, bits per second, flags)
void QosListen(PPCContext& ctx, uint8_t* base) {
  if (!Active()) return __imp__NetDll_XNetQosListen(ctx, base);
  const uint32_t data = ctx.r5.u32, size = std::min<uint32_t>(ctx.r6.u32, 1024), flags = ctx.r8.u32;
  bool changed = false;
  {
    std::lock_guard lock(C().mutex);
    if (flags & 0x04) {  // XNET_QOS_LISTEN_SET_DATA
      C().qos.assign(data ? base + data : base, data ? base + data + size : base);
      changed = true;
    }
    if (flags & 0x10) {  // XNET_QOS_LISTEN_RELEASE
      C().qos.clear();
      changed = true;
    }
  }
  if (changed) Republish();
  ctx.r3.u64 = 0;
}

// XNetQosLookup(caller, count, XNADDR**, XNKID**, XNKEY**, server count, servers, service ids, probes,
// bits per second, flags, event, XNQOS**): every player answers at once, with the QoS data their advert carries.
void QosLookup(PPCContext& ctx, uint8_t* base) {
  if (!Active()) return __imp__NetDll_XNetQosLookup(ctx, base);
  Core& c = C();
  const uint32_t count = std::min<uint32_t>(ctx.r4.u32, 64), addresses = ctx.r5.u32;
  const uint32_t probes = StackArg(ctx, base, 8), event = StackArg(ctx, base, 11), out = StackArg(ctx, base, 12);
  std::vector<std::vector<uint8_t>> data(count);
  {
    std::lock_guard lock(c.mutex);
    for (uint32_t i = 0; i < count && addresses; ++i) {
      const uint32_t xnaddr = Get32(base, addresses + i * 4);
      const auto id = xnaddr ? IdOfXnAddr(base, xnaddr) : std::nullopt;
      if (!id) continue;
      for (const auto& [kid, f] : c.found) {
        Advert a;
        if (Decode(f.advert, a) && a.host == *id) data[i] = a.qos;
      }
    }
  }
  uint32_t total = 8 + count * 24;
  for (const auto& d : data) total += uint32_t(d.size());
  const uint32_t qos = c.title->GetGuestHeap().SystemHeapAlloc(std::max<uint32_t>(total, 32));
  std::memset(base + qos, 0, total);
  Put32(base, qos, count);
  Put32(base, qos + 4, 0);
  uint32_t extra = qos + 8 + count * 24;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t info = qos + 8 + i * 24;
    base[info] = uint8_t(0x01 | 0x02 | (data[i].empty() ? 0 : 0x08));  // complete, contacted, data received
    Put16(base, info + 2, uint16_t(probes ? probes : 1));
    Put16(base, info + 4, uint16_t(probes ? probes : 1));
    Put16(base, info + 6, uint16_t(data[i].size()));
    Put32(base, info + 8, data[i].empty() ? 0 : extra);
    Put16(base, info + 12, 20);  // round trip, ms
    Put16(base, info + 14, 25);
    Put32(base, info + 16, 4000000);
    Put32(base, info + 20, 4000000);
    if (!data[i].empty()) std::memcpy(base + extra, data[i].data(), data[i].size());
    extra += uint32_t(data[i].size());
  }
  if (out) Put32(base, out, qos);
  if (event) {
    auto e = c.title->GetObjectTable().Get<rex::kernel::IGuestEvent>(event);
    if (e) e->Set();
  }
  ctx.r3.u64 = 0;
}

// ---------------------------------------------------------------------------------------------------------------
// The game's sockets.

// socket(caller, family, type, protocol)
void Socket(PPCContext& ctx, uint8_t* base) {
  __imp__NetDll_socket(ctx, base);
  if (ctx.r3.u32 == 0xFFFFFFFF) return;
  std::lock_guard lock(C().mutex);
  C().sockets[ctx.r3.u32] = {};
}

// bind(caller, socket, sockaddr*, size)
void Bind(PPCContext& ctx, uint8_t* base) {
  const uint32_t s = ctx.r4.u32, name = ctx.r5.u32;
  if (name) {
    std::lock_guard lock(C().mutex);
    C().sockets[s].port = Get16(base, name + 2);
  }
  __imp__NetDll_bind(ctx, base);
}

void CloseSocket(PPCContext& ctx, uint8_t* base) {
  {
    std::lock_guard lock(C().mutex);
    C().sockets.erase(ctx.r4.u32);
  }
  __imp__NetDll_closesocket(ctx, base);
}

// sendto(caller, socket, buffer, length, flags, sockaddr*, size)
void SendTo(PPCContext& ctx, uint8_t* base) {
  const uint32_t to = ctx.r8.u32;
  if (!Active() || !to || !IsPlayerAddress(Get32(base, to + 4))) return __imp__NetDll_sendto(ctx, base);
  Core& c = C();
  const uint32_t buffer = ctx.r5.u32, length = std::min<uint32_t>(ctx.r6.u32, 1300);
  uint16_t port = 0;
  {
    std::lock_guard lock(c.mutex);
    const auto it = c.sockets.find(ctx.r4.u32);
    if (it != c.sockets.end()) port = it->second.port;
  }
  std::vector<uint8_t> message(kDatagramHeader + length);
  message[0] = 'G';
  Put32(message.data(), 1, c.self_ip);
  Put16(message.data(), 5, port);
  Put32(message.data(), 7, Get32(base, to + 4));
  Put16(message.data(), 11, Get16(base, to + 2));
  if (length) std::memcpy(message.data() + kDatagramHeader, base + buffer, length);
  SendToPlayer(Get32(base, to + 4), message);
  ctx.r3.u64 = length;
}

// recvfrom(caller, socket, buffer, length, flags, sockaddr*, size*)
void RecvFrom(PPCContext& ctx, uint8_t* base) {
  if (!Active()) return __imp__NetDll_recvfrom(ctx, base);
  Core& c = C();
  Datagram d;
  {
    std::lock_guard lock(c.mutex);
    const auto s = c.sockets.find(ctx.r4.u32);
    if (s == c.sockets.end()) return __imp__NetDll_recvfrom(ctx, base);
    auto q = c.inbox.find(s->second.port);
    if (q == c.inbox.end() || q->second.empty()) return __imp__NetDll_recvfrom(ctx, base);
    d = std::move(q->second.front());
    q->second.pop_front();
  }
  const uint32_t n = std::min<uint32_t>(ctx.r6.u32, uint32_t(d.data.size()));
  if (n) std::memcpy(base + ctx.r5.u32, d.data.data(), n);
  if (const uint32_t from = ctx.r8.u32) {
    std::memset(base + from, 0, 16);
    Put16(base, from, 2);  // AF_INET
    Put16(base, from + 2, d.from_port);
    Put32(base, from + 4, d.from);
  }
  if (ctx.r9.u32) Put32(base, ctx.r9.u32, 16);
  ctx.r3.u64 = n;
}

// ---------------------------------------------------------------------------------------------------------------
// The guide's invite and friends windows: Steam's overlay.

void ShowGameInviteUI(PPCContext& ctx, uint8_t* base) {
  if (!Active()) return __imp__XamShowGameInviteUI(ctx, base);
  REXLOG_INFO("EWJ online: Invite Friends: opening the invite window");
  C().link->ShowInvite();
  ctx.r3.u64 = 0;
}
void ShowFriendsUI(PPCContext& ctx, uint8_t* base) {
  if (!Active()) return __imp__XamShowFriendsUI(ctx, base);
  REXLOG_INFO("EWJ online: opening the friends list (the invite window in a lobby)");
  C().link->ShowFriends();
  ctx.r3.u64 = 0;
}

}  // namespace

void PrepareOnline() {
  Core& c = C();
  if (c.prepared) return;
  c.prepared = true;
  if (Settings().online.Get() != "steam") return;
  c.link = net::MakeSteamLink();
  if (!c.link) REXLOG_WARN("EWJ online: Steam is not available, so the game stays offline");
}

void StartOnline(rex::kernel::TitleRuntime& title) {
  Core& c = C();
  c.title = &title;
  if (c.pump.joinable()) return;
  PrepareOnline();
  const std::string mode = Settings().online.Get();
  if (mode == "ip") {
    c.link = net::MakeUdpLink(uint16_t(Settings().online_port.Get()), Settings().online_address.Get());
  }
  if (!c.link) return;
  c.self = c.link->Self();
  c.self_ip = AddressOf(c.self);
  REXLOG_INFO("EWJ online: online co-op over {} (this player is {}.{}.{}.{} to the game)", c.link->Name(),
              c.self_ip >> 24, (c.self_ip >> 16) & 255, (c.self_ip >> 8) & 255, c.self_ip & 255);
  c.pump = std::thread(Pump);
}

void StopOnlinePump() {
  Core& c = C();
  c.stop = true;
  if (c.pump.joinable()) c.pump.join();
}

void StopOnline() {
  Core& c = C();
  if (!c.link) return;
  StopOnlinePump();
  c.link.reset();
}

bool LiveSignedIn() {
#if EWJ_DEV_AIDS
  static const bool dev = [] {
    const char* v = std::getenv("EWJ_DEV_LIVE");
    return v && *v == '1';
  }();
  if (dev) return true;
#endif
  return Active();
}

std::string OnlineName() {
  static const std::string name = [] {
    std::string raw = Settings().online_name.Get();
    if (raw.empty() && C().link) raw = C().link->PlayerName();
    std::string out;
    for (unsigned char ch : raw) {
      if (out.size() >= 15) break;
      if (std::isalnum(ch) || ch == ' ' || ch == '_' || ch == '-' || ch == '.') out += char(ch);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    if (out.empty()) out = "Player";
    REXLOG_INFO("EWJ online: playing as \"{}\"", out);
    return out;
  }();
  return name;
}

uint64_t OnlineXuid() {
  const uint64_t self = C().self ? C().self : 0x45574A01;
  return 0x0009000000000000ull | ((self * 0x9E3779B97F4A7C15ull) >> 16);
}

}  // namespace ewj

EWJ_OVERRIDE_IMPORT(XMsgStartIORequest, ewj::StartIORequest);
EWJ_OVERRIDE_IMPORT(NetDll_XNetGetTitleXnAddr, ewj::GetTitleXnAddr);
EWJ_OVERRIDE_IMPORT(NetDll_XNetGetEthernetLinkStatus, ewj::GetEthernetLinkStatus);
EWJ_OVERRIDE_IMPORT(NetDll_XNetXnAddrToMachineId, ewj::XnAddrToMachineId);
EWJ_OVERRIDE_IMPORT(NetDll_XNetXnAddrToInAddr, ewj::XnAddrToInAddr);
EWJ_OVERRIDE_IMPORT(NetDll_XNetInAddrToXnAddr, ewj::InAddrToXnAddr);
EWJ_OVERRIDE_IMPORT(NetDll_XNetRegisterKey, ewj::RegisterKey);
EWJ_OVERRIDE_IMPORT(NetDll_XNetUnregisterKey, ewj::UnregisterKey);
EWJ_OVERRIDE_IMPORT(NetDll_XNetCreateKey, ewj::CreateKey);
EWJ_OVERRIDE_IMPORT(NetDll_XNetConnect, ewj::Connect);
EWJ_OVERRIDE_IMPORT(NetDll_XNetGetConnectStatus, ewj::GetConnectStatus);
EWJ_OVERRIDE_IMPORT(NetDll_XNetUnregisterInAddr, ewj::UnregisterInAddr);
EWJ_OVERRIDE_IMPORT(NetDll_XNetQosListen, ewj::QosListen);
EWJ_OVERRIDE_IMPORT(NetDll_XNetQosLookup, ewj::QosLookup);
EWJ_OVERRIDE_IMPORT(NetDll_socket, ewj::Socket);
EWJ_OVERRIDE_IMPORT(NetDll_bind, ewj::Bind);
EWJ_OVERRIDE_IMPORT(NetDll_closesocket, ewj::CloseSocket);
EWJ_OVERRIDE_IMPORT(NetDll_sendto, ewj::SendTo);
EWJ_OVERRIDE_IMPORT(NetDll_recvfrom, ewj::RecvFrom);
EWJ_OVERRIDE_IMPORT(XamShowGameInviteUI, ewj::ShowGameInviteUI);
EWJ_OVERRIDE_IMPORT(XamShowFriendsUI, ewj::ShowFriendsUI);

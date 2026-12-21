// What carries online co-op between players' PCs (issue #14): Steam (app 480, Spacewar, with friends' invites) or a
// direct UDP connection to an address. online.cpp turns the game's Xbox LIVE sessions and traffic into messages on a
// Link; a Link only knows players by a 64 bit id (a Steam ID, or a random number for a direct connection).

#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace ewj::net {

// A session another player hosts, as a search or an invite found it.
struct Found {
  uint64_t host = 0;            // the host's id on the link
  uint64_t room = 0;            // Steam: the lobby to join; 0 on a direct connection
  std::vector<uint8_t> advert;  // what the host published (online.cpp)
};

struct Event {
  enum Kind { kMessage, kPeerJoined, kPeerLeft, kInvite } kind = kMessage;
  uint64_t peer = 0;
  std::vector<uint8_t> bytes;  // kMessage: the message
  Found invite;                // kInvite: the session the player accepted an invite to
};

class Link {
 public:
  virtual ~Link() = default;
  virtual const char* Name() const = 0;
  virtual uint64_t Self() const = 0;
  // The player's name on the link (their Steam name), or "" when it has none.
  virtual std::string PlayerName() const = 0;
  // Starts hosting, or updates what others see, with this advert; an empty advert stops hosting.
  virtual void Host(std::span<const uint8_t> advert) = 0;
  // Sessions this player can join. Blocks for up to about a second.
  virtual std::vector<Found> Search() = 0;
  virtual bool Join(const Found& session) = 0;
  virtual void Leave() = 0;
  // A player with no direct route is reached through this one (a direct connection's host), or 0.
  virtual uint64_t Relay() const = 0;
  virtual bool Send(uint64_t peer, std::span<const uint8_t> bytes, bool reliable) = 0;
  // Called often, from one thread only.
  virtual bool Poll(Event& out) = 0;
  // The Steam overlay's invite and friends windows (nothing on a direct connection).
  virtual void ShowInvite() = 0;
  virtual void ShowFriends() = 0;
};

// A direct connection: a host listens on `port`; others reach the host at `address` ("name or IP", ":port" optional).
std::unique_ptr<Link> MakeUdpLink(uint16_t port, const std::string& address);

// Steam as Spacewar (app 480). nullptr when Steam is not running, not signed in or its library is missing.
std::unique_ptr<Link> MakeSteamLink();

}  // namespace ewj::net

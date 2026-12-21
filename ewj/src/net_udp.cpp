// Online co-op over a direct UDP connection (issue #14). The player who creates a match is the host and listens on
// a UDP port (27015 unless the launcher says otherwise; their router must forward it to their PC for players outside
// their home network). Everyone else enters the host's address in the launcher: a search asks that address for its
// session, and joining it says hello. Players who join talk only to the host, which passes on what they send each
// other (Link::Relay).
//
// Every datagram: "EJ", version, type, the sender's id (8 bytes, little endian), then the body.
//   Q  query      -> A advert (empty when the host has no session)
//   H  hello      -> W welcome; the host adds the sender as a player
//   K  keep alive (every second; a player not heard from for 10 seconds has left)
//   B  bye
//   M  a message for online.cpp

#include "net_link.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <random>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using SocketHandle = SOCKET;
constexpr SocketHandle kNoSocket = INVALID_SOCKET;
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SocketHandle = int;
constexpr SocketHandle kNoSocket = -1;
#endif

#include <rex/logging/logger.h>

namespace ewj::net {
namespace {

using Clock = std::chrono::steady_clock;
constexpr uint8_t kVersion = 1;
constexpr size_t kHeader = 12;
constexpr size_t kMaxDatagram = 1400;
constexpr auto kKeepAlive = std::chrono::seconds(1);
constexpr auto kTimeout = std::chrono::seconds(10);

void CloseSocket(SocketHandle s) {
#ifdef _WIN32
  closesocket(s);
#else
  close(s);
#endif
}

// Test aid (test builds only): EWJ_DEV_NET_LOOPBACK=1 keeps every socket on 127.0.0.1, for two copies of the game
// on one PC without Windows asking whether the game may use the network.
bool LoopbackOnly() {
#if EWJ_DEV_AIDS
  static const bool on = [] {
    const char* v = std::getenv("EWJ_DEV_NET_LOOPBACK");
    return v && *v == '1';
  }();
  return on;
#else
  return false;
#endif
}

bool SameAddress(const sockaddr_in& a, const sockaddr_in& b) {
  return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

std::string Text(const sockaddr_in& a) {
  char ip[INET_ADDRSTRLEN] = {};
  inet_ntop(AF_INET, &a.sin_addr, ip, sizeof(ip));
  return std::string(ip) + ":" + std::to_string(ntohs(a.sin_port));
}

class UdpLink final : public Link {
 public:
  UdpLink(uint16_t port, std::string address) : port_(port), address_(std::move(address)) {
#ifdef _WIN32
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
#endif
    std::random_device rd;
    self_ = (uint64_t(rd()) << 32 | rd()) | 1;
    Open(0);
  }
  ~UdpLink() override {
    Leave();
    Host({});
    if (socket_ != kNoSocket) CloseSocket(socket_);
  }

  const char* Name() const override { return "direct connection"; }
  uint64_t Self() const override { return self_; }
  std::string PlayerName() const override { return {}; }

  void Host(std::span<const uint8_t> advert) override {
    std::lock_guard lock(mutex_);
    if (advert.empty()) {
      if (!hosting_) return;
      hosting_ = false;
      advert_.clear();
      for (const auto& [id, peer] : peers_) SendLocked(peer.address, 'B', {});
      for (const auto& [id, peer] : peers_) left_.push_back(id);
      peers_.clear();
      REXLOG_INFO("EWJ online: stopped hosting on UDP port {}", port_);
      return;
    }
    advert_.assign(advert.begin(), advert.end());
    if (hosting_) return;
    if (!Open(port_)) {
      REXLOG_WARN("EWJ online: could not listen on UDP port {} (is another program using it?)", port_);
      return;
    }
    hosting_ = true;
    REXLOG_INFO("EWJ online: hosting on UDP port {}", port_);
  }

  std::vector<Found> Search() override {
    sockaddr_in target{};
    if (!Resolve(target)) return {};
    {
      std::lock_guard lock(mutex_);
      answers_.clear();
      for (int i = 0; i < 3; ++i) SendLocked(target, 'Q', {});
    }
    std::unique_lock lock(mutex_);
    answered_.wait_for(lock, std::chrono::milliseconds(900), [&] { return !answers_.empty(); });
    std::vector<Found> found;
    for (auto& [host, answer] : answers_) {
      if (answer.second.empty()) continue;
      found.push_back({host, 0, answer.second});
      host_address_[host] = answer.first;
    }
    if (found.empty()) REXLOG_INFO("EWJ online: no session at {}", Text(target));
    return found;
  }

  bool Join(const Found& session) override {
    std::lock_guard lock(mutex_);
    const auto it = host_address_.find(session.host);
    if (it == host_address_.end()) return false;
    host_ = session.host;
    Peer& peer = peers_[host_];
    peer.address = it->second;
    peer.heard = Clock::now();
    SendLocked(peer.address, 'H', {});
    joined_.push_back(host_);
    REXLOG_INFO("EWJ online: joining the session at {}", Text(peer.address));
    return true;
  }

  void Leave() override {
    std::lock_guard lock(mutex_);
    if (!host_) return;
    const auto it = peers_.find(host_);
    if (it != peers_.end()) {
      SendLocked(it->second.address, 'B', {});
      peers_.erase(it);
      left_.push_back(host_);
    }
    host_ = 0;
  }

  uint64_t Relay() const override { return host_; }

  bool Send(uint64_t peer, std::span<const uint8_t> bytes, bool /*reliable*/) override {
    std::lock_guard lock(mutex_);
    const auto it = peers_.find(peer);
    if (it == peers_.end()) return false;
    return SendLocked(it->second.address, 'M', bytes);
  }

  bool Poll(Event& out) override {
    std::lock_guard lock(mutex_);
    if (!joined_.empty()) {
      out = {Event::kPeerJoined, joined_.front()};
      joined_.pop_front();
      return true;
    }
    if (!left_.empty()) {
      out = {Event::kPeerLeft, left_.front()};
      left_.pop_front();
      return true;
    }
    KeepAlive();
    uint8_t buffer[kMaxDatagram + kHeader];
    for (;;) {
      sockaddr_in from{};
      socklen_t from_size = sizeof(from);
      const int n = int(recvfrom(socket_, reinterpret_cast<char*>(buffer), sizeof(buffer), 0,
                                 reinterpret_cast<sockaddr*>(&from), &from_size));
      if (n < int(kHeader)) {
        if (n < 0) return false;
        continue;
      }
      if (buffer[0] != 'E' || buffer[1] != 'J' || buffer[2] != kVersion) continue;
      uint64_t sender;
      std::memcpy(&sender, buffer + 4, 8);
      if (sender == self_) continue;
      const std::span<const uint8_t> body(buffer + kHeader, size_t(n) - kHeader);
      if (Handle(buffer[3], sender, from, body, out)) return true;
    }
  }

  void ShowInvite() override {}
  void ShowFriends() override {}

 private:
  struct Peer {
    sockaddr_in address{};
    Clock::time_point heard{}, sent{};
  };

  bool Open(uint16_t port) {
    if (socket_ != kNoSocket && bound_port_ == port) return true;
    const SocketHandle s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == kNoSocket) return false;
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(port);
    local.sin_addr.s_addr = htonl(LoopbackOnly() ? INADDR_LOOPBACK : INADDR_ANY);
    if (::bind(s, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
      CloseSocket(s);
      return false;
    }
    int broadcast = 1;  // Search with no host address asks the whole local network
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&broadcast), sizeof(broadcast));
#ifdef _WIN32
    u_long nonblocking = 1;
    ioctlsocket(s, FIONBIO, &nonblocking);
    // A port that answered "unreachable" must not make the next receive fail.
    BOOL report = FALSE;
    DWORD bytes = 0;
    WSAIoctl(s, _WSAIOW(IOC_VENDOR, 12), &report, sizeof(report), nullptr, 0, &bytes, nullptr, nullptr);
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
#endif
    if (socket_ != kNoSocket) CloseSocket(socket_);
    socket_ = s;
    bound_port_ = port;
    return true;
  }

  bool Resolve(sockaddr_in& out) const {
    std::string host = address_;
    uint16_t port = port_;
    const auto colon = host.rfind(':');
    if (colon != std::string::npos && host.find(':') == colon) {
      port = uint16_t(std::clamp(std::atoi(host.c_str() + colon + 1), 1, 65535));
      host.resize(colon);
    }
    while (!host.empty() && host.back() == ' ') host.pop_back();
    while (!host.empty() && host.front() == ' ') host.erase(host.begin());
    if (host.empty()) {  // no address: a broadcast finds hosts on this network
      out = {};
      out.sin_family = AF_INET;
      out.sin_port = htons(port);
      out.sin_addr.s_addr = htonl(LoopbackOnly() ? INADDR_LOOPBACK : INADDR_BROADCAST);
      return true;
    }
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* result = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || !result) {
      REXLOG_WARN("EWJ online: could not find the host \"{}\"", host);
      return false;
    }
    std::memcpy(&out, result->ai_addr, sizeof(out));
    out.sin_port = htons(port);
    freeaddrinfo(result);
    return true;
  }

  bool SendLocked(const sockaddr_in& to, char type, std::span<const uint8_t> body) {
    if (socket_ == kNoSocket || body.size() > kMaxDatagram) return false;
    uint8_t buffer[kMaxDatagram + kHeader];
    buffer[0] = 'E';
    buffer[1] = 'J';
    buffer[2] = kVersion;
    buffer[3] = uint8_t(type);
    std::memcpy(buffer + 4, &self_, 8);
    if (!body.empty()) std::memcpy(buffer + kHeader, body.data(), body.size());
    return sendto(socket_, reinterpret_cast<const char*>(buffer), int(kHeader + body.size()), 0,
                  reinterpret_cast<const sockaddr*>(&to), sizeof(to)) >= 0;
  }

  void KeepAlive() {
    const auto now = Clock::now();
    for (auto it = peers_.begin(); it != peers_.end();) {
      if (now - it->second.heard > kTimeout) {
        REXLOG_INFO("EWJ online: {} stopped answering", Text(it->second.address));
        left_.push_back(it->first);
        if (it->first == host_) host_ = 0;
        it = peers_.erase(it);
        continue;
      }
      if (now - it->second.sent > kKeepAlive) {
        SendLocked(it->second.address, 'K', {});
        it->second.sent = now;
      }
      ++it;
    }
  }

  bool Handle(uint8_t type, uint64_t sender, const sockaddr_in& from, std::span<const uint8_t> body, Event& out) {
    const auto known = peers_.find(sender);
    if (known != peers_.end()) {
      if (!SameAddress(known->second.address, from)) return false;  // another sender using the same id
      known->second.heard = Clock::now();
    }
    switch (type) {
      case 'Q':
        SendLocked(from, 'A', hosting_ ? std::span<const uint8_t>(advert_) : std::span<const uint8_t>());
        return false;
      case 'A':
        answers_[sender] = {from, std::vector<uint8_t>(body.begin(), body.end())};
        answered_.notify_all();
        return false;
      case 'H':
        if (!hosting_) {
          SendLocked(from, 'B', {});
          return false;
        }
        SendLocked(from, 'W', {});
        if (known != peers_.end()) return false;
        if (peers_.size() >= 3) {  // four players in all
          SendLocked(from, 'B', {});
          return false;
        }
        peers_[sender] = {from, Clock::now(), Clock::now()};
        REXLOG_INFO("EWJ online: {} joined", Text(from));
        out = {Event::kPeerJoined, sender};
        return true;
      case 'W':
        return false;
      case 'K':
        return false;
      case 'B':
        if (known == peers_.end()) return false;
        REXLOG_INFO("EWJ online: {} left", Text(from));
        peers_.erase(known);
        if (sender == host_) host_ = 0;
        out = {Event::kPeerLeft, sender};
        return true;
      case 'M':
        if (known == peers_.end()) return false;
        out = {Event::kMessage, sender, std::vector<uint8_t>(body.begin(), body.end())};
        return true;
      default:
        return false;
    }
  }

  const uint16_t port_;
  const std::string address_;
  uint64_t self_ = 0;
  std::mutex mutex_;
  std::condition_variable answered_;
  SocketHandle socket_ = kNoSocket;
  uint16_t bound_port_ = 0xFFFF;
  bool hosting_ = false;
  std::vector<uint8_t> advert_;
  uint64_t host_ = 0;  // the host of the session this player joined
  std::map<uint64_t, Peer> peers_;
  std::map<uint64_t, std::pair<sockaddr_in, std::vector<uint8_t>>> answers_;
  std::map<uint64_t, sockaddr_in> host_address_;
  std::deque<uint64_t> joined_, left_;
};

}  // namespace

std::unique_ptr<Link> MakeUdpLink(uint16_t port, const std::string& address) {
  return std::make_unique<UdpLink>(port, address);
}

}  // namespace ewj::net

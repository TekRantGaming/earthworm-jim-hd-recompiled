// Test aid (test builds only): EWJ_DEV_NETTRACE=1 logs the game's network, session and notification calls (the
// first 40 of each, then every 500th) with their first arguments and results, to map what online co-op needs.
// Generated list; the calls go on to the SDK unchanged.

#include <atomic>
#include <cstdint>
#include <cstdlib>

#include <rex/logging/logger.h>
#include <rex/ppc/context.h>
#include <rex/ppc/recompiled_code.h>

#include "imports.h"

#if EWJ_DEV_AIDS
namespace {
bool Tracing() {
  static const bool on = [] {
    const char* v = std::getenv("EWJ_DEV_NETTRACE");
    return v && *v == '1';
  }();
  return on;
}
void Trace(const char* name, std::atomic<uint32_t>& count, const PPCContext& in, uint64_t r3_out) {
  const uint32_t n = count.fetch_add(1);
  if (n >= 40 && n % 500) return;
  REXLOG_INFO("NET {} #{} ({:08X}, {:08X}, {:08X}, {:08X}, {:08X}, {:08X}) -> {:08X}", name, n, in.r3.u32, in.r4.u32,
              in.r5.u32, in.r6.u32, in.r7.u32, in.r8.u32, uint32_t(r3_out));
}
}  // namespace

#define EWJ_TRACE(name)                                              \
  REX_EXTERN(__imp__##name);                                         \
  namespace {                                                        \
  std::atomic<uint32_t> trace_count_##name{0};                       \
  PPCFunc* trace_inner_##name = nullptr;                             \
  void Trace_##name(PPCContext& ctx, uint8_t* base) {                \
    if (!Tracing()) return trace_inner_##name(ctx, base);            \
    const PPCContext in = ctx;                                       \
    trace_inner_##name(ctx, base);                                   \
    Trace(#name, trace_count_##name, in, ctx.r3.u64);                \
  }                                                                  \
  struct TraceReg_##name {                                           \
    TraceReg_##name() {                                              \
      ::ewj::WrapImport(__imp__##name, Trace_##name, &trace_inner_##name); \
    }                                                                \
  } trace_reg_##name;                                                \
  }

EWJ_TRACE(NetDll_WSACancelOverlappedIO);
EWJ_TRACE(NetDll_WSACleanup);
EWJ_TRACE(NetDll_WSACloseEvent);
EWJ_TRACE(NetDll_WSACreateEvent);
EWJ_TRACE(NetDll_WSAEventSelect);
EWJ_TRACE(NetDll_WSAGetLastError);
EWJ_TRACE(NetDll_WSAGetOverlappedResult);
EWJ_TRACE(NetDll_WSARecv);
EWJ_TRACE(NetDll_WSARecvFrom);
EWJ_TRACE(NetDll_WSAResetEvent);
EWJ_TRACE(NetDll_WSASend);
EWJ_TRACE(NetDll_WSASendTo);
EWJ_TRACE(NetDll_WSASetEvent);
EWJ_TRACE(NetDll_WSASetLastError);
EWJ_TRACE(NetDll_WSAStartup);
EWJ_TRACE(NetDll_WSAWaitForMultipleEvents);
EWJ_TRACE(NetDll_XNetCleanup);
EWJ_TRACE(NetDll_XNetConnect);
EWJ_TRACE(NetDll_XNetCreateKey);
EWJ_TRACE(NetDll_XNetDnsLookup);
EWJ_TRACE(NetDll_XNetGetBroadcastVersionStatus);
EWJ_TRACE(NetDll_XNetGetConnectStatus);
EWJ_TRACE(NetDll_XNetGetDebugXnAddr);
EWJ_TRACE(NetDll_XNetGetEthernetLinkStatus);
EWJ_TRACE(NetDll_XNetGetOpt);
EWJ_TRACE(NetDll_XNetGetTitleXnAddr);
EWJ_TRACE(NetDll_XNetInAddrToServer);
EWJ_TRACE(NetDll_XNetInAddrToString);
EWJ_TRACE(NetDll_XNetInAddrToXnAddr);
EWJ_TRACE(NetDll_XNetQosGetListenStats);
EWJ_TRACE(NetDll_XNetQosListen);
EWJ_TRACE(NetDll_XNetQosLookup);
EWJ_TRACE(NetDll_XNetQosRelease);
EWJ_TRACE(NetDll_XNetQosServiceLookup);
EWJ_TRACE(NetDll_XNetRandom);
EWJ_TRACE(NetDll_XNetRegisterKey);
EWJ_TRACE(NetDll_XNetServerToInAddr);
EWJ_TRACE(NetDll_XNetSetOpt);
EWJ_TRACE(NetDll_XNetStartup);
EWJ_TRACE(NetDll_XNetTsAddrToInAddr);
EWJ_TRACE(NetDll_XNetUnregisterInAddr);
EWJ_TRACE(NetDll_XNetUnregisterKey);
EWJ_TRACE(NetDll_XNetXnAddrToInAddr);
EWJ_TRACE(NetDll_XNetXnAddrToMachineId);
EWJ_TRACE(NetDll_XnpLogonGetStatus);
EWJ_TRACE(NetDll_accept);
EWJ_TRACE(NetDll_bind);
EWJ_TRACE(NetDll_closesocket);
EWJ_TRACE(NetDll_connect);
EWJ_TRACE(NetDll_getpeername);
EWJ_TRACE(NetDll_getsockname);
EWJ_TRACE(NetDll_getsockopt);
EWJ_TRACE(NetDll_inet_addr);
EWJ_TRACE(NetDll_ioctlsocket);
EWJ_TRACE(NetDll_listen);
EWJ_TRACE(NetDll_recv);
EWJ_TRACE(NetDll_recvfrom);
EWJ_TRACE(NetDll_select);
EWJ_TRACE(NetDll_send);
EWJ_TRACE(NetDll_sendto);
EWJ_TRACE(NetDll_setsockopt);
EWJ_TRACE(NetDll_shutdown);
EWJ_TRACE(NetDll_socket);
EWJ_TRACE(XMsgCancelIORequest);
EWJ_TRACE(XMsgInProcessCall);
EWJ_TRACE(XMsgStartIORequest);
EWJ_TRACE(XNotifyGetNext);
EWJ_TRACE(XamSessionCreateHandle);
EWJ_TRACE(XamSessionRefObjByHandle);
EWJ_TRACE(XamShowFriendsUI);
EWJ_TRACE(XamShowGameInviteUI);
EWJ_TRACE(XamShowPlayersUI);
EWJ_TRACE(XamVoiceClose);
EWJ_TRACE(XamVoiceCreate);
EWJ_TRACE(XamVoiceHeadsetPresent);
EWJ_TRACE(XamVoiceSubmitPacket);
#endif  // EWJ_DEV_AIDS

// blitz2 (Blitz: The League II) - LAN play through the game's own Xbox LIVE menus.
//
// The game only knows Xbox LIVE. This file stands in for the LIVE service on the
// local network, by replacing the runtime's versions of the exports the game uses:
//
//  * identity: the signed-in profile counts as signed in to LIVE with Gold
//    membership and every privilege (XamUserGetSigninState, XamUserCheckPrivilege,
//    XamUserGetMembershipTierFromXUID);
//  * address: XNetGetTitleXnAddr hands out this PC's LAN address as an online
//    XNADDR, and the XNet address calls translate XNADDR <-> IP directly, so the
//    game's own sockets (VDP, which the runtime carries as UDP) reach the other PC;
//  * sessions: the XSession calls the game's XAM library sends as XMsg requests to
//    app 0xFB (create B0010, delete B0011, join B0012, leave B0013, start B0014,
//    end B0015, search B0016 / B001C, modify B0018, arbitration B001A, search by
//    id B001B, write stats B0025, flush stats B0026) are answered here. A hosted
//    session is announced on the LAN (UDP broadcast, blitz.lan_discovery_port);
//    a search asks the LAN and returns what answers, with the host's contexts,
//    properties and QoS data, the way LIVE matchmaking would;
//  * QoS: XNetQosListen keeps the host's data for the announcement, and
//    XNetQosLookup answers at once with it (and the LAN round-trip time);
//  * in a match: the link always reports up, stats reads return zeroed rows,
//    the string check passes and nobody is muted, so a ranked match can start
//    and play through; the time base never repeats a value (see the end).
//
// Buffer layouts below come from the game's own XSession wrappers
// (sub_827EC940 create, sub_827ED118 search, sub_827ED1F8 search ex, ...).

#include "generated/default/blitz2_funcs.h"

#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>
#include <rex/kernel/heap.h>
#include <rex/kernel/object/kernel_thread.h>
#include <rex/path_settings.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <set>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>

#include "blitz_lan_records.h"
#include "blitz_lan_play.h"
#include "blitz_settings.h"

u64 LanXuid();

namespace {
namespace records = blitz::lan_records;
using Export = void (*)(PPCContext&, u8*);
using Clock = std::chrono::steady_clock;

Export FindOriginal(const char* name) {
  for (const char* dll : {"rexxam.dll", "rexkernel.dll"}) {
    if (HMODULE m = GetModuleHandleA(dll))
      if (auto p = GetProcAddress(m, name)) return reinterpret_cast<Export>(p);
  }
  return nullptr;
}

bool Enabled() { return blitz::Settings().lan_play.Get(); }

// ---- guest memory helpers -------------------------------------------------
u32 Load32(u8* base, u32 a) { return REX_LOAD_U32(a); }
u16 Load16(u8* base, u32 a) { return REX_LOAD_U16(a); }
u64 Load64(u8* base, u32 a) { return (u64(REX_LOAD_U32(a)) << 32) | REX_LOAD_U32(a + 4); }
void Store32(u8* base, u32 a, u32 v) { REX_STORE_U32(a, v); }
void Store16(u8* base, u32 a, u16 v) { REX_STORE_U16(a, v); }
void Store64(u8* base, u32 a, u64 v) { REX_STORE_U32(a, u32(v >> 32)); REX_STORE_U32(a + 4, u32(v)); }
void Read(u8* base, u32 a, void* out, size_t n) { std::memcpy(out, base + a, n); }
void Write(u8* base, u32 a, const void* in, size_t n) { std::memcpy(base + a, in, n); }

u32 GuestAlloc(u32 size) {
  auto* thread = rex::kernel::KernelThread::GetCallingThread();
  return thread ? thread->GetAddressSpace()->SystemHeapAlloc(size) : 0;
}
void GuestFree(u32 addr) {
  auto* thread = rex::kernel::KernelThread::GetCallingThread();
  if (thread && addr) thread->GetAddressSpace()->SystemHeapFree(addr);
}

// Runs one of the runtime's exports with the given arguments, keeping ctx.
u32 CallExport(PPCContext& ctx, u8* base, Export f, std::initializer_list<u64> args) {
  if (!f) return 0xFFFFFFFF;
  const PPCContext saved = ctx;
  u64* regs[] = {&ctx.r3.u64, &ctx.r4.u64, &ctx.r5.u64, &ctx.r6.u64, &ctx.r7.u64, &ctx.r8.u64};
  size_t i = 0;
  for (u64 a : args) *regs[i++] = a;
  f(ctx, base);
  const u32 r = ctx.r3.u32;
  ctx = saved;
  return r;
}

// ---- wire structures -------------------------------------------------------
constexpr size_t kXnAddr = 36;       // ina, inaOnline, wPortOnline, abEnet[6], abOnline[20]
constexpr size_t kSessionInfo = 60;  // XNKID, XNADDR, XNKEY
constexpr size_t kSearchResult = 92;
constexpr size_t kResultBudget = 1326;  // per result, as the game sizes its buffer
constexpr u32 kContextGameType = 0x0000800A;

struct Property {
  u32 id = 0;
  std::vector<u8> data;  // raw value: 4/8 bytes for numbers, bytes for strings and binary
};

struct Advert {
  u64 instance = 0;
  std::array<u8, kSessionInfo> info{};
  u32 flags = 0, maxPublic = 0, maxPrivate = 0, filledPublic = 0, filledPrivate = 0;
  bool started = false;
  std::vector<std::pair<u32, u32>> contexts;
  std::vector<Property> properties;
  std::vector<u8> qos;
  u32 bonus = 0;  // the host's bonus mode (blitz.lan_bonus_mode), 0 for none
  sockaddr_in from{};
  Clock::time_point seen{};
  u32 rttMs = 1;
};

struct Session {
  bool host = false;
  u32 flags = 0, maxPublic = 0, maxPrivate = 0, filledPublic = 0, filledPrivate = 0;
  bool started = false;
  std::array<u8, kSessionInfo> info{};
  std::vector<u64> members;  // XUIDs that joined, local and remote
  std::set<u64> privateMembers;  // those holding a private slot
  // Each player's overall leaderboard values before this session's first stats
  // write; the match result is how they moved by the end.
  std::map<u64, std::map<u32, records::Value>> baseline;
  records::PendingStats pending;
  u64 opponent = 0;
  bool finished = false, counted = false;
  u32 bonus = 0;  // bonus mode the match is played in: the host's choice
};

std::mutex g_mutex;
std::map<u32, Session> g_sessions;                    // by session object address
std::map<u32, u32> g_contexts;                        // the local user's contexts
std::map<u32, std::vector<u8>> g_properties;          // the local user's properties
std::map<u64, std::vector<u8>> g_qosData;             // by session id (XNKID as u64)
std::map<u32, std::array<u8, kXnAddr>> g_peerAddrs;   // ina (network order) -> XNADDR
// Where each other copy's packets really come from (instance -> ina): a PC on
// several networks (a VPN LAN, a second adapter) may give an address in its
// XNADDR that this PC can't reach, so game traffic goes where it answered from.
std::map<u64, u32> g_observed;
std::map<u64, Advert> g_heard;                        // by session id

u64 g_instance = 0;
constexpr u16 kGamePort = 1000;   // the game's VDP port
constexpr int kMaxCopies = 8;     // copies of the game on one PC

// Which copy of the game this is on this PC (0 for the first). Each copy keeps a
// named mutex; a later copy takes the next free number, and with it its own game
// port (1000 + n), discovery port and LIVE XUID, so two copies can play each other.
int CopyIndex() {
  static const int index = [] {
    for (int i = 0; i < kMaxCopies; ++i) {
      char name[64];
      std::snprintf(name, sizeof name, "Local\\BlitzLanCopy%d", i);
      HANDLE h = CreateMutexA(nullptr, FALSE, name);
      if (h && GetLastError() != ERROR_ALREADY_EXISTS) return i;  // keep it open
      if (h) CloseHandle(h);
    }
    return kMaxCopies - 1;
  }();
  return index;
}
u16 GamePort() { return u16(kGamePort + CopyIndex()); }

// True when another copy of the game runs on this PC (checked every 2 s).
bool OtherCopyRunning() {
  static std::atomic<u64> checkedAt{0};
  static std::atomic<bool> other{false};
  const u64 now = GetTickCount64();
  if (now - checkedAt.load() < 2000) return other.load();
  checkedAt.store(now);
  bool found = false;
  for (int i = 0; i < kMaxCopies && !found; ++i) {
    if (i == CopyIndex()) continue;
    char name[64];
    std::snprintf(name, sizeof name, "Local\\BlitzLanCopy%d", i);
    if (HANDLE h = OpenMutexA(SYNCHRONIZE, FALSE, name)) { found = true; CloseHandle(h); }
  }
  other.store(found);
  return found;
}

// Another copy on this PC has the same IP, so the game can't tell it apart by
// address. It sees such a copy as 10.254.<port>: game traffic to that address goes
// to 127.0.0.1:<port>, and traffic from this PC's other copies arrives from it.
bool IsVirtual(u32 inaNet) {
  const u8* b = reinterpret_cast<const u8*>(&inaNet);
  const int port = (b[2] << 8) | b[3];  // a real 10.254.x.x peer is left alone
  return b[0] == 10 && b[1] == 254 && port >= kGamePort && port < kGamePort + kMaxCopies && OtherCopyRunning();
}
u32 VirtualFor(u16 port) {
  const u8 b[4] = {10, 254, u8(port >> 8), u8(port)};
  u32 v; std::memcpy(&v, b, 4); return v;
}
u16 VirtualPort(u32 inaNet) {
  const u8* b = reinterpret_cast<const u8*>(&inaNet);
  return u16((b[2] << 8) | b[3]);
}
std::array<u8, kXnAddr> g_xnaddr{};
u32 g_ina = 0;  // network order
std::atomic<bool> g_started{false};
std::atomic<bool> g_stopping{false};
std::mutex g_startMutex;
std::atomic<bool> g_sendProfile{false}, g_applyName{false};  // done on their own threads
std::vector<std::thread> g_listeners;
constexpr size_t kMaxPeers = 64;  // a LAN: more is noise or a flood
SOCKET g_listen = INVALID_SOCKET, g_local = INVALID_SOCKET, g_query = INVALID_SOCKET;

u64 Random64() {
  static std::mt19937_64 rng{std::random_device{}() ^ u64(GetTickCount64()) ^ GetCurrentProcessId()};
  static std::mutex m;
  std::lock_guard lock(m);
  return rng();
}

u64 KidOf(const u8* info) { u64 v; std::memcpy(&v, info, 8); return v; }

std::string IpString(u32 inaNet) {
  char s[32];
  const u8* b = reinterpret_cast<const u8*>(&inaNet);
  std::snprintf(s, sizeof s, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
  return s;
}

// This PC's LAN address: blitz.lan_address, else the adapter Windows routes
// internet traffic through (not a VPN LAN such as Radmin, which also has a
// gateway), else the first up IPv4 adapter with a gateway, else any up IPv4
// adapter that isn't loopback.
u32 PickAddress() {
  const std::string want = blitz::Settings().lan_address.Get();
  if (!want.empty()) {
    in_addr a{};
    if (inet_pton(AF_INET, want.c_str(), &a) == 1) return a.s_addr;
  }
  DWORD best = 0;
  in_addr internet{};
  inet_pton(AF_INET, "8.8.8.8", &internet);
  const bool haveBest = GetBestInterface(internet.s_addr, &best) == NO_ERROR;
  ULONG size = 32 * 1024;
  std::vector<u8> buf(size);
  auto* list = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
  if (GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS, nullptr, list, &size) != NO_ERROR)
    return htonl(INADDR_LOOPBACK);
  if (haveBest)
    for (auto* a = list; a; a = a->Next) {
      if (a->IfIndex != best || a->OperStatus != IfOperStatusUp) continue;
      for (auto* u = a->FirstUnicastAddress; u; u = u->Next)
        if (u->Address.lpSockaddr->sa_family == AF_INET)
          return reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr)->sin_addr.s_addr;
    }
  u32 fallback = 0;
  for (auto* a = list; a; a = a->Next) {
    if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
    for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
      if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
      const u32 ip = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr)->sin_addr.s_addr;
      if (a->FirstGatewayAddress) return ip;
      if (!fallback) fallback = ip;
    }
  }
  return fallback ? fallback : htonl(INADDR_LOOPBACK);
}

// Every IPv4 address of this PC's adapters, loopback included.
std::vector<u32> OwnAddresses() {
  std::vector<u32> out{htonl(INADDR_LOOPBACK)};
  ULONG size = 32 * 1024;
  std::vector<u8> buf(size);
  auto* list = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
  if (GetAdaptersAddresses(AF_INET, 0, nullptr, list, &size) != NO_ERROR) return out;
  for (auto* a = list; a; a = a->Next)
    for (auto* u = a->FirstUnicastAddress; u; u = u->Next)
      if (u->Address.lpSockaddr->sa_family == AF_INET)
        out.push_back(reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr)->sin_addr.s_addr);
  return out;
}

// Directed broadcast addresses of every up IPv4 adapter, plus 255.255.255.255.
std::vector<u32> BroadcastAddresses() {
  std::vector<u32> out{INADDR_BROADCAST};
  ULONG size = 32 * 1024;
  std::vector<u8> buf(size);
  auto* list = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
  if (GetAdaptersAddresses(AF_INET, 0, nullptr, list, &size) != NO_ERROR) return out;
  for (auto* a = list; a; a = a->Next) {
    if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
    for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
      if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
      const u32 ip = ntohl(reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr)->sin_addr.s_addr);
      const u32 mask = u->OnLinkPrefixLength >= 32 ? 0xFFFFFFFFu
                                                   : ~(0xFFFFFFFFu >> u->OnLinkPrefixLength);
      const u32 bc = htonl(ip | ~mask);
      if (std::find(out.begin(), out.end(), bc) == out.end()) out.push_back(bc);
    }
  }
  return out;
}

std::vector<u32> PeerAddresses() {
  std::vector<u32> out;
  std::string s = blitz::Settings().lan_peers.Get();
  size_t p = 0;
  while (p <= s.size()) {
    size_t q = s.find_first_of(",; ", p);
    if (q == std::string::npos) q = s.size();
    std::string item = s.substr(p, q - p);
    in_addr a{};
    if (!item.empty() && inet_pton(AF_INET, item.c_str(), &a) == 1) out.push_back(a.s_addr);
    p = q + 1;
  }
  return out;
}

// The other copies' own discovery ports on this PC.
std::vector<sockaddr_in> LocalCopies() {
  std::vector<sockaddr_in> out;
  const int port = blitz::Settings().lan_discovery_port.Get();
  for (int i = 0; i < kMaxCopies; ++i) {
    if (i == CopyIndex()) continue;
    sockaddr_in to{}; to.sin_family = AF_INET; to.sin_port = htons(u16(port + 1 + i));
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    out.push_back(to);
  }
  return out;
}

// ---- discovery packets -----------------------------------------------------
// Little-endian, our own format. "BLZQ": a query. "BLZA": one advertised session.
// "BLZP": a player's profile {xuid, gamertag}, so the LAN knows who it played.
constexpr u32 kMagicBonus = 0x31534E42;  // "BNS1": the advert's bonus mode
constexpr u32 kBonusModes = 7;          // none + the game's six
constexpr u32 kMagicQuery = 0x515A4C42, kMagicAdvert = 0x415A4C42, kMagicProfile = 0x505A4C42, kVersion = 1;

std::mutex g_nameMutex;
std::string g_profileName;  // this PC's player's profile gamertag, once read

std::atomic<u8*> g_guestBase{nullptr};  // guest memory, for writes from the menu

// The game's online layer keeps each signed-in player's gamertag in a table it
// fills on sign-in notifications (sub_826B6900: object 0x82EFACA0, names at +80,
// 16 bytes each, signed-in mask at +4); its Xbox LIVE screens and the match
// lobby read them from there.
constexpr u32 kOnlineUsers = 0x82EFACA0, kOnlineNames = kOnlineUsers + 80;

// The name this PC's player goes by: blitz.lan_name, else the profile's.
std::string LocalName() {
  std::string name = blitz::Settings().lan_name.Get();
  if (!name.empty()) return name.substr(0, 15);
  std::lock_guard lock(g_nameMutex);
  return g_profileName;
}


struct Writer {
  std::vector<u8> b;
  void u32_(u32 v) { b.insert(b.end(), reinterpret_cast<u8*>(&v), reinterpret_cast<u8*>(&v) + 4); }
  void u64_(u64 v) { b.insert(b.end(), reinterpret_cast<u8*>(&v), reinterpret_cast<u8*>(&v) + 8); }
  void bytes(const void* p, size_t n) { b.insert(b.end(), (const u8*)p, (const u8*)p + n); }
};
struct Reader {
  const u8* p; size_t n; bool ok = true;
  bool take(void* out, size_t k) {
    if (!ok || k > n) { ok = false; return false; }
    std::memcpy(out, p, k); p += k; n -= k; return true;
  }
  u32 u32_() { u32 v = 0; take(&v, 4); return v; }
  u64 u64_() { u64 v = 0; take(&v, 8); return v; }
};

std::vector<u8> EncodeAdvert(const Session& s) {
  Writer w;
  w.u32_(kMagicAdvert); w.u32_(kVersion); w.u64_(g_instance);
  w.bytes(s.info.data(), s.info.size());
  w.u32_(s.flags); w.u32_(s.maxPublic); w.u32_(s.maxPrivate);
  w.u32_(s.filledPublic); w.u32_(s.filledPrivate); w.u32_(s.started ? 1 : 0);
  w.u32_(u32(g_contexts.size()));
  for (auto& [id, v] : g_contexts) { w.u32_(id); w.u32_(v); }
  w.u32_(u32(g_properties.size()));
  for (auto& [id, v] : g_properties) { w.u32_(id); w.u32_(u32(v.size())); w.bytes(v.data(), v.size()); }
  auto q = g_qosData.find(KidOf(s.info.data()));
  const size_t qn = q == g_qosData.end() ? 0 : q->second.size();
  w.u32_(u32(qn));
  if (qn) w.bytes(q->second.data(), qn);
  // Added after the first release: builds before it stop reading at the QoS data.
  w.u32_(kMagicBonus); w.u32_(s.bonus);
  return w.b;
}

std::optional<Advert> DecodeAdvert(const u8* p, size_t n) {
  Reader r{p, n};
  if (r.u32_() != kMagicAdvert || r.u32_() != kVersion) return std::nullopt;
  Advert a;
  a.instance = r.u64_();
  r.take(a.info.data(), a.info.size());
  a.flags = r.u32_(); a.maxPublic = r.u32_(); a.maxPrivate = r.u32_();
  a.filledPublic = r.u32_(); a.filledPrivate = r.u32_(); a.started = r.u32_() != 0;
  u32 nc = r.u32_();
  if (nc > 64) return std::nullopt;
  for (u32 i = 0; i < nc && r.ok; ++i) { u32 id = r.u32_(); u32 v = r.u32_(); a.contexts.push_back({id, v}); }
  u32 np = r.u32_();
  if (np > 64) return std::nullopt;
  for (u32 i = 0; i < np && r.ok; ++i) {
    Property pr; pr.id = r.u32_();
    u32 len = r.u32_();
    if (len > 1024) return std::nullopt;
    pr.data.resize(len); r.take(pr.data.data(), len);
    a.properties.push_back(std::move(pr));
  }
  u32 qn = r.u32_();
  if (qn > 2048) return std::nullopt;
  a.qos.resize(qn); r.take(a.qos.data(), qn);
  if (!r.ok) return std::nullopt;
  if (r.n >= 8 && r.u32_() == kMagicBonus) a.bonus = std::min<u32>(r.u32_(), kBonusModes - 1);
  return a;
}

std::vector<u32> g_own;  // this PC's addresses, set before the network threads start

// Remembers where another copy's packet came from (not for copies on this PC,
// which the 10.254 stand-ins handle).
void NoteFrom(u64 who, const sockaddr_in& from) {
  const u32 ina = from.sin_addr.s_addr;
  if (!who || !ina || std::find(g_own.begin(), g_own.end(), ina) != g_own.end()) return;
  std::lock_guard lock(g_mutex);
  if (g_observed.size() >= kMaxPeers && !g_observed.count(who)) g_observed.erase(g_observed.begin());
  auto [it, added] = g_observed.try_emplace(who, ina);
  if (!added && it->second == ina) return;
  it->second = ina;
  REXLOG_INFO("blitz lan: player {:016x} reached at {}", who, IpString(ina));
}

// Lightweight control messages use the discovery socket, never the game's
// input stream. Older builds ignore these messages. Keep the previous pairing
// for a short time after the game destroys its native session.
constexpr u32 kProbe = 0x32504C42, kReply = 0x32524C42;
struct Peer {
  u64 instance = 0;
  sockaddr_in address{};
};
std::map<u64, Peer> g_profiles;
struct Pairing {
  u64 opponent = 0, kid = 0;
  bool host = false, playing = false;
  u64 expires = 0, requested = 0, incoming = 0;
  u64 lastProbe = 0, lastReply = 0;
  int ms = -1;
  bool Ready(u64 now) const {
    return requested > now && incoming > now && expires > now;
  }
} g_pair;
std::atomic<int> g_ping{-2};

void PairLocked(const Session& s, u64 opponent) {
  const auto kid = KidOf(s.info.data());
  if (g_pair.kid == kid && g_pair.opponent == opponent) return;
  g_pair = {};
  g_pair.opponent = opponent;
  g_pair.kid = kid;
  g_pair.host = s.host;
  g_pair.playing = true;
  g_ping = -1;
}
void EndPairLocked(const Session& s) {
  if (!g_pair.playing || g_pair.kid != KidOf(s.info.data())) return;
  g_pair.playing = false;
  g_pair.expires = GetTickCount64() + 180000;
  g_ping = -2;
}

void SendControl(SOCKET sock, const sockaddr_in& to, u32 kind, u64 token, u64 kid, bool invite) {
  Writer w;
  w.u32_(kind); w.u32_(kVersion); w.u64_(g_instance);
  w.u64_(kid); w.u64_(token); w.u32_(invite ? 1 : 0);
  sendto(sock, reinterpret_cast<const char*>(w.b.data()), int(w.b.size()), 0,
         reinterpret_cast<const sockaddr*>(&to), sizeof to);
}
u64 ProbeTime() {
  return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch()).count();
}
void OnControl(SOCKET sock, const sockaddr_in& from, u64 who, u32 kind, Reader& r) {
  const auto kid = r.u64_(), token = r.u64_();
  const bool invite = r.u32_() == 1;
  if (!r.ok || r.n) return;
  std::lock_guard lock(g_mutex);
  const auto now = GetTickCount64();
  auto it = g_profiles.find(g_pair.opponent);
  if (!kid || kid != g_pair.kid || it == g_profiles.end() || it->second.instance != who ||
      from.sin_addr.s_addr != it->second.address.sin_addr.s_addr ||
      (!g_pair.playing && g_pair.expires <= now)) return;
  if (kind == kReply) {
    const auto elapsed = ProbeTime() - token;
    if (!token || token != g_pair.lastProbe || elapsed > 3000000) return;
    g_pair.ms = int(std::max<u64>(1, (elapsed + 500) / 1000));
    g_pair.lastReply = now;
    if (g_pair.playing) g_ping = g_pair.ms;
  } else {
    SendControl(sock, from, kReply, token, kid, g_pair.requested > now);
  }
  g_pair.incoming = invite ? now + 8000 : 0;
}

void SendAdverts(SOCKET s, const sockaddr_in& to, u64 who = 0) {
  std::vector<std::vector<u8>> packets;
  {
    std::lock_guard lock(g_mutex);
    if (g_pair.Ready(GetTickCount64()) && g_pair.host) {
      auto target = g_profiles.find(g_pair.opponent);
      if (target == g_profiles.end() || target->second.instance != who) return;
    }
    for (auto& [obj, sess] : g_sessions)
      if (sess.host && !sess.started) packets.push_back(EncodeAdvert(sess));
  }
  for (auto& p : packets)
    sendto(s, reinterpret_cast<const char*>(p.data()), int(p.size()), 0,
           reinterpret_cast<const sockaddr*>(&to), sizeof to);
}

// Answers queries on the discovery port (shared with other copies on this PC), and
// on this copy's own port (discovery port + 1 + copy) that the copies here query.
void ListenLoop(SOCKET sock) {
  std::vector<u8> buf(4096);
  const DWORD wake = 100;  // to notice Shutdown
  setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&wake), sizeof wake);
  while (!g_stopping.load()) {
    sockaddr_in from{}; int fl = sizeof from;
    const int n = recvfrom(sock, reinterpret_cast<char*>(buf.data()), int(buf.size()), 0,
                           reinterpret_cast<sockaddr*>(&from), &fl);
    if (g_stopping.load()) return;
    if (n < 0) { if (WSAGetLastError() == WSAENOTSOCK) return; Sleep(10); continue; }
    if (n >= 16) {
      Reader r{buf.data(), size_t(n)};
      const u32 magic = r.u32_();
      if (r.u32_() != kVersion) continue;
      const u64 who = r.u64_();
      if (who == g_instance) continue;
      if (magic == kProbe || magic == kReply) {
        OnControl(sock, from, who, magic, r);
        continue;
      }
      NoteFrom(who, from);
      if (magic == kMagicQuery) SendAdverts(sock, from, who);
      if (magic == kMagicProfile) {
        const u64 xuid = r.u64_();
        const u32 len = r.u32_();
        std::string name(std::min<u32>(len, 31), '\0');
        if (r.ok && xuid && len <= 31 && r.take(name.data(), name.size())) {
          auto addr = from;
          // Profiles originate from an ephemeral socket. Use the listener for probes.
          const u32 copy = r.n >= 4 ? r.u32_() : 0;
          const bool local = from.sin_addr.s_addr == htonl(INADDR_LOOPBACK) ||
                             std::find(g_own.begin(), g_own.end(), from.sin_addr.s_addr) != g_own.end();
          if (local) addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
          addr.sin_port = htons(u16(blitz::Settings().lan_discovery_port.Get() +
                                    (local && copy < kMaxCopies ? 1 + copy : 0)));
          {
            std::lock_guard lock(g_mutex);
            if (g_profiles.size() >= kMaxPeers && !g_profiles.count(xuid)) {
              auto old = g_profiles.begin();
              if (old->first == g_pair.opponent) ++old;
              g_profiles.erase(old);
            }
            g_profiles[xuid] = Peer{who, addr};
          }
          records::SetName(xuid, name);
        }
      }
    }
  }
}

bool StartNetwork() {
  if (g_started.load()) return true;
  std::lock_guard lock(g_startMutex);
  if (g_started.load()) return true;
  if (g_stopping.load()) return false;
  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);
  g_instance = Random64();
  LanXuid();  // picks this copy's records file before the listeners can write one
  g_ina = PickAddress();
  g_own = OwnAddresses();
  // XNADDR: ina and inaOnline are this PC's LAN address; abEnet and abOnline carry
  // this copy's instance id so two copies on one PC still differ.
  g_xnaddr.fill(0);
  std::memcpy(&g_xnaddr[0], &g_ina, 4);
  std::memcpy(&g_xnaddr[4], &g_ina, 4);
  g_xnaddr[8] = u8(GamePort() >> 8); g_xnaddr[9] = u8(GamePort());  // 1000 + copy
  g_xnaddr[10] = 0x00; g_xnaddr[11] = 0x1D;  // abEnet: 00 1D + 4 instance bytes
  std::memcpy(&g_xnaddr[12], &g_instance, 4);
  std::memcpy(&g_xnaddr[16], &g_instance, 8);
  const int port = blitz::Settings().lan_discovery_port.Get();
  g_listen = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  BOOL on = TRUE;
  setsockopt(g_listen, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&on), sizeof on);
  setsockopt(g_listen, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof on);
  sockaddr_in any{}; any.sin_family = AF_INET; any.sin_port = htons(u16(port));
  if (bind(g_listen, reinterpret_cast<sockaddr*>(&any), sizeof any) != 0)
    REXLOG_WARN("blitz lan: discovery port {} unavailable ({}); games here can't be found",
                port, WSAGetLastError());
  g_query = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  setsockopt(g_query, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof on);
  sockaddr_in eph{}; eph.sin_family = AF_INET;
  bind(g_query, reinterpret_cast<sockaddr*>(&eph), sizeof eph);
  DWORD timeout = 100;
  setsockopt(g_query, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof timeout);
  g_local = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  sockaddr_in own{}; own.sin_family = AF_INET; own.sin_port = htons(u16(port + 1 + CopyIndex()));
  own.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(g_local, reinterpret_cast<sockaddr*>(&own), sizeof own) != 0)
    REXLOG_WARN("blitz lan: local discovery port {} unavailable ({})", port + 1 + CopyIndex(), WSAGetLastError());
  g_listeners.emplace_back(ListenLoop, g_listen);
  g_listeners.emplace_back(ListenLoop, g_local);
  g_started.store(true);
  REXLOG_INFO("blitz lan: LAN play ready, this PC is {} (discovery port {}), copy {} on this PC, game port {}",
              IpString(g_ina), port, CopyIndex() + 1, GamePort());
  return true;
}

// The address the game uses for a peer's XNADDR: its IP, or for another copy on
// this PC the 10.254.<port> stand-in. Call with g_mutex held.
u32 GameInaLocked(const std::array<u8, kXnAddr>& xna) {
  u32 ina; std::memcpy(&ina, xna.data(), 4);
  u64 who; std::memcpy(&who, xna.data() + 16, 8);
  if (auto it = g_observed.find(who); who && it != g_observed.end()) ina = it->second;
  const u16 port = u16((xna[8] << 8) | xna[9]);
  if ((ina == g_ina || ina == htonl(INADDR_LOOPBACK)) && port && port != GamePort()) return VirtualFor(port);
  return ina;
}

// Asks the LAN for hosted sessions and collects answers for `wait`.
std::vector<Advert> Discover(std::chrono::milliseconds wait) {
  static std::mutex one;
  std::lock_guard search(one);
  StartNetwork();
  Writer w; w.u32_(kMagicQuery); w.u32_(kVersion); w.u64_(g_instance);
  const u16 port = htons(u16(blitz::Settings().lan_discovery_port.Get()));
  std::vector<u32> targets = BroadcastAddresses();
  for (u32 p : PeerAddresses()) targets.push_back(p);
  std::vector<sockaddr_in> dests = LocalCopies();  // other copies on this PC
  for (u32 t : targets) {
    sockaddr_in to{}; to.sin_family = AF_INET; to.sin_port = port; to.sin_addr.s_addr = t;
    dests.push_back(to);
  }
  {
    std::lock_guard lock(g_mutex);
    if (g_pair.Ready(GetTickCount64())) {
      // Contact the previous host directly, even on VPNs that drop broadcasts.
      if (g_pair.host) return {};
      const auto peer = g_profiles.find(g_pair.opponent);
      if (peer == g_profiles.end()) return {};
      dests.assign(1, peer->second.address);
    }
  }
  const auto t0 = Clock::now();
  for (auto& to : dests)
    sendto(g_query, reinterpret_cast<const char*>(w.b.data()), int(w.b.size()), 0,
           reinterpret_cast<const sockaddr*>(&to), sizeof to);
  std::map<u64, Advert> found;
  std::vector<u8> buf(4096);
  while (Clock::now() - t0 < wait) {
    sockaddr_in from{}; int fl = sizeof from;
    const int n = recvfrom(g_query, reinterpret_cast<char*>(buf.data()), int(buf.size()), 0,
                           reinterpret_cast<sockaddr*>(&from), &fl);
    if (n <= 0) continue;
    auto a = DecodeAdvert(buf.data(), size_t(n));
    if (!a || a->instance == g_instance) continue;
    NoteFrom(a->instance, from);
    a->from = from;
    a->seen = Clock::now();
    a->rttMs = std::max<u32>(1, u32(std::chrono::duration_cast<std::chrono::milliseconds>(a->seen - t0).count()));
    if (found.size() < kMaxPeers) found[KidOf(a->info.data())] = std::move(*a);
  }
  std::vector<Advert> out;
  std::lock_guard lock(g_mutex);
  if (g_heard.size() > 4 * kMaxPeers) g_heard.clear();
  if (g_peerAddrs.size() > 4 * kMaxPeers) g_peerAddrs.clear();
  for (auto& [kid, a] : found) {
    // The host's XNADDR says where to send game traffic; remember it for
    // XNetInAddrToXnAddr when its packets arrive.
    std::array<u8, kXnAddr> xna{};
    std::memcpy(xna.data(), a.info.data() + 8, kXnAddr);
    g_peerAddrs[GameInaLocked(xna)] = xna;
    g_heard[kid] = a;
    out.push_back(a);
  }
  return out;
}

void Announce() {
  // A new or changed hosted session: tell whoever is searching right now.
  if (!g_started.load()) return;
  const u16 port = htons(u16(blitz::Settings().lan_discovery_port.Get()));
  std::vector<u32> targets = BroadcastAddresses();
  for (u32 p : PeerAddresses()) targets.push_back(p);
  for (u32 t : targets) {
    sockaddr_in to{}; to.sin_family = AF_INET; to.sin_port = port; to.sin_addr.s_addr = t;
    SendAdverts(g_query, to);
  }
  for (auto& to : LocalCopies()) SendAdverts(g_query, to);
}

// Puts this PC's player's name in the game's table of signed-in names.
void RefreshCachedName(u8* base) {
  const std::string name = LocalName();
  if (!base || name.empty() || !(Load32(base, kOnlineUsers + 4) & 1)) return;
  char slot[16] = {};
  std::memcpy(slot, name.data(), std::min<size_t>(name.size(), 15));
  Write(base, kOnlineNames, slot, sizeof slot);
}

// Tells the LAN who plays on this PC: sent on session create, join and stats write.
void SendProfile() {
  if (!g_started.load()) return;
  const std::string name = LocalName();
  if (name.empty()) return;
  records::SetName(LanXuid(), name);
  Writer w;
  w.u32_(kMagicProfile); w.u32_(kVersion); w.u64_(g_instance);
  w.u64_(LanXuid()); w.u32_(u32(name.size())); w.bytes(name.data(), name.size());
  w.u32_(CopyIndex());
  const u16 port = htons(u16(blitz::Settings().lan_discovery_port.Get()));
  std::vector<u32> targets = BroadcastAddresses();
  for (u32 p : PeerAddresses()) targets.push_back(p);
  std::vector<sockaddr_in> dests = LocalCopies();
  for (u32 t : targets) {
    sockaddr_in to{}; to.sin_family = AF_INET; to.sin_port = port; to.sin_addr.s_addr = t;
    dests.push_back(to);
  }
  {  // players already heard from, for networks that drop broadcasts (lan_peers on one side)
    std::lock_guard lock(g_mutex);
    for (const auto& [who, ina] : g_observed) {
      sockaddr_in to{}; to.sin_family = AF_INET; to.sin_port = port; to.sin_addr.s_addr = ina;
      dests.push_back(to);
    }
  }
  for (auto& to : dests)
    sendto(g_query, reinterpret_cast<const char*>(w.b.data()), int(w.b.size()), 0,
           reinterpret_cast<const sockaddr*>(&to), sizeof to);
}

// ---- leaderboard rows ------------------------------------------------------
// XUSER_STATS_READ_RESULTS {n views, views*}; XUSER_STATS_VIEW {id, total rows,
// n rows, rows*}; XUSER_STATS_ROW {xuid, rank, pad, i64 rating, gamertag[16],
// n columns, columns*}; XUSER_STATS_COLUMN {u16 id, pad, XUSER_DATA}, the data
// being {type, pad, value} with a string as {cb, wchar*} (big-endian UTF-16).
// A spec is XUSER_STATS_SPEC {view, n columns, u16 ids[64]}, 136 bytes.
constexpr u16 kColumnRank = 65535, kColumnGamertag = 65533;
constexpr u32 kSpecSize = 136, kRowSize = 48, kColumnSize = 24, kNameBytes = 36;

std::string DisplayName(u64 xuid) {
  std::string n = records::Name(xuid);
  if (n.empty()) {
    char t[24];
    std::snprintf(t, sizeof t, "Player %04X", unsigned(xuid & 0xFFFF));
    n = t;
  }
  return n.substr(0, 15);
}

// Specs are read through a host pointer (big-endian, as in guest memory).
u32 SpecU32(const u8* p) { return (u32(p[0]) << 24) | (u32(p[1]) << 16) | (u32(p[2]) << 8) | p[3]; }
u16 SpecU16(const u8* p) { return u16((p[0] << 8) | p[1]); }
u32 SpecColumns(const u8* spec) { return std::min<u32>(SpecU32(spec + 4), 64); }
u16 SpecColumn(const u8* spec, u32 c) { return SpecU16(spec + 8 + 2 * c); }

u32 RowBytes(const u8* spec) {
  const u32 n = SpecColumns(spec);
  u32 size = kRowSize + kColumnSize * n;
  for (u32 c = 0; c < n; ++c)
    if (SpecColumn(spec, c) == kColumnGamertag) size += kNameBytes;
  return size;
}

// Writes one row for `xuid` at `row` (kRowSize bytes), its columns and strings at
// `tail`; returns the new tail.
u32 WriteRow(u8* base, u32 row, u32 tail, const u8* spec, u64 xuid, u32 rank) {
  const u32 view = SpecU32(spec), n = SpecColumns(spec);
  const std::string name = DisplayName(xuid);
  std::memset(base + row, 0, kRowSize);
  Store64(base, row, xuid);
  Store32(base, row + 8, rank);
  Store64(base, row + 16, u64(records::Rating(xuid, view)));
  std::memcpy(base + row + 24, name.data(), name.size());
  Store32(base, row + 40, n);
  Store32(base, row + 44, n ? tail : 0);
  const u32 cols = tail;
  tail += kColumnSize * n;
  for (u32 c = 0; c < n; ++c) {
    const u32 col = cols + kColumnSize * c;
    const u16 id = SpecColumn(spec, c);
    std::memset(base + col, 0, kColumnSize);
    Store16(base, col, id);
    if (id == kColumnRank) {
      REX_STORE_U8(col + 8, 1);
      Store32(base, col + 16, rank);
    } else if (id == kColumnGamertag) {
      REX_STORE_U8(col + 8, 4);
      std::memset(base + tail, 0, kNameBytes);
      for (size_t i = 0; i < name.size(); ++i) Store16(base, tail + 2 * u32(i), u8(name[i]));
      Store32(base, col + 16, u32(name.size() + 1) * 2);
      Store32(base, col + 20, tail);
      tail += kNameBytes;
    } else {
      const u32 prop = records::ColumnProperty(id);
      const auto v = prop ? records::Read(xuid, view, prop) : std::nullopt;
      const u8 type = v ? v->type : prop ? u8(prop >> 28) : 2;
      REX_STORE_U8(col + 8, type);
      const u64 bits = v ? v->bits : 0;
      if (type == 1 || type == 5) Store32(base, col + 16, u32(bits));
      else Store64(base, col + 16, bits);
    }
  }
  return tail;
}

// Fills XUSER_STATS_READ_RESULTS at `out` for each spec with the given players.
// `pick(view)` gives the rows of a view as {xuid, rank} and its total row count.
template <typename Pick>
u32 WriteStatsResults(u8* base, u32 out, u32 cb, const u8* specs, u32 ns, Pick pick) {
  struct ViewRows { std::vector<std::pair<u64, u32>> rows; u32 total = 0; };
  std::vector<ViewRows> all(ns);
  u32 need = 8 + 16 * ns;
  for (u32 v = 0; v < ns; ++v) {
    const u8* spec = specs + kSpecSize * v;
    all[v].total = pick(SpecU32(spec), all[v].rows);
    need += u32(all[v].rows.size()) * RowBytes(spec);
  }
  if (!out || cb < need) return 122;
  std::memset(base + out, 0, need);
  Store32(base, out, ns);
  Store32(base, out + 4, ns ? out + 8 : 0);
  u32 tail = out + 8 + 16 * ns;
  for (u32 v = 0; v < ns; ++v) {
    const u8* spec = specs + kSpecSize * v;
    const u32 view = out + 8 + 16 * v;
    const u32 nrows = u32(all[v].rows.size());
    Store32(base, view, SpecU32(spec));
    Store32(base, view + 4, all[v].total);
    Store32(base, view + 8, nrows);
    Store32(base, view + 12, nrows ? tail : 0);
    const u32 rows = tail;
    tail += kRowSize * nrows;
    for (u32 i = 0; i < nrows; ++i)
      tail = WriteRow(base, rows + kRowSize * i, tail, spec, all[v].rows[i].first, all[v].rows[i].second);
  }
  return 0;
}

// The end of a ranked match: this PC's player's result against each opponent,
// from how their overall wins, losses and games moved. Call with g_mutex held.
void FinishMatchLocked(Session& s) {
  if (s.counted) return;
  EndPairLocked(s);
  if (!s.finished || !s.opponent) {
    if (!s.pending.empty()) REXLOG_INFO("blitz lan: incomplete game, provisional stats discarded");
    return;
  }
  const u64 me = LanXuid();
  auto before = s.baseline.find(me);
  if (before == s.baseline.end()) return;  // no stats written: not a ranked match
  const auto& after = s.pending[me][records::kViewOverall];
  if (!after.count(records::kPropGames) || !after.count(records::kPropWins) ||
      !after.count(records::kPropLosses) || !after.count(records::kPropScored) ||
      !after.count(records::kPropScoredOn)) return;
  auto get = [](const std::map<u32, records::Value>& m, u32 prop) -> int64_t {
    auto it = m.find(prop);
    return it == m.end() ? 0 : it->second.AsInt();
  };
  auto delta = [&](u32 prop) { return get(after, prop) - get(before->second, prop); };
  const int64_t wins = delta(records::kPropWins), losses = delta(records::kPropLosses);
  const int64_t games = delta(records::kPropGames);
  if (games != 1 || wins < 0 || losses < 0 || wins + losses > 1) return;
  const int result = wins > 0 ? 1 : losses > 0 ? -1 : 0;
  const int64_t pf = delta(records::kPropScored), pa = delta(records::kPropScoredOn);
  if (pf < 0 || pa < 0 || (result > 0 && pf <= pa) || (result < 0 && pf >= pa) ||
      (result == 0 && pf != pa)) return;
  s.counted = true;
  records::CommitMatch(me, {s.opponent, 0, pf, pa, result, s.bonus}, s.pending);
  REXLOG_INFO("blitz lan: final score {}-{} against {}", pf, pa, DisplayName(s.opponent));
}

// ---- XSession handling -----------------------------------------------------
u32 SessionObject(u8* base, u32 buffer) { return Load32(base, buffer); }

bool Matches(const Advert& a, const std::vector<std::pair<u32, u32>>& want) {
  if (a.filledPublic >= a.maxPublic && a.maxPublic) return false;
  for (auto& [id, v] : want) {
    if (id != kContextGameType) continue;
    for (auto& [hid, hv] : a.contexts)
      if (hid == id && hv != v) return false;
  }
  return true;
}

// Writes search results the way XSessionSearch returns them: header, result array,
// then each result's contexts and properties.
u32 WriteResults(u8* base, u32 out, u32 cb, const std::vector<Advert>& list, u32 maxResults) {
  if (cb < 8) return 122;
  const u32 n = std::min<u32>({u32(list.size()), maxResults, u32((cb - 8) / kSearchResult)});
  u32 count = 0;
  u32 results = out + 8;
  u32 tail = results + n * kSearchResult;
  const u32 end = out + cb;
  for (u32 i = 0; i < n; ++i) {
    const Advert& a = list[i];
    const u32 need = u32(a.contexts.size()) * 8 + u32(a.properties.size()) * 24 + 1024;
    if (tail + std::min<u32>(need, kResultBudget) > end && tail + 8 > end) break;
    const u32 r = results + count * kSearchResult;
    Write(base, r, a.info.data(), kSessionInfo);
    Store32(base, r + 60, a.maxPublic > a.filledPublic ? a.maxPublic - a.filledPublic : 0);
    Store32(base, r + 64, a.maxPrivate > a.filledPrivate ? a.maxPrivate - a.filledPrivate : 0);
    Store32(base, r + 68, a.filledPublic);
    Store32(base, r + 72, a.filledPrivate);
    // contexts
    u32 ctxs = 0;
    if (!a.contexts.empty() && tail + a.contexts.size() * 8 <= end) {
      ctxs = tail;
      for (auto& [id, v] : a.contexts) { Store32(base, tail, id); Store32(base, tail + 4, v); tail += 8; }
    }
    // properties: XUSER_PROPERTY {id, pad, XUSER_DATA{type, pad[7], union 8}}
    u32 props = 0, nprops = 0;
    if (!a.properties.empty() && tail + a.properties.size() * 24 <= end) {
      props = tail;
      u32 data = tail + u32(a.properties.size()) * 24;
      for (auto& p : a.properties) {
        const u32 e = props + nprops * 24;
        std::memset(base + e, 0, 24);
        const u8 type = u8((p.id >> 28) & 0xF);
        Store32(base, e, p.id);
        REX_STORE_U8(e + 8, type);
        if (type == 4 || type == 6) {  // unicode / binary: cbData + pointer
          const u32 len = u32(p.data.size());
          if (data + ((len + 3) & ~3u) > end) continue;
          Write(base, data, p.data.data(), len);
          Store32(base, e + 16, len);
          Store32(base, e + 20, data);
          data += (len + 3) & ~3u;
        } else {
          Write(base, e + 16, p.data.data(), std::min<size_t>(p.data.size(), 8));
        }
        ++nprops;
      }
      tail = data;
    }
    Store32(base, r + 76, nprops);
    Store32(base, r + 80, ctxs ? u32(a.contexts.size()) : 0);
    Store32(base, r + 84, props);
    Store32(base, r + 88, ctxs);
    ++count;
  }
  Store32(base, out, count);
  Store32(base, out + 4, count ? results : 0);
  return 0;
}

// ---- bonus modes -----------------------------------------------------------
// The game's bonus modes are switches in its table of game codes (0x82868A60,
// 36 bytes each, a variable object at +0 whose value is at +12), set through
// sub_8222D1F0(code, value) and read with sub_8222D1C8 or straight from the
// table. Its Bonus Modes menu (sub_823FB4E0) clears codes 160 162 165 168 171
// 172 173 174, then sets: Butterfingaz 160; Make It, Take It 172 (named
// "Domination"); Lucky 7's 162; Pain 171; Bone Crushers 168 + 174 (No
// Helmets); Prison Ball 173 + 174 + 165 (All or Nothing) and code 109, the
// stadium, to 27 (the prison). A LAN session plays the host's mode on both PCs:
// the codes are set while the session exists and put back when it ends.
constexpr u32 kCodeTable = 0x82868A60, kStadiumCode = 109, kPrisonStadium = 27;
constexpr u32 kBonusCodes[] = {160, 162, 165, 168, 171, 172, 173, 174};

const char* BonusName(u32 mode) {
  static const char* const names[kBonusModes] = {"none", "Prison Ball", "Butterfingaz",
                                                 "Make It, Take It", "Lucky 7's", "Pain", "Bone Crushers"};
  return names[mode < kBonusModes ? mode : 0];
}
// The value a bonus mode gives a code, or -1 for a code it leaves alone.
int BonusValue(u32 mode, u32 code) {
  if (mode == 0 || mode >= kBonusModes) return -1;
  if (code == kStadiumCode) return mode == 1 ? int(kPrisonStadium) : -1;
  if (std::find(std::begin(kBonusCodes), std::end(kBonusCodes), code) == std::end(kBonusCodes)) return -1;
  switch (mode) {
    case 1: return code == 173 || code == 174 || code == 165;  // Prison Ball
    case 2: return code == 160;                                 // Butterfingaz
    case 3: return code == 172;                                 // Make It, Take It
    case 4: return code == 162;                                 // Lucky 7's
    case 5: return code == 171;                                 // Pain
    case 6: return code == 168 || code == 174;                  // Bone Crushers
  }
  return -1;
}

std::atomic<u32> g_bonusActive{0};  // the mode whose codes are set now
u32 g_savedStadium = 0;
u32 g_savedCodes[std::size(kBonusCodes)]{};
std::recursive_mutex g_bonusMutex;

u32 GameCode(u8* base, u32 code) {
  const u32 var = Load32(base, kCodeTable + 36 * code);
  return var ? Load32(base, var + 12) : 0;
}
void SetGameCode(PPCContext& ctx, u8* base, u32 code, u32 value) {
  PPCContext c = ctx;
  c.r3.u64 = code;
  c.r4.u64 = value;
  __imp__sub_8222D1F0(c, base);
}

// Sets or puts back the bonus mode codes to match the LAN session that exists now.
void SyncBonus(PPCContext& ctx, u8* base) {
  std::lock_guard syncLock(g_bonusMutex);  // also held by the game's setter hook
  u32 want = 0;
  {
    std::lock_guard lock(g_mutex);
    for (auto& [obj, s] : g_sessions) if (s.bonus) want = s.bonus;
  }
  const u32 have = g_bonusActive.load();
  if (want == have) return;
  if (have == 1) SetGameCode(ctx, base, kStadiumCode, g_savedStadium);
  if (want == 1) g_savedStadium = GameCode(base, kStadiumCode);
  if (!have)
    for (size_t i = 0; i < std::size(kBonusCodes); ++i) g_savedCodes[i] = GameCode(base, kBonusCodes[i]);
  g_bonusActive.store(0);
  for (size_t i = 0; i < std::size(kBonusCodes); ++i) {
    const u32 code = kBonusCodes[i];
    SetGameCode(ctx, base, code, want ? u32(std::max(0, BonusValue(want, code))) : g_savedCodes[i]);
  }
  if (want == 1) SetGameCode(ctx, base, kStadiumCode, kPrisonStadium);
  g_bonusActive.store(want);
  if (want) REXLOG_INFO("blitz lan: playing bonus mode {}", BonusName(want));
  else REXLOG_INFO("blitz lan: bonus mode {} off", BonusName(have));
}

// Observe only game datagrams. Discovery and profile broadcasts run on separate
// sockets and must not mask a stalled peer. Never log packet contents.
struct GameTraffic {
  std::atomic<u64> sent{0}, received{0}, sendErrors{0}, recvErrors{0};
  std::atomic<u64> lastSend{0}, lastReceive{0}, nextReport{0};
  std::atomic<u32> sendError{0}, recvError{0};

  void Begin() {
    sent = received = sendErrors = recvErrors = 0;
    sendError = recvError = 0;
    lastSend = lastReceive = 0;
    nextReport = GetTickCount64() + 2000;
  }
  void Report(const char* event) {
    const u64 tx = lastSend.load(), rx = lastReceive.load(), now = GetTickCount64();
    REXLOG_INFO("blitz lan: {} tx={} rx={} idle ms tx={} rx={} errors tx={} ({}) rx={} ({})",
                event, sent.load(), received.load(), tx ? now - tx : 0, rx ? now - rx : 0,
                sendErrors.load(), sendError.load(), recvErrors.load(), recvError.load());
  }
  void Packet(bool sending, u32 error) {
    u64 due = nextReport.load(std::memory_order_relaxed);
    if (!due) return;
    const u64 now = GetTickCount64();
    if (error == 0) {
      ++(sending ? sent : received);
      (sending ? lastSend : lastReceive) = now;
    } else if (error != WSAEWOULDBLOCK && error != WSA_IO_PENDING) {
      ++(sending ? sendErrors : recvErrors);
      (sending ? sendError : recvError) = error;
    }
    if (now >= due && nextReport.compare_exchange_strong(due, now + 2000))
      Report("traffic");
  }
} g_traffic;

// Returns true when the request was answered here; result in *status.
bool HandleSession(u8* base, u32 msg, u32 buf, u32 len, u32& status) {
  status = 0;
  switch (msg) {
    case 0xB0010: {  // XSessionCreate {obj, flags, public, private, user, info*, nonce*}
      const u32 obj = SessionObject(base, buf), flags = Load32(base, buf + 4);
      const u32 info = Load32(base, buf + 20), nonce = Load32(base, buf + 24);
      StartNetwork();
      Session s;
      s.host = flags & 1;
      s.flags = flags;
      s.maxPublic = Load32(base, buf + 8);
      s.maxPrivate = Load32(base, buf + 12);
      if (s.host) {
        s.bonus = u32(std::clamp(blitz::Settings().lan_bonus_mode.Get(), 0, int(kBonusModes) - 1));
        u64 kid = Random64();
        reinterpret_cast<u8*>(&kid)[0] = 0x80 | (reinterpret_cast<u8*>(&kid)[0] & 0x0F);  // online peer
        std::memcpy(s.info.data(), &kid, 8);
        std::memcpy(s.info.data() + 8, g_xnaddr.data(), kXnAddr);
        for (int i = 0; i < 2; ++i) { u64 k = Random64(); std::memcpy(s.info.data() + 44 + 8 * i, &k, 8); }
        if (info) Write(base, info, s.info.data(), kSessionInfo);
      } else if (info) {
        Read(base, info, s.info.data(), kSessionInfo);
        std::array<u8, kXnAddr> xna{};
        std::memcpy(xna.data(), s.info.data() + 8, kXnAddr);
        std::lock_guard lock(g_mutex);
        g_peerAddrs[GameInaLocked(xna)] = xna;
        if (auto h = g_heard.find(KidOf(s.info.data())); h != g_heard.end()) s.bonus = h->second.bonus;
      }
      if (nonce) Store64(base, nonce, Random64());
      {
        std::lock_guard lock(g_mutex);
        g_sessions[obj] = s;
        g_traffic.Begin();
      }
      REXLOG_INFO("blitz lan: session created ({}), flags {:#x}, slots {}+{}{}{}", s.host ? "host" : "joining",
                  flags, s.maxPublic, s.maxPrivate, s.bonus ? ", bonus mode " : "", s.bonus ? BonusName(s.bonus) : "");
      if (s.host) Announce();
      SendProfile();
      return true;
    }
    case 0xB0011: {  // XSessionDelete {obj}
      std::lock_guard lock(g_mutex);
      auto it = g_sessions.find(SessionObject(base, buf));
      if (it != g_sessions.end()) {
        FinishMatchLocked(it->second);
        g_traffic.Report("session deleted");
        g_sessions.erase(it);
        if (g_sessions.empty()) g_traffic.nextReport = 0;
      }
      return true;
    }
    case 0xB0012:    // XSessionJoinLocal / JoinRemote {obj, count, xuids/indices, privates}
    case 0xB0013: {  // XSessionLeaveLocal / LeaveRemote {obj, count, ...}
      std::lock_guard lock(g_mutex);
      auto it = g_sessions.find(SessionObject(base, buf));
      if (it == g_sessions.end()) return true;
      const u32 count = Load32(base, buf + 4);
      const u32 privs = Load32(base, buf + 16);
      {
        const u32 xuids = Load32(base, buf + 8), idx = Load32(base, buf + 12);
        std::string who;
        for (u32 i = 0; i < count && i < 8; ++i) {
          char t[40];
          if (xuids) std::snprintf(t, sizeof t, " xuid %016llx", (unsigned long long)Load64(base, xuids + 8 * i));
          else std::snprintf(t, sizeof t, " user %u", idx ? Load32(base, idx + 4 * i) : 0);
          who += t;
        }
        REXLOG_INFO("blitz lan: session {} {} {}", msg == 0xB0012 ? "join" : "leave", xuids ? "remote" : "local", who);
      }
      const u32 xuidList = Load32(base, buf + 8);
      auto& members = it->second.members;
      for (u32 i = 0; i < count && i < 16; ++i) {
        const bool priv = privs && Load32(base, privs + 4 * i);
        // Local users are given by index; this LAN play only has user 0 online.
        const u64 x = xuidList ? Load64(base, xuidList + 8 * i) : LanXuid();
        auto at = std::find(members.begin(), members.end(), x);
        if (msg == 0xB0012 && at == members.end()) {
          ++(priv ? it->second.filledPrivate : it->second.filledPublic);
          if (priv) it->second.privateMembers.insert(x);
          members.push_back(x);
          if (x && x != LanXuid()) {
            it->second.opponent = x;
            PairLocked(it->second, x);
          }
        }
        if (msg == 0xB0013 && at != members.end()) {
          u32& slot = it->second.privateMembers.erase(x) ? it->second.filledPrivate : it->second.filledPublic;
          if (slot) --slot;
          members.erase(at);
          if (x == it->second.opponent && !it->second.started && !it->second.finished && !it->second.counted) {
            it->second.opponent = 0;
            if (g_pair.opponent == x && g_pair.playing) { g_pair = {}; g_ping = -2; }
          }
        }
      }
      if (msg == 0xB0012) g_sendProfile.store(true);
      return true;
    }
    case 0xB0014:    // XSessionStart
    case 0xB0015: {  // XSessionEnd
      std::lock_guard lock(g_mutex);
      auto it = g_sessions.find(SessionObject(base, buf));
      if (it != g_sessions.end()) {
        if (msg == 0xB0014 && !it->second.started) {
          auto& s = it->second;
          s.baseline.clear();
          s.pending.clear();
          s.finished = s.counted = false;
          if (s.opponent && !g_pair.playing) {
            g_pair = {};
            PairLocked(s, s.opponent);
          }
        }
        it->second.started = msg == 0xB0014;
        g_traffic.Report(it->second.started ? "session started" : "session ended");
        if (msg == 0xB0015) FinishMatchLocked(it->second);
      }
      return true;
    }
    case 0xB0018: {  // XSessionModify {obj, flags, public, private}
      {
        std::lock_guard lock(g_mutex);
        auto it = g_sessions.find(SessionObject(base, buf));
        if (it != g_sessions.end()) {
          it->second.maxPublic = Load32(base, buf + 8);
          it->second.maxPrivate = Load32(base, buf + 12);
        }
      }
      Announce();
      return true;
    }
    case 0xB0016:    // XSessionSearch {proc, user, num, u16 props, u16 ctxs, props*, ctxs*, cb, results*}
    case 0xB001C: {  // XSessionSearchEx: the same, with the user count after it
      const u32 num = Load32(base, buf + 8);
      const u32 nctx = Load16(base, buf + 14);
      const u32 ctxs = Load32(base, buf + 20);
      const u32 cb = Load32(base, buf + 24), out = Load32(base, buf + 28);
      std::vector<std::pair<u32, u32>> want;
      for (u32 i = 0; i < nctx && ctxs && i < 32; ++i)
        want.push_back({Load32(base, ctxs + 8 * i), Load32(base, ctxs + 8 * i + 4)});
      auto all = Discover(std::chrono::milliseconds(700));
      std::vector<Advert> list;
      {
        std::lock_guard lock(g_mutex);
        const bool rematch = g_pair.Ready(GetTickCount64());
        auto peer = g_profiles.find(g_pair.opponent);
        for (auto& a : all) {
          // Quick Match creates a lobby when the host finds no candidates.
          if (rematch && (g_pair.host || peer == g_profiles.end() || peer->second.instance != a.instance)) continue;
          if (!a.started && Matches(a, want)) list.push_back(a);
        }
      }
      std::sort(list.begin(), list.end(), [](const Advert& x, const Advert& y) { return x.rttMs < y.rttMs; });
      status = WriteResults(base, out, cb, list, num ? num : 1);
      REXLOG_INFO("blitz lan: search found {} game(s) on the LAN ({} answered)", list.size(), all.size());
      return true;
    }
    case 0xB001B: {  // XSessionSearchByID {user, kid(8), cb, results*}
      u64 kid; Read(base, buf + 4, &kid, 8);
      const u32 cb = Load32(base, buf + 12), out = Load32(base, buf + 16);
      auto all = Discover(std::chrono::milliseconds(500));
      std::vector<Advert> list;
      for (auto& a : all) if (KidOf(a.info.data()) == kid) list.push_back(a);
      status = WriteResults(base, out, cb, list, 1);
      return true;
    }
    case 0xB001A: {  // XSessionArbitrationRegister {obj, flags, nonce(8), ?, cb, results*}
      // LIVE answers with every machine registered for the session and its users.
      // Here each member counts as its own trusted machine (machine id from its
      // XUID), so every player in the session is listed. Nobody verifies results.
      const u32 cb = Load32(base, buf + 20), out = Load32(base, buf + 24);
      std::vector<u64> members;
      {
        std::lock_guard lock(g_mutex);
        auto it = g_sessions.find(SessionObject(base, buf));
        if (it != g_sessions.end()) members = it->second.members;
      }
      if (std::find(members.begin(), members.end(), LanXuid()) == members.end()) members.insert(members.begin(), LanXuid());
      // {count, registrants*}, registrants {u64 machine, trust, users count, users*} (24 bytes), xuids
      const u32 n = u32(members.size());
      const u32 need = 8 + 24 * n + 8 * n;
      if (!out || cb < need) { status = 122; return true; }
      std::memset(base + out, 0, need);
      Store32(base, out, n);
      Store32(base, out + 4, out + 8);
      std::string who;
      for (u32 i = 0; i < n; ++i) {
        const u32 r = out + 8 + 24 * i, x = out + 8 + 24 * n + 8 * i;
        Store64(base, r, 0xFA00000000000000ull | (members[i] & 0x0000FFFFFFFFFFFFull));
        Store32(base, r + 8, 1);
        Store32(base, r + 12, 1);
        Store32(base, r + 16, x);
        Store64(base, x, members[i]);
        char t[24]; std::snprintf(t, sizeof t, " %016llx", (unsigned long long)members[i]); who += t;
      }
      REXLOG_INFO("blitz lan: arbitration registered {} player(s):{}", n, who);
      return true;
    }
    case 0xB0021: {  // XUserReadStats {title, xuids n, xuids*, specs n, specs*, cb, results*}
      // One row per player asked for in each view, with what is kept for them
      // (a player never seen reads as a fresh account). The game needs a row for
      // each player in a match: it builds their ratings from them.
      const u32 nx = Load32(base, buf + 4), xuids = Load32(base, buf + 8);
      const u32 ns = Load32(base, buf + 12), specs = Load32(base, buf + 16);
      const u32 cb = Load32(base, buf + 20), out = Load32(base, buf + 24);
      if (nx > 100 || ns > 64) { status = 87; return true; }
      if (!specs) { status = 87; return true; }
      std::vector<u8> specCopy(base + specs, base + specs + kSpecSize * ns);
      status = WriteStatsResults(base, out, cb, specCopy.data(), ns, [&](u32 view, std::vector<std::pair<u64, u32>>& rows) {
        const auto board = records::Board(view);
        for (u32 i = 0; i < nx; ++i) {
          const u64 x = Load64(base, xuids + 8 * i);
          u32 rank = u32(board.size()) + 1;
          for (auto& e : board) if (e.xuid == x) rank = e.rank;
          rows.push_back({x, rank});
        }
        return nx;
      });
      return true;
    }
    case 0xB0025: {  // XSessionWriteStats {obj, pad, xuid(8), n views, views*}
      // XSESSION_VIEW_PROPERTIES {view, n, XUSER_PROPERTY*}; XUSER_PROPERTY {id,
      // pad, XUSER_DATA{type, pad, value}}. Every Blitz leaderboard column is
      // "Last": these are the player's new totals.
      const u64 xuid = Load64(base, buf + 8);
      const u32 nv = std::min<u32>(Load32(base, buf + 16), 16), views = Load32(base, buf + 20);
      std::unique_lock sessionLock(g_mutex);
      auto it = g_sessions.find(SessionObject(base, buf));
      if (it == g_sessions.end() || !xuid || it->second.counted) return true;
      auto& session = it->second;
      if (!session.baseline.count(xuid))
        session.baseline[xuid] = records::Snapshot(xuid, records::kViewOverall);
      std::string summary;
      for (u32 v = 0; v < nv && views; ++v) {
        const u32 vp = views + 12 * v;
        const u32 id = Load32(base, vp), np = std::min<u32>(Load32(base, vp + 4), 64), pp = Load32(base, vp + 8);
        std::vector<std::pair<u32, records::Value>> props;
        for (u32 i = 0; i < np && pp; ++i) {
          const u32 e = pp + 24 * i;
          records::Value val{REX_LOAD_U8(e + 8), 0};
          if (val.type == 1 || val.type == 5) val.bits = Load32(base, e + 16);
          else if (val.type == 2 || val.type == 3 || val.type == 7) val.bits = Load64(base, e + 16);
          else continue;  // strings and binary: none in Blitz's leaderboards
          props.push_back({Load32(base, e), val});
        }
        for (const auto& [pid, value] : props) session.pending[xuid][id][pid] = value;
        if (id == records::kViewOverall)
          for (auto& [pid, pv] : props) {
            char t[40];
            std::snprintf(t, sizeof t, " %x=%lld", pid, (long long)pv.AsInt());
            summary += t;
          }
      }
      sessionLock.unlock();
      g_traffic.Report("stats write");
      static std::atomic<int> budget{12};
      if (budget.fetch_sub(1) > 0)
        REXLOG_INFO("blitz lan: stats staged for {} ({} view(s)):{}", DisplayName(xuid), nv, summary);
      g_sendProfile.store(true);
      return true;
    }
    case 0xB0026:    // XSessionFlushStats
      return true;
    default:
      return false;
  }
}

void CaptureUserData(u8* base, u32 msg, u32 buf) {
  if (msg == 0xB0006) {  // XUserSetContextEx {user, pad, xuid(8), id, value}
    std::lock_guard lock(g_mutex);
    g_contexts[Load32(base, buf + 16)] = Load32(base, buf + 20);
  } else if (msg == 0xB0007) {  // XUserSetPropertyEx {user, pad, xuid(8), id, cb, pv}
    const u32 id = Load32(base, buf + 16), cb = Load32(base, buf + 20), pv = Load32(base, buf + 24);
    if (!pv || cb > 1024) return;
    std::vector<u8> v(cb);
    Read(base, pv, v.data(), cb);
    std::lock_guard lock(g_mutex);
    g_properties[id] = std::move(v);
  }
}

// This PC's player's gamertag, read once from the profile. A second copy on this
// PC plays the same profile, so it gets a number to tell the two apart.
void EnsureLocalName(PPCContext& ctx, u8* base) {
  g_guestBase.store(base);
  static std::once_flag once;
  std::call_once(once, [&] {
  std::string name;
  static const Export getName = FindOriginal("__imp__XamUserGetName");
  if (const u32 buf = getName ? GuestAlloc(32) : 0) {
    std::memset(base + buf, 0, 32);
    if (CallExport(ctx, base, getName, {0, buf, 16}) == 0)
      name.assign(reinterpret_cast<const char*>(base + buf), strnlen(reinterpret_cast<const char*>(base + buf), 16));
    GuestFree(buf);
  }
  if (name.empty()) name = "LAN Player";
  if (CopyIndex() > 0) name = name.substr(0, 13) + " " + std::to_string(CopyIndex() + 1);
  {
    std::lock_guard lock(g_nameMutex);
    g_profileName = name;
  }
  records::SetName(LanXuid(), LocalName());
  RefreshCachedName(base);
  REXLOG_INFO("blitz lan: playing as {} ({:016x})", LocalName(), LanXuid());
  });
}

// Finishes an overlapped call at once: XOVERLAPPED {status, length, context,
// event, routine, routine context, extended error}.
void CompleteOverlapped(PPCContext& ctx, u8* base, u32 ov, u32 status, u32 length) {
  Store32(base, ov, status);
  Store32(base, ov + 4, length);
  Store32(base, ov + 24, status);
  if (const u32 event = Load32(base, ov + 12)) {
    static const Export setEvent = FindOriginal("__imp__NtSetEvent");
    CallExport(ctx, base, setEvent, {event, 0});
  }
}

// Leaderboard enumerators (XUserCreateStatsEnumeratorBy*): handles of our own.
struct StatsEnum {
  u32 type = 0;  // 0 by player, 1 by rank, 3 by rating
  u64 pivot = 0;
  u32 rows = 0;
  std::vector<u8> specs;  // the game's XUSER_STATS_SPEC array, copied
  bool done = false;
};
constexpr u32 kEnumHandleBase = 0xB1A70000;
std::mutex g_enumMutex;
std::map<u32, StatsEnum> g_enums;
u32 g_nextEnum = 1;

u32 StartIO(PPCContext& ctx, u8* base, Export original, const char* name) {
  const u32 app = ctx.r3.u32, msg = ctx.r4.u32, ov = ctx.r5.u32, buf = ctx.r6.u32, len = ctx.r7.u32;
  if (Enabled() && app == 0xFB) {
    EnsureLocalName(ctx, base);
    CaptureUserData(base, msg, buf);
    u32 status = 0;
    if (HandleSession(base, msg, buf, len, status)) {
      SyncBonus(ctx, base);
      if (ov) {
        static const Export complete = FindOriginal("__imp__XMsgCompleteIORequest");
        CallExport(ctx, base, complete, {ov, status, 0, 0});
        return 0x3E5;  // ERROR_IO_PENDING, as the game expects for an overlapped call
      }
      return status;
    }
  }
  (void)ov; (void)name;
  if (original) original(ctx, base);
  return ctx.r3.u32;
}
}  // namespace

// ---- exports ---------------------------------------------------------------
REX_HOOK_RAW(__imp__XMsgStartIORequest) {
  static const Export original = FindOriginal("__imp__XMsgStartIORequest");
  ctx.r3.u64 = StartIO(ctx, base, original, "XMsgStartIORequest");
}
REX_HOOK_RAW(__imp__XMsgStartIORequestEx) {
  static const Export original = FindOriginal("__imp__XMsgStartIORequestEx");
  ctx.r3.u64 = StartIO(ctx, base, original, "XMsgStartIORequestEx");
}
REX_HOOK_RAW(__imp__XMsgInProcessCall) {
  static const Export original = FindOriginal("__imp__XMsgInProcessCall");
  // XLiveBase 0x5800E, the mute list query {user, pad, xuid, BOOL muted}: nobody
  // is muted on the LAN. The game asks every frame while a match connects.
  if (Enabled() && ctx.r3.u32 == 0xFC && ctx.r4.u32 == 0x5800E && ctx.r5.u32) {
    Store32(base, ctx.r5.u32 + 16, 0);
    ctx.r3.u64 = 0;
    return;
  }
  if (original) original(ctx, base);
}

// Signed in to LIVE: whoever is signed in locally.
// The name chosen in the menu (blitz.lan_name), or the profile's with the copy
// number on a second copy, wherever the game asks for the gamertag.
// (user, char* buffer, size)
REX_HOOK_RAW(__imp__XamUserGetName) {
  static const Export original = FindOriginal("__imp__XamUserGetName");
  const std::string name = Enabled() ? LocalName() : std::string();
  const u32 buf = ctx.r4.u32, size = ctx.r5.u32;
  if (name.empty() || !buf || !size || ctx.r3.u32 != 0) { if (original) original(ctx, base); return; }
  const size_t n = std::min<size_t>({name.size(), size - 1, 15});
  std::memset(base + buf, 0, size);
  std::memcpy(base + buf, name.data(), n);
  ctx.r3.u64 = 0;
}

REX_HOOK_RAW(__imp__XamUserGetSigninState) {
  static const Export original = FindOriginal("__imp__XamUserGetSigninState");
  if (original) original(ctx, base);
  if (Enabled() && ctx.r3.u32 == 1) ctx.r3.u64 = 2;
}
REX_HOOK_RAW(__imp__XamUserCheckPrivilege) {  // (user, privilege, BOOL* result)
  static const Export original = FindOriginal("__imp__XamUserCheckPrivilege");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  if (ctx.r5.u32) Store32(base, ctx.r5.u32, 1);
  ctx.r3.u64 = 0;
}
REX_HOOK_RAW(__imp__XamUserGetMembershipTierFromXUID) {
  static const Export original = FindOriginal("__imp__XamUserGetMembershipTierFromXUID");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  ctx.r3.u64 = 6;  // Gold
}
// Every install of the runtime has the same default profile XUID, so two players
// on a LAN would look like one person. LAN play hands out an online-style XUID
// (0009xxxxxxxxxxxx) made once per install and kept in user/lan-xuid.txt. The game's
// saves don't hold the XUID, so they are unaffected.
u64 LanXuid() {
  static const u64 xuid = [] {
    std::string name = "lan-xuid";
    if (CopyIndex() > 0) name += "-" + std::to_string(CopyIndex() + 1);
    if (CopyIndex() > 0) records::SetFileName("lan-records-" + std::to_string(CopyIndex() + 1) + ".txt");
    const auto path = std::filesystem::path(REX_PATHS().user_root.Get()) / (name + ".txt");
    u64 v = 0;
    if (FILE* f = _wfopen(path.c_str(), L"r")) {
      unsigned long long x = 0;
      if (std::fscanf(f, "%llx", &x) == 1) v = x;
      std::fclose(f);
    }
    if ((v >> 48) != 0x0009) {
      v = 0x0009000000000000ull | (Random64() & 0x0000FFFFFFFFFFFFull);
      if (FILE* f = _wfopen(path.c_str(), L"w")) { std::fprintf(f, "%016llx\n", (unsigned long long)v); std::fclose(f); }
    }
    return v;
  }();
  return xuid;
}
REX_HOOK_RAW(__imp__XamUserGetXUID) {  // (user, type mask, u64* xuid)
  static const Export original = FindOriginal("__imp__XamUserGetXUID");
  const PPCContext in = ctx;
  if (original) original(ctx, base);
  if (Enabled() && ctx.r3.u32 == 0 && in.r5.u32 && (in.r4.u32 & 2)) Store64(base, in.r5.u32, LanXuid());
}

REX_HOOK_RAW(__imp__NetDll_XNetGetTitleXnAddr) {  // (caller, XNADDR*) -> flags
  static const Export original = FindOriginal("__imp__NetDll_XNetGetTitleXnAddr");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  StartNetwork();
  if (ctx.r4.u32) Write(base, ctx.r4.u32, g_xnaddr.data(), kXnAddr);
  ctx.r3.u64 = 0x02 | 0x04 | 0x20 | 0x40 | 0x80;  // ethernet, static, gateway, dns, online
}
REX_HOOK_RAW(__imp__NetDll_XNetGetConnectStatus) {
  static const Export original = FindOriginal("__imp__NetDll_XNetGetConnectStatus");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  ctx.r3.u64 = 2;  // XNET_CONNECT_STATUS_CONNECTED
}
// The runtime reports no network cable; a joiner checks the link before it
// accepts a match and gives up on "no link".
REX_HOOK_RAW(__imp__NetDll_XNetGetEthernetLinkStatus) {
  static const Export original = FindOriginal("__imp__NetDll_XNetGetEthernetLinkStatus");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  ctx.r3.u64 = 0x01 | 0x02 | 0x08;  // active, 100 Mbps, full duplex
}
REX_HOOK_RAW(__imp__NetDll_XNetConnect) {
  static const Export original = FindOriginal("__imp__NetDll_XNetConnect");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  ctx.r3.u64 = 0;
}
REX_HOOK_RAW(__imp__NetDll_XNetXnAddrToInAddr) {  // (caller, XNADDR*, XNKID*, IN_ADDR*)
  static const Export original = FindOriginal("__imp__NetDll_XNetXnAddrToInAddr");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  const u32 xna = ctx.r4.u32, out = ctx.r6.u32;
  if (!xna || !out) { ctx.r3.u64 = 0x2726; return; }  // WSAEINVAL
  std::array<u8, kXnAddr> a{};
  Read(base, xna, a.data(), kXnAddr);
  StartNetwork();
  u32 ina;
  {
    std::lock_guard lock(g_mutex);
    ina = GameInaLocked(a);
    g_peerAddrs[ina] = a;
  }
  Write(base, out, &ina, 4);
  ctx.r3.u64 = 0;
}
REX_HOOK_RAW(__imp__NetDll_XNetInAddrToXnAddr) {  // (caller, ina, XNADDR*, XNKID*)
  static const Export original = FindOriginal("__imp__NetDll_XNetInAddrToXnAddr");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  const u32 inaHost = ctx.r4.u32, xna = ctx.r5.u32, kid = ctx.r6.u32;
  u32 ina = 0;  // network order: the guest's big-endian value, byte for byte
  const u8 bytes[4] = {u8(inaHost >> 24), u8(inaHost >> 16), u8(inaHost >> 8), u8(inaHost)};
  std::memcpy(&ina, bytes, 4);
  std::array<u8, kXnAddr> a{};
  u64 sessionKid = 0;
  {
    std::lock_guard lock(g_mutex);
    auto it = g_peerAddrs.find(ina);
    if (it != g_peerAddrs.end()) a = it->second;
    else if (IsVirtual(ina)) {
      std::memcpy(&a[0], &g_ina, 4); std::memcpy(&a[4], &g_ina, 4);
      a[8] = u8(VirtualPort(ina) >> 8); a[9] = u8(VirtualPort(ina));
    } else { std::memcpy(&a[0], &ina, 4); std::memcpy(&a[4], &ina, 4); }
    if (!g_sessions.empty()) sessionKid = KidOf(g_sessions.begin()->second.info.data());
  }
  if (xna) Write(base, xna, a.data(), kXnAddr);
  if (kid) Write(base, kid, &sessionKid, 8);
  ctx.r3.u64 = 0;
}
REX_HOOK_RAW(__imp__NetDll_XNetCreateKey) {  // (caller, XNKID*, XNKEY*)
  static const Export original = FindOriginal("__imp__NetDll_XNetCreateKey");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  u64 kid = Random64();
  reinterpret_cast<u8*>(&kid)[0] = 0x80 | (reinterpret_cast<u8*>(&kid)[0] & 0x0F);
  if (ctx.r4.u32) Write(base, ctx.r4.u32, &kid, 8);
  if (ctx.r5.u32) { u64 k[2] = {Random64(), Random64()}; Write(base, ctx.r5.u32, k, 16); }
  ctx.r3.u64 = 0;
}
REX_HOOK_RAW(__imp__NetDll_XNetRegisterKey) {
  static const Export original = FindOriginal("__imp__NetDll_XNetRegisterKey");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  ctx.r3.u64 = 0;
}
REX_HOOK_RAW(__imp__NetDll_XNetUnregisterKey) {
  static const Export original = FindOriginal("__imp__NetDll_XNetUnregisterKey");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  ctx.r3.u64 = 0;
}
REX_HOOK_RAW(__imp__NetDll_XNetUnregisterInAddr) {
  static const Export original = FindOriginal("__imp__NetDll_XNetUnregisterInAddr");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  ctx.r3.u64 = 0;
}
// (caller, XNKID*, pb, cb, bitsPerSec, flags): keep the data the host lets
// searchers see; it goes out with the session announcement.
REX_HOOK_RAW(__imp__NetDll_XNetQosListen) {
  static const Export original = FindOriginal("__imp__NetDll_XNetQosListen");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  const u32 kidp = ctx.r4.u32, pb = ctx.r5.u32, cb = ctx.r6.u32, flags = ctx.r8.u32;
  u64 kid = 0;
  if (kidp) Read(base, kidp, &kid, 8);
  {
    std::lock_guard lock(g_mutex);
    if (flags & 0x10) g_qosData.erase(kid);  // XNET_QOS_LISTEN_RELEASE
    else if ((flags & 0x04) && cb <= 2048) {  // XNET_QOS_LISTEN_SET_DATA
      std::vector<u8> v(cb);
      if (cb) Read(base, pb, v.data(), cb);
      g_qosData[kid] = std::move(v);
    }
  }
  if (flags & 0x04) Announce();
  ctx.r3.u64 = 0;
}
// (caller, cxna, apxna, apxnkid, apxnkey, cina, aina, adwServiceId, | cProbes,
//  bitsPerSec, flags, hEvent, ppxnqos): every LAN host answers at once.
REX_HOOK_RAW(__imp__NetDll_XNetQosLookup) {
  static const Export original = FindOriginal("__imp__NetDll_XNetQosLookup");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  const u32 cxna = ctx.r4.u32, apxnkid = ctx.r6.u32, cina = ctx.r8.u32;
  const u32 sp = ctx.r1.u32;
  const u32 probes = Load32(base, sp + 84), event = Load32(base, sp + 108), pp = Load32(base, sp + 116);
  const u32 n = cxna + cina;
  std::vector<std::vector<u8>> datas(n);
  std::vector<u32> rtts(n, 2);
  {
    std::lock_guard lock(g_mutex);
    for (u32 i = 0; i < cxna; ++i) {
      if (!apxnkid) break;
      const u32 kp = Load32(base, apxnkid + 4 * i);
      if (!kp) continue;
      u64 kid; Read(base, kp, &kid, 8);
      auto it = g_heard.find(kid);
      if (it != g_heard.end()) { datas[i] = it->second.qos; rtts[i] = std::max<u32>(1, it->second.rttMs); }
    }
  }
  u32 size = 8 + 24 * std::max<u32>(n, 1);
  for (auto& d : datas) size += (u32(d.size()) + 3) & ~3u;
  const u32 q = GuestAlloc(size);
  if (!q) { ctx.r3.u64 = 0x2747; return; }  // WSAENOBUFS
  std::memset(base + q, 0, size);
  Store32(base, q, n);
  Store32(base, q + 4, 0);
  u32 data = q + 8 + 24 * std::max<u32>(n, 1);
  for (u32 i = 0; i < n; ++i) {
    const u32 e = q + 8 + 24 * i;
    const u8 flags = 0x01 | 0x02 | (datas[i].empty() ? 0 : 0x08);  // complete, contacted, data
    REX_STORE_U8(e, flags);
    Store16(base, e + 2, u16(probes ? probes : 1));
    Store16(base, e + 4, u16(probes ? probes : 1));
    Store16(base, e + 6, u16(datas[i].size()));
    if (!datas[i].empty()) {
      Write(base, data, datas[i].data(), datas[i].size());
      Store32(base, e + 8, data);
      data += (u32(datas[i].size()) + 3) & ~3u;
    }
    Store16(base, e + 12, u16(rtts[i]));
    Store16(base, e + 14, u16(rtts[i]));
    Store32(base, e + 16, 100000000);
    Store32(base, e + 20, 100000000);
  }
  if (pp) Store32(base, pp, q);
  if (event) {
    static const Export setEvent = FindOriginal("__imp__NtSetEvent");
    CallExport(ctx, base, setEvent, {event, 0});
  }
  REXLOG_INFO("blitz lan: QoS lookup of {} address(es) answered", n);
  ctx.r3.u64 = 0;
}
REX_HOOK_RAW(__imp__NetDll_XNetQosRelease) {
  static const Export original = FindOriginal("__imp__NetDll_XNetQosRelease");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  GuestFree(ctx.r4.u32);
  ctx.r3.u64 = 0;
}

// ---- game sockets: one PC, several copies ----------------------------------
// Guest sockaddr_in: u16 family, u16 port (big-endian), 4 address bytes.
namespace {
struct Redirect {
  u8* base = nullptr; u32 at = 0; u8 saved[8]{};
  // Game traffic to a 10.254.<port> stand-in goes to that copy on 127.0.0.1.
  Redirect(u8* b, u32 to) {
    if (!Enabled() || !to) return;
    u32 ina; std::memcpy(&ina, b + to + 4, 4);
    if (!IsVirtual(ina)) return;
    base = b; at = to;
    std::memcpy(saved, b + to, 8);
    const u16 port = VirtualPort(ina);
    b[to + 2] = u8(port >> 8); b[to + 3] = u8(port);
    b[to + 4] = 127; b[to + 5] = 0; b[to + 6] = 0; b[to + 7] = 1;
  }
  ~Redirect() { if (base) std::memcpy(base + at, saved, 8); }
};

// Game traffic from another copy on this PC shows as coming from its stand-in.
void FixFrom(u8* base, u32 from) {
  if (!Enabled() || !from) return;
  u32 ina; std::memcpy(&ina, base + from + 4, 4);
  const u16 port = u16((base[from + 2] << 8) | base[from + 3]);
  if (ina != g_ina && ina != htonl(INADDR_LOOPBACK)) return;
  if (port < kGamePort || port >= kGamePort + kMaxCopies || port == GamePort()) return;
  const u32 v = VirtualFor(port);
  std::memcpy(base + from + 4, &v, 4);
  base[from + 2] = u8(kGamePort >> 8); base[from + 3] = u8(kGamePort);
}

u32 GuestLastError(PPCContext& ctx, u8* base) {
  static const Export f = FindOriginal("__imp__NetDll_WSAGetLastError");
  return CallExport(ctx, base, f, {});
}
std::mutex g_recvMutex;
std::map<u32, u32> g_pendingFrom;  // overlapped -> sockaddr to fix when it completes
}  // namespace

REX_HOOK_RAW(__imp__NetDll_bind) {  // (caller, socket, sockaddr*, len)
  static const Export original = FindOriginal("__imp__NetDll_bind");
  const u32 sa = ctx.r5.u32;
  const u32 port = sa ? Load16(base, sa + 2) : 0;
  // The second copy on this PC binds the game port 1001, and so on.
  const bool remap = Enabled() && sa && port == kGamePort && CopyIndex() > 0;
  if (remap) Store16(base, sa + 2, GamePort());
  if (original) original(ctx, base);
  if (remap) Store16(base, sa + 2, u16(port));
}
REX_HOOK_RAW(__imp__NetDll_sendto) {  // (caller, s, buf, len, flags, to, tolen)
  static const Export original = FindOriginal("__imp__NetDll_sendto");
  Redirect r(base, ctx.r8.u32);
  if (original) original(ctx, base);
  if (g_traffic.nextReport.load(std::memory_order_relaxed))
    g_traffic.Packet(true, ctx.r3.u32 == 0xFFFFFFFF ? GuestLastError(ctx, base) : 0);
}
REX_HOOK_RAW(__imp__NetDll_WSASendTo) {  // (caller, s, bufs, n, sent*, flags, to, tolen, ov, cr)
  static const Export original = FindOriginal("__imp__NetDll_WSASendTo");
  Redirect r(base, ctx.r9.u32);
  if (original) original(ctx, base);
}
REX_HOOK_RAW(__imp__NetDll_recvfrom) {  // (caller, s, buf, len, flags, from, fromlen*)
  static const Export original = FindOriginal("__imp__NetDll_recvfrom");
  const u32 from = ctx.r8.u32;
  const PPCContext in = ctx;
  if (original) original(ctx, base);
  // Windows reports WSAECONNRESET on a UDP socket after one of its packets hit a
  // closed port; the console never does, and the game drops the peer for it.
  for (int i = 0; i < 4 && original && ctx.r3.u32 == 0xFFFFFFFF && Enabled(); ++i) {
    const u32 error = GuestLastError(ctx, base);
    if (error) g_traffic.Packet(false, error);
    if (error != WSAECONNRESET) { ctx.r3.u64 = 0xFFFFFFFF; break; }
    ctx = in;
    original(ctx, base);
  }
  if (static_cast<int32_t>(ctx.r3.u32) >= 0) {
    g_traffic.Packet(false, 0);
    FixFrom(base, from);
  }
}
REX_HOOK_RAW(__imp__NetDll_WSARecvFrom) {  // (caller, s, bufs, n, recvd*, flags*, from, fromlen*, ov, cr)
  static const Export original = FindOriginal("__imp__NetDll_WSARecvFrom");
  const u32 from = ctx.r9.u32;
  const u32 ov = Load32(base, ctx.r1.u32 + 84);
  auto forget = [&] { std::lock_guard lock(g_recvMutex); g_pendingFrom.erase(ov); };
  if (ov && from && Enabled()) { std::lock_guard lock(g_recvMutex); g_pendingFrom[ov] = from; }
  if (original) original(ctx, base);
  if (ctx.r3.u32 == 0) { if (ov) forget(); FixFrom(base, from); return; }
  // Pending: fix the sender's address when the overlapped receive completes.
  if (ov && from && Enabled()) {
    const u32 e = GuestLastError(ctx, base);
    if (e != 997) forget();
    ctx.r3.u64 = 0xFFFFFFFF;
  }
}
REX_HOOK_RAW(__imp__NetDll_WSAGetOverlappedResult) {  // (caller, s, ov, transferred*, wait, flags*)
  static const Export original = FindOriginal("__imp__NetDll_WSAGetOverlappedResult");
  const u32 ov = ctx.r5.u32;
  if (original) original(ctx, base);
  if (ctx.r3.u32 == 0) return;  // FALSE: not complete (or failed)
  u32 from = 0;
  {
    std::lock_guard lock(g_recvMutex);
    auto it = g_pendingFrom.find(ov);
    if (it == g_pendingFrom.end()) return;
    from = it->second;
    g_pendingFrom.erase(it);
  }
  FixFrom(base, from);
}

// With two copies on one PC, only the window in front takes the controller.
REX_HOOK_RAW(__imp__XamInputGetState) {  // (user, flags, XINPUT_STATE*)
  static const Export original = FindOriginal("__imp__XamInputGetState");
  const u32 state = ctx.r5.u32;
  if (original) original(ctx, base);
  if (Enabled() && g_applyName.exchange(false)) RefreshCachedName(base);
  if (!Enabled() || !state || !OtherCopyRunning()) return;
  DWORD pid = 0;
  GetWindowThreadProcessId(GetForegroundWindow(), &pid);
  if (pid != GetCurrentProcessId()) std::memset(base + state + 4, 0, 12);
}

// While a LAN session plays a bonus mode, the game's own setup (team and
// stadium choice, menus) can't switch its codes back.
REX_HOOK_RAW(sub_8222D1F0) {  // (code, value)
  if (!Enabled()) { __imp__sub_8222D1F0(ctx, base); return; }
  std::lock_guard lock(g_bonusMutex);
  if (const u32 mode = g_bonusActive.load()) {
    const int v = BonusValue(mode, ctx.r3.u32);
    if (v >= 0) ctx.r4.u64 = u32(v);
  }
  __imp__sub_8222D1F0(ctx, base);
}

// The game's sign-in notification handler refills its name table from the
// profile: put the chosen name back.
REX_HOOK_RAW(sub_826B6900) {
  __imp__sub_826B6900(ctx, base);
  if (Enabled()) RefreshCachedName(base);
}

namespace blitz::lan {
void FinalWhistle() {
  std::lock_guard lock(g_mutex);
  for (auto& [obj, s] : g_sessions) {
    if (s.started && s.opponent && KidOf(s.info.data()) == g_pair.kid) {
      s.finished = true;
      REXLOG_INFO("blitz lan: final whistle");
    }
  }
}

void PollPeer() {
  if (!g_started.load()) return;
  if (g_sendProfile.exchange(false)) SendProfile();
  std::unique_lock lock(g_mutex, std::try_to_lock);
  if (!lock || !g_pair.opponent) return;
  const auto now = GetTickCount64();
  if (!g_pair.playing && g_pair.expires <= now) return;
  if (g_pair.playing && now - g_pair.lastReply > 3500) g_ping = -1;
  const auto stamp = ProbeTime();
  if (stamp - g_pair.lastProbe < 1000000) return;
  const auto it = g_profiles.find(g_pair.opponent);
  if (it == g_profiles.end()) return;
  g_pair.lastProbe = stamp;
  const auto& addr = it->second.address;
  SendControl(addr.sin_addr.s_addr == htonl(INADDR_LOOPBACK) ? g_local : g_listen,
              addr, kProbe, stamp, g_pair.kid, g_pair.requested > now);
}

std::string PingLabel() {
  const int ms = g_ping.load();
  if (ms == -2) {
    std::unique_lock lock(g_mutex, std::try_to_lock);
    const auto now = GetTickCount64();
    if (!lock || g_pair.expires <= now || g_pair.incoming <= now) return {};
    if (g_pair.Ready(now)) return g_pair.host ? "Rematch ready - host next" : "Rematch ready - join host";
    return "Rematch invite - F1 > LAN records";
  }
  return ms < 0 ? "Ping  --" : "Ping  " + std::to_string(ms) + " ms";
}

void ToggleRematch() {
  std::lock_guard lock(g_mutex);
  const auto now = GetTickCount64();
  if (g_pair.playing || g_pair.expires <= now) return;
  g_pair.requested = g_pair.requested > now ? 0 : g_pair.expires;
  g_pair.lastProbe = 0;
}
std::string RematchLabel() {
  std::lock_guard lock(g_mutex);
  const auto now = GetTickCount64();
  if (g_pair.playing) return "Available after match";
  if (g_pair.expires <= now) return "No recent match";
  const auto name = DisplayName(g_pair.opponent);
  if (g_pair.Ready(now)) return g_pair.host ? "Ready - host same match type" : "Ready - search after host";
  if (g_pair.requested > now) return "Waiting for " + name;
  return (g_pair.incoming > now ? "Accept from " : "Invite ") + name;
}
// Closes the sockets and joins the listeners before the runtime is torn down.
void Shutdown() {
  std::lock_guard lock(g_startMutex);
  if (g_stopping.exchange(true) || !g_started.load()) return;
  for (auto& t : g_listeners) if (t.joinable()) t.join();
  g_listeners.clear();
  closesocket(g_listen);
  closesocket(g_local);
  closesocket(g_query);
}
uint32_t ActiveBonus() { return g_bonusActive.load(); }
const char* BonusModeName(uint32_t mode) { return BonusName(mode); }
// Called by the menu after the name changes: the game's screens show it from now on.
void ApplyName() {
  if (!Enabled()) return;
  g_applyName.store(true);
  records::SetName(LanXuid(), LocalName());
}
}  // namespace blitz::lan

// Leaderboards. XamUserCreateStatsEnumerator(title, type, pivot, rows, n specs,
// specs*, cb*, handle*): the game asks for a page of a view, by rank (type 1),
// around a player (0) or from a rating down (3); XamEnumerate(handle, flags,
// buffer, cb, items*, overlapped*) then hands it over, read from the LAN records.
REX_HOOK_RAW(__imp__XamUserCreateStatsEnumerator) {
  static const Export original = FindOriginal("__imp__XamUserCreateStatsEnumerator");
  if (!Enabled()) { if (original) original(ctx, base); return; }
  const u32 type = ctx.r4.u32, rows = std::min<u32>(ctx.r6.u32, 100), ns = ctx.r7.u32, specs = ctx.r8.u32;
  const u32 pcb = ctx.r9.u32, ph = ctx.r10.u32;
  if (!ns || ns > 16 || !specs || !ph) { ctx.r3.u64 = 87; return; }
  StatsEnum e;
  e.type = type;
  e.pivot = ctx.r5.u64;
  e.rows = rows;
  e.specs.assign(base + specs, base + specs + kSpecSize * ns);
  u32 size = 8 + 16 * ns;
  for (u32 v = 0; v < ns; ++v) size += rows * RowBytes(base + specs + kSpecSize * v);
  u32 handle;
  {
    std::lock_guard lock(g_enumMutex);
    handle = kEnumHandleBase + (g_nextEnum++ & 0xFFFF);
    g_enums[handle] = std::move(e);
  }
  if (pcb) Store32(base, pcb, size);
  Store32(base, ph, handle);
  ctx.r3.u64 = 0;
}
REX_HOOK_RAW(__imp__XamEnumerate) {
  static const Export original = FindOriginal("__imp__XamEnumerate");
  const u32 handle = ctx.r3.u32, out = ctx.r5.u32, cb = ctx.r6.u32, pitems = ctx.r7.u32, ov = ctx.r8.u32;
  StatsEnum e;
  {
    std::lock_guard lock(g_enumMutex);
    auto it = g_enums.find(handle);
    if (it == g_enums.end()) { if (original) original(ctx, base); return; }
    e = it->second;
  }
  u32 status = 0x12;  // ERROR_NO_MORE_FILES: one page per enumerator
  if (!e.done) {
    const u32 ns = u32(e.specs.size() / kSpecSize);
    {
      status = WriteStatsResults(base, out, cb, e.specs.data(), ns, [&](u32 view, std::vector<std::pair<u64, u32>>& rows) {
        const auto board = records::Board(view);
        size_t start = 0;
        if (e.type == 1) start = e.pivot ? size_t(e.pivot - 1) : 0;
        else if (e.type == 0) {
          for (size_t i = 0; i < board.size(); ++i)
            if (board[i].xuid == e.pivot) start = i > e.rows / 2 ? i - e.rows / 2 : 0;
        } else {
          while (start < board.size() && board[start].rating > int64_t(e.pivot)) ++start;
        }
        for (size_t i = start; i < board.size() && rows.size() < e.rows; ++i) rows.push_back({board[i].xuid, board[i].rank});
        return u32(board.size());
      });
      static std::atomic<int> budget{10};
      if (budget.fetch_sub(1) > 0)
        REXLOG_INFO("blitz lan: leaderboard view {} page (by {}) of {} row(s) -> {}", SpecU32(e.specs.data()),
                    e.type == 0 ? "player" : e.type == 1 ? "rank" : "rating",
                    status == 0 ? Load32(base, Load32(base, out + 4) + 8) : 0, status);
    }
  }
  if (status != 122) {
    std::lock_guard lock(g_enumMutex);
    if (auto it = g_enums.find(handle); it != g_enums.end()) it->second.done = true;
  }
  const u32 items = status == 0 ? 1 : 0;
  if (pitems) Store32(base, pitems, items);
  if (ov) {
    CompleteOverlapped(ctx, base, ov, status, items);
    ctx.r3.u64 = 997;  // ERROR_IO_PENDING; already complete
    return;
  }
  ctx.r3.u64 = status;
}
// The game's XCloseHandle: our enumerators are not the runtime's handles.
REX_HOOK_RAW(sub_82491078) {
  {
    std::lock_guard lock(g_enumMutex);
    if (g_enums.erase(ctx.r3.u32)) { ctx.r3.u64 = 1; return; }
  }
  __imp__sub_82491078(ctx, base);
}

// XStringVerify (the game's wrapper sub_827EC310: title, locale, n strings,
// strings, cb results, results, XOVERLAPPED*). There is no LIVE string service;
// every string passes. Unanswered, the game retries every frame during a match,
// leaking a 24 KB request each time until it runs out of memory.
REX_HOOK_RAW(sub_827EC310) {
  if (!Enabled()) { __imp__sub_827EC310(ctx, base); return; }
  const u32 n = ctx.r5.u32 & 0xFFFF, cb = ctx.r7.u32, results = ctx.r8.u32, ov = ctx.r9.u32;
  if (!results || cb < 6 + 4 * n) { ctx.r3.u64 = 122; return; }
  // STRING_VERIFY_RESPONSE, packed: {u16 count, HRESULT* results} then the HRESULTs
  std::memset(base + results, 0, 6 + 4 * n);
  Store16(base, results, u16(n));
  Store32(base, results + 2, results + 6);
  if (!ov) { ctx.r3.u64 = 0; return; }
  // XOVERLAPPED {status, length, context, event, routine, routine context, extended error}
  Store32(base, ov, 0);
  Store32(base, ov + 4, 0);
  Store32(base, ov + 24, 0);
  if (const u32 event = Load32(base, ov + 12)) {
    static const Export setEvent = FindOriginal("__imp__NtSetEvent");
    CallExport(ctx, base, setEvent, {event, 0});
  }
  ctx.r3.u64 = 997;  // ERROR_IO_PENDING; already complete
}

// The game's millisecond clock (sub_826993B0) reads the time base through this
// QueryPerformanceCounter and treats a value that has not moved since the last
// read as a counter wrap, adding 2^32 ticks (well over a minute). On the console
// the time base always moves between two reads; here two quick reads can return
// the same value, and every network wait in progress then times out at once:
// "This game session is no longer available" mid-match. Keep it strictly rising.
REX_HOOK_RAW(sub_82493698) {
  const u32 out = ctx.r3.u32;
  __imp__sub_82493698(ctx, base);
  if (!Enabled()) return;
  static std::atomic<u64> last{0};
  u64 value = Load64(base, out);
  u64 prev = last.load();
  for (;;) {
    const u64 next = value > prev ? value : prev + 1;
    if (last.compare_exchange_weak(prev, next)) {
      value = next;
      break;
    }
  }
  Store64(base, out, value);
}

// The counter hook orders samples, but the network library also keeps a shared
// (last sample, accumulated ticks) pair. Two callers can read in order and commit
// in reverse, which the guest interprets as a 32-bit wrap. Serialize the entire
// calculation, including initialization and shutdown, without locking game I/O.
namespace {
std::mutex g_netClockMutex;
u64 g_previousMs = 0, g_previousHostMs = 0;
}
REX_HOOK_RAW(sub_82699340) {
  if (!Enabled()) { __imp__sub_82699340(ctx, base); return; }
  std::lock_guard lock(g_netClockMutex);
  g_previousMs = g_previousHostMs = 0;
  __imp__sub_82699340(ctx, base);
}
REX_HOOK_RAW(sub_82699390) {
  if (!Enabled()) { __imp__sub_82699390(ctx, base); return; }
  std::lock_guard lock(g_netClockMutex);
  g_previousMs = g_previousHostMs = 0;
  __imp__sub_82699390(ctx, base);
}
REX_HOOK_RAW(sub_826993B0) {
  if (!Enabled()) { __imp__sub_826993B0(ctx, base); return; }
  std::lock_guard lock(g_netClockMutex);
  __imp__sub_826993B0(ctx, base);
  const u64 ms = ctx.r3.u64, host = GetTickCount64();
  if (g_previousHostMs && g_traffic.nextReport.load(std::memory_order_relaxed) &&
      (ms < g_previousMs || ms - g_previousMs > host - g_previousHostMs + 1000))
    REXLOG_WARN("blitz lan: clock discontinuity {} -> {} ms, host elapsed {} ms",
                g_previousMs, ms, host - g_previousHostMs);
  g_previousMs = ms;
  g_previousHostMs = host;
}

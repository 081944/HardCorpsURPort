// SPDX-License-Identifier: GPL-2.0-only
// HCU 0.0.0.3: the original Online menu owns socket, search and session lifetime.
#include "lan.h"
#include "guest_memory.h"
#include <jni.h>
#include <rex/hook.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/logging.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <poll.h>
#include <unistd.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Bytes = std::vector<uint8_t>;
using namespace hcu;
constexpr uint16_t port = 34872;
constexpr uint32_t magic = 0x48435502;
constexpr size_t header = 16, limit = 1024, maxRooms = 8;
enum Kind : uint32_t { Discover = 1, Room, Game, Bye, Ping, Pong, Sync };
constexpr uint32_t localHost = 0x0a000001, localGuest = 0x0a000002;
bool Private(uint32_t ip) {
  return (ip >> 24) == 10 || (ip >> 20) == 0xac1 || (ip >> 16) == 0xc0a8;
}
struct Listing {
  sockaddr_in endpoint;
  uint32_t id;
  Bytes data;
};
struct Offer {
  uint32_t ip, token;
  Clock::time_point expires;
};

struct Link {
  std::atomic<bool> enabled{false}, host{false};
  std::mutex mutex, lifecycle;
  std::condition_variable cv;
  int fd = -1;
  std::thread worker;
  sockaddr_in peer{};
  uint32_t code = 0, cookie = 0, query = 0;
  bool connected = false, receiving = false;
  Clock::time_point last{};
  Bytes room;
  std::vector<Listing> results;
  std::deque<Offer> offers;
  struct Packet { uint32_t source; Bytes bytes; };
  std::deque<Packet> inbox;
  std::deque<hcu::lan::SyncEvent> syncInbox;
  unsigned tx = 0, rx = 0;
  bool joinedRequest = false, joinedReply = false;

  void trace(bool outgoing, uint16_t type, size_t size) {
    if (type == 0x804 && outgoing != host && !joinedRequest) {
      REXLOG_INFO("HCU LAN join request outgoing={} bytes={}", outgoing, size);
      joinedRequest = true;
    }
    if (type == 0x805 && outgoing == host && !joinedReply) {
      REXLOG_INFO("HCU LAN join reply outgoing={} bytes={}", outgoing, size);
      joinedReply = true;
    }
  }
  uint32_t self() const { return host ? localHost : localGuest; }
  uint32_t other() const { return host ? localGuest : localHost; }

  bool transmit(const sockaddr_in& to, Kind kind, uint32_t id, uint32_t token,
                const uint8_t* data = nullptr, size_t size = 0) {
    if (fd < 0 || !to.sin_addr.s_addr || size > limit) return false;
    std::array<uint8_t, header + limit> buf;
    StoreBE32(buf.data(), 0, magic);
    StoreBE32(buf.data(), 4, kind);
    StoreBE32(buf.data(), 8, id);
    StoreBE32(buf.data(), 12, token);
    if (size) std::memcpy(buf.data() + header, data, size);
    return sendto(fd, buf.data(), header + size, MSG_DONTWAIT, (const sockaddr*)&to,
                  sizeof(to)) == ssize_t(header + size);
  }

  void disconnect(bool notify) {
    if (connected && notify) transmit(peer, Bye, code, cookie);
    if (connected) REXLOG_INFO("HCU LAN peer closed tx={} rx={}", tx, rx);
    connected = joinedRequest = joinedReply = false;
    peer = {};
    tx = rx = 0;
    // Local session notifications must survive remote leaves and searches.
    std::erase_if(inbox, [](const Packet& p) { return p.source != 0x7f000001; });
    syncInbox.clear();
  }
  void resetSession() {
    disconnect(true);
    offers.clear();
    room.clear();
    code = 0;
    host = false;
  }

  // Run on the title's session procedure thread. Search only when requested.
  void search(std::unique_lock<std::mutex>& lock) {
    results.clear();
    if (connected || host || !enabled) return;
    std::vector<uint32_t> targets{INADDR_BROADCAST};
    ifaddrs* interfaces = nullptr;
    if (!getifaddrs(&interfaces)) {
      for (auto* it = interfaces; it; it = it->ifa_next) {
        if (!it->ifa_addr || it->ifa_addr->sa_family != AF_INET ||
            !(it->ifa_flags & IFF_UP) || !(it->ifa_flags & IFF_BROADCAST) ||
            !it->ifa_netmask) continue;
        uint32_t ip = ntohl(((sockaddr_in*)it->ifa_addr)->sin_addr.s_addr);
        if (!Private(ip)) continue;
        uint32_t mask = ntohl(((sockaddr_in*)it->ifa_netmask)->sin_addr.s_addr);
        if (mask && ~mask > 1) targets.push_back(ip | ~mask);
      }
      freeifaddrs(interfaces);
    }
    query = arc4random() | 1u;
    for (int pass = 0; pass < 3 && enabled; ++pass) {
      sockaddr_in addr{};
      addr.sin_family = AF_INET;
      addr.sin_port = htons(port);
      for (auto ip : targets) {
        addr.sin_addr.s_addr = htonl(ip);
        transmit(addr, Discover, 0, query);
      }
      cv.wait_for(lock, 240ms, [&] { return !enabled || results.size() == maxRooms; });
      if (results.size() == maxRooms) break;
    }
    cookie = query;
    query = 0;
  }

  void receive() {
    uint8_t buf[header + limit + 1];
    sockaddr_in addr{};
    socklen_t len = sizeof(addr);
    auto n = recvfrom(fd, buf, sizeof(buf), MSG_DONTWAIT, (sockaddr*)&addr, &len);
    if (n < ssize_t(header) || n > ssize_t(header + limit) ||
        !Private(ntohl(addr.sin_addr.s_addr)) || addr.sin_port != htons(port) ||
        LoadBE32(buf, 0) != magic) return;
    uint32_t kind = LoadBE32(buf, 4), token = LoadBE32(buf, 12), id = LoadBE32(buf, 8);
    auto ip = addr.sin_addr.s_addr;
    const size_t size = size_t(n) - header;
    auto* data = buf + header;
    if (!token) return;
    if (kind == Discover && !size && host && !connected && !room.empty()) {
      if (offers.size() >= 64) offers.pop_front();
      offers.push_back({ip, token, Clock::now() + 120s});
      transmit(addr, Room, code, token, room.data(), room.size());
      return;
    }
    if (kind == Room && token == query && id && size >= 24 && results.size() < maxRooms) {
      for (auto& entry : results) if (entry.endpoint.sin_addr.s_addr == ip) return;
      data[15] = 0;
      results.push_back({addr, id, Bytes(data, data + size)});
      cv.notify_all();
      return;
    }
    if (!code || id != code) return;
    if (kind == Game && size >= 8 && receiving && inbox.size() < 128) {
      uint16_t type = LoadBE16(data, 6);
      if (type == 0x850 || LoadBE16(data, 4) + 2u > size || LoadBE16(data, 0) + 2u > size ||
          (type == 0x804 && (size != 0x58 || !host)) ||
          (type == 0x805 && (size != 0x268 || host))) return;
      if (!connected && host && type == 0x804 && !room.empty()) {
        bool offered = std::any_of(offers.begin(), offers.end(), [&](const Offer& offer) {
          return offer.ip == ip && offer.token == token && Clock::now() < offer.expires;
        });
        if (!offered) return;
        peer = addr;
        cookie = token;
        connected = true;
        offers.clear();
      }
      if (!connected || ip != peer.sin_addr.s_addr || token != cookie) return;
      last = Clock::now();
      trace(false, type, size);
      inbox.push_back({other(), Bytes(data, data + size)});
      ++rx;
      cv.notify_one();
      return;
    }
    if (kind == Sync && size == 8 && connected && ip == peer.sin_addr.s_addr && token == cookie) {
      last = Clock::now();
      hcu::lan::SyncEvent ev;
      ev.seq = LoadBE32(data, 0);
      ev.slot = data[4];
      ev.op = data[5];
      ev.char_idx = data[6];
      ev.color_idx = data[7];
      if (syncInbox.size() < 32) syncInbox.push_back(ev);
      return;
    }
    if (!connected || ip != peer.sin_addr.s_addr || token != cookie || size) return;
    if (kind == Bye) disconnect(false);
    else if ((host && kind == Ping) || (!host && kind == Pong)) {
      last = Clock::now();
      if (host) transmit(peer, Pong, code, cookie);
    }
  }

  void loop() {
    auto next = Clock::now();
    while (enabled) {
      pollfd p{fd, POLLIN, 0};
      int result = poll(&p, 1, 60);
      std::lock_guard lock(mutex);
      if (!enabled) break;
      if (result > 0 && (p.revents & POLLIN)) receive();
      auto now = Clock::now();
      if (connected && now - last > 5s) disconnect(false);
      if (connected && !host && now >= next) {
        transmit(peer, Ping, code, cookie);
        next = now + 500ms;
      }
    }
  }
  void stop() {
    std::lock_guard guard(lifecycle);
    {
      std::lock_guard lock(mutex);
      if (!enabled.exchange(false)) return;
      receiving = false;
      cv.notify_all();
    }
    if (worker.joinable()) worker.join();
    std::lock_guard lock(mutex);
    resetSession();
    close(fd);
    fd = -1;
    results.clear();
    inbox.clear();
  }
  bool start() {
    std::lock_guard guard(lifecycle);
    std::lock_guard lock(mutex);
    if (enabled) return true;
    fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    int on = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on)) ||
        bind(fd, (sockaddr*)&addr, sizeof(addr))) {
      REXLOG_WARN("HCU LAN socket setup failed errno={}", errno);
      close(fd);
      fd = -1;
      return false;
    }
    enabled = receiving = true;
    worker = std::thread([this] { loop(); });
    return true;
  }
};
Link& linkState = *new Link;
}  // namespace

bool hcu::lan::Enabled() { return linkState.enabled.load(std::memory_order_relaxed); }

bool hcu::lan::IsHost() { return linkState.host.load(std::memory_order_relaxed); }

bool hcu::lan::Connected() {
  std::lock_guard lock(linkState.mutex);
  return linkState.enabled && linkState.connected;
}

bool hcu::lan::SendSync(const SyncEvent& ev) {
  std::lock_guard lock(linkState.mutex);
  if (!linkState.enabled || !linkState.connected) return false;
  uint8_t payload[8]{};
  StoreBE32(payload, 0, ev.seq);
  payload[4] = ev.slot;
  payload[5] = ev.op;
  payload[6] = ev.char_idx;
  payload[7] = ev.color_idx;
  return linkState.transmit(linkState.peer, Sync, linkState.code, linkState.cookie, payload, sizeof(payload));
}

bool hcu::lan::PollSync(SyncEvent& out) {
  std::lock_guard lock(linkState.mutex);
  if (linkState.syncInbox.empty()) return false;
  out = linkState.syncInbox.front();
  linkState.syncInbox.pop_front();
  return true;
}

void hcu::lan::ClearSync() {
  std::lock_guard lock(linkState.mutex);
  linkState.syncInbox.clear();
}

extern "C" JNIEXPORT void JNICALL Java_com_hcu_port_MainActivity_nativeStopLan(JNIEnv*, jclass) {
  linkState.stop();
}

namespace {
thread_local uint32_t pendingQos = 0;
constexpr uint32_t vdp = 0x48435532;
constexpr uint32_t sessionSize = 0x3c, resultSize = 0x5c, qosSize = 24;
constexpr uint32_t searchSize = 16 + maxRooms * (resultSize + qosSize + limit);
void Address(uint8_t* base, uint32_t out, uint32_t ip) {
  std::memset(base + out, 0, 36);
  StoreBE32(base, out, ip);
  StoreBE32(base, out + 4, ip);
  StoreBE16(base, out + 8, 1000);
  base[out + 10] = 2;
  base[out + 15] = uint8_t(ip);
  StoreBE32(base, out + 16, ip);
}
void Session(uint8_t* base, uint32_t out, uint32_t code) {
  std::memset(base + out, 0, sessionSize);
  StoreBE64(base, out, (uint64_t(magic) << 32) | code);
  Address(base, out + 8, localHost);
  StoreBE32(base, out + 0x2c, code);
}
}  // namespace

// The original menu and session initializer query availability before socket creation.
// No profile, storage or external service is changed.
REX_EXTERN(__imp__sub_82570478);
REX_HOOK_RAW(sub_82570478) {
  if (ctx.r3.u32 == 0 &&
      (ctx.lr == 0x82541A70 || ctx.lr == 0x8253EF6C || ctx.lr == 0x824F4638))
    ctx.r3.u64 = 2;
  else __imp__sub_82570478(ctx, base);
}
REX_EXTERN(__imp__sub_82570488);
REX_HOOK_RAW(sub_82570488) {
  if (ctx.r3.u32 == 0 && ctx.r4.u32 == 0xfe && ctx.r5.u32 &&
      (ctx.lr == 0x824EEFAC || ctx.lr == 0x82541AD4)) {
    StoreBE32(base, ctx.r5.u32, 1);
    ctx.r3.u64 = 0;
  } else __imp__sub_82570488(ctx, base);
}

REX_EXTERN(__imp__sub_827CB030);
REX_HOOK_RAW(sub_827CB030) {
  if (!lan::Enabled()) return __imp__sub_827CB030(ctx, base);
  Address(base, ctx.r3.u32, linkState.self());
  ctx.r3.u64 = 4;
}
REX_EXTERN(__imp__sub_827CAF80);
REX_HOOK_RAW(sub_827CAF80) {
  if (!lan::Enabled()) return __imp__sub_827CAF80(ctx, base);
  StoreBE32(base, ctx.r5.u32, LoadBE32(base, ctx.r3.u32));
  ctx.r3.u64 = 0;
}
REX_EXTERN(__imp__sub_827CAF98);
REX_HOOK_RAW(sub_827CAF98) {
  if (!lan::Enabled()) return __imp__sub_827CAF98(ctx, base);
  Address(base, ctx.r4.u32, ctx.r3.u32 ? ctx.r3.u32 : linkState.self());
  ctx.r3.u64 = 0;
}

// The room editor verifies one UTF-16 string synchronously before it queues
// session creation. XLIVEBASE 0x5000C is absent on Android. Supply the packed
// result consumed by 82529EBC, leaving the original completion path intact.
namespace {
bool ValidRoomText(const uint8_t* base, uint32_t descriptor) {
  uint32_t units = LoadBE16(base, descriptor);
  uint32_t text = LoadBE32(base, descriptor + 2);
  // The editor reserves 17 units including NUL. An empty comment is valid.
  if (!text || units == 0 || units > 17 || LoadBE16(base, text + 2 * (units - 1))) return false;
  for (uint32_t i = 0; i + 1 < units; ++i) {
    uint16_t c = LoadBE16(base, text + i * 2);
    if (c < 0x20 || (c >= 0x7f && c <= 0x9f)) return false;
    if (c >= 0xd800 && c <= 0xdfff) {
      if (c >= 0xdc00 || ++i >= units - 1) return false;
      uint16_t low = LoadBE16(base, text + i * 2);
      if (low < 0xdc00 || low > 0xdfff) return false;
    }
  }
  return true;
}
}  // namespace

REX_EXTERN(__imp__sub_827CB4D0);
REX_HOOK_RAW(sub_827CB4D0) {
  if (!lan::Enabled() || ctx.lr != 0x82529E9C || ctx.r5.u32 != 1 ||
      !ctx.r6.u32 || ctx.r7.u32 != 10 || !ctx.r8.u32 || ctx.r9.u32)
    return __imp__sub_827CB4D0(ctx, base);

  const bool valid = ValidRoomText(base, ctx.r6.u32);
  const uint32_t result = ctx.r8.u32;
  StoreBE16(base, result, 1);
  StoreBE32(base, result + 2, result + 6);
  StoreBE32(base, result + 6, valid ? 0u : 0x80070057u);
  ctx.r3.u64 = 0;
  REXLOG_INFO("HCU LAN room text local validation valid={}", valid);
}

REX_EXTERN(__imp__sub_82541C70);
REX_HOOK_RAW(sub_82541C70) {
  const uint32_t manager = ctx.r3.u32;
  const bool local = lan::Enabled();
  __imp__sub_82541C70(ctx, base);
  if (local) {
    REXLOG_INFO("HCU LAN create procedure finished flags={:08X} errors={:08X}/{:08X}",
                LoadBE32(base, manager + 0x194), LoadBE32(base, manager + 0x34),
                LoadBE32(base, manager + 0x38));
  }
}

// Retain the runtime's guest handle for subsequent session operations, but
// keep the session itself local: XGI does not provide a real hosting service.
REX_EXTERN(__imp__XamSessionCreateHandle);
REX_EXTERN(__imp__sub_827CB758);
REX_HOOK_RAW(sub_827CB758) {
  if (!lan::Enabled()) return __imp__sub_827CB758(ctx, base);
  bool create = (ctx.r3.u32 & 1) != 0;
  uint32_t info = ctx.r8.u32, nonce = ctx.r7.u32, handle = ctx.r10.u32;
  if (!info || !nonce || !handle) {
    ctx.r3.u64 = 87;
    return;
  }
  auto& s = linkState;
  std::lock_guard lock(s.mutex);
  uint32_t id = create ? (arc4random() | 1u) : LoadBE32(base, info + 4);
  auto selected = std::find_if(s.results.begin(), s.results.end(),
                               [id](const Listing& item) { return item.id == id; });
  if (!create && selected == s.results.end()) {
    REXLOG_WARN("HCU LAN selected room no longer in search results");
    ctx.r3.u64 = 1168;
    return;
  }
  ctx.r3.u64 = handle;
  __imp__XamSessionCreateHandle(ctx, base);
  REXLOG_INFO("HCU LAN session create={} handle result={:08X}", create, ctx.r3.u32);
  if (ctx.r3.u32) return;
  s.resetSession();
  s.code = id;
  s.host = create;
  if (create) {
    Session(base, info, id);
  } else {
    s.peer = selected->endpoint;
    s.connected = true;
    s.last = Clock::now();
  }
  StoreBE64(base, nonce, LoadBE64(base, info));
}

REX_EXTERN(__imp__sub_827CAFB0);
REX_HOOK_RAW(sub_827CAFB0) {
  if (!lan::Enabled()) return __imp__sub_827CAFB0(ctx, base);
  auto& s = linkState;
  std::lock_guard lock(s.mutex);
  uint32_t size = ctx.r5.u32, data = ctx.r4.u32;
  if (!s.host || !data || size < 24 || size > limit) {
    REXLOG_WARN("HCU LAN invalid room metadata size={} host={}", size, bool(s.host));
    ctx.r3.u64 = 87;
    return;
  }
  s.room.assign(base + data, base + data + size);
  s.room[15] = 0;
  REXLOG_INFO("HCU LAN published {} bytes", size);
  ctx.r3.u64 = 0;
}
REX_EXTERN(__imp__sub_827CB9C8);
REX_HOOK_RAW(sub_827CB9C8) {
  if (lan::Enabled()) {
    std::lock_guard lock(linkState.mutex);
    linkState.resetSession();
  }
  __imp__sub_827CB9C8(ctx, base);
}

// Keep results, QoS records and room data in one title-owned allocation.
// The title uses the same index for the visible row and the session record.
REX_EXTERN(__imp__sub_827CBE78);
REX_HOOK_RAW(sub_827CBE78) {
  pendingQos = 0;
  if (!lan::Enabled()) return __imp__sub_827CBE78(ctx, base);
  uint32_t bytes = LoadBE32(base, ctx.r1.u32 + 0x54);
  uint32_t result = LoadBE32(base, ctx.r1.u32 + 0x5c);
  uint32_t capacity = LoadBE32(base, bytes);
  StoreBE32(base, bytes, searchSize);
  if (!result || capacity < searchSize) {
    ctx.r3.u64 = 122;
    return;
  }
  std::memset(base + result, 0, searchSize);
  ctx.r3.u64 = 0;
  auto& s = linkState;
  std::unique_lock lock(s.mutex);
  s.search(lock);
  uint32_t count = std::min<uint32_t>(s.results.size(), ctx.r5.u32);
  REXLOG_INFO("HCU LAN quick match results={}", count);
  if (!count) return;
  uint32_t item = result + 8;
  StoreBE32(base, result, count);
  StoreBE32(base, result + 4, item);
  pendingQos = item + resultSize * count;
  StoreBE32(base, pendingQos, count);
  uint32_t qos = pendingQos + 8, payload = qos + qosSize * count;
  for (uint32_t i = 0; i < count; ++i) {
    const auto& entry = s.results[i];
    Session(base, item, entry.id);
    StoreBE32(base, item + 0x3c, 1);
    StoreBE32(base, item + 0x44, 1);
    base[qos] = 3;
    StoreBE16(base, qos + 6, uint16_t(entry.data.size()));
    StoreBE32(base, qos + 8, payload);
    StoreBE16(base, qos + 0xe, 1);
    std::memcpy(base + payload, entry.data.data(), entry.data.size());
    payload += limit;
    item += resultSize;
    qos += qosSize;
  }
}
REX_EXTERN(__imp__sub_827CAFD0);
REX_HOOK_RAW(sub_827CAFD0) {
  if (!pendingQos || ctx.lr != 0x82542270) return __imp__sub_827CAFD0(ctx, base);
  uint32_t output = LoadBE32(base, ctx.r1.u32 + 0x6c);
  StoreBE32(base, output, pendingQos);
  pendingQos = 0;
  ctx.r3.u64 = 0;
}

// Only substitute the game's IPv4 VDP datagram socket. The original receiver
// blocks until data or shutdown. Other sockets still go to the runtime.
REX_EXTERN(__imp__sub_827CB108);
REX_HOOK_RAW(sub_827CB108) {
  if (ctx.r3.u32 != 2 || ctx.r4.u32 != 2 || ctx.r5.u32 != 254)
    return __imp__sub_827CB108(ctx, base);
  if (!linkState.start()) {
    ctx.r3.u64 = UINT32_MAX;
    return;
  }
  ctx.r3.u64 = vdp;
  REXLOG_INFO("HCU LAN game receiver opened");
}
REX_EXTERN(__imp__sub_827CB158);
REX_HOOK_RAW(sub_827CB158) {
  if (ctx.r3.u32 != vdp) return __imp__sub_827CB158(ctx, base);
  ctx.r3.u64 = 0;
}
REX_EXTERN(__imp__sub_827CB140);
REX_HOOK_RAW(sub_827CB140) {
  if (ctx.r3.u32 != vdp) return __imp__sub_827CB140(ctx, base);
  ctx.r3.u64 = 0;
}
REX_EXTERN(__imp__sub_827CB130);
REX_HOOK_RAW(sub_827CB130) {
  if (ctx.r3.u32 != vdp) return __imp__sub_827CB130(ctx, base);
  std::lock_guard lock(linkState.mutex);
  linkState.receiving = false;
  linkState.cv.notify_all();
  ctx.r3.u64 = 0;
}
REX_EXTERN(__imp__sub_827CB120);
REX_HOOK_RAW(sub_827CB120) {
  if (ctx.r3.u32 != vdp) return __imp__sub_827CB120(ctx, base);
  linkState.stop();
  ctx.r3.u64 = 0;
}
REX_EXTERN(__imp__sub_827CB1E8);
REX_HOOK_RAW(sub_827CB1E8) {
  if (ctx.r3.u32 != vdp) return __imp__sub_827CB1E8(ctx, base);
  auto& s = linkState;
  std::lock_guard lock(s.mutex);
  uint32_t size = ctx.r5.u32;
  // The title registers 127.0.0.1 as its own participant (8253F498).
  // Session events including 0850 must go back through the local receiver.
  uint32_t dest = LoadBE32(base, ctx.r7.u32 + 4);
  if (dest == 0x7f000001) {
    if (!s.receiving || size > limit || s.inbox.size() >= 128) {
      ctx.r3.u64 = UINT32_MAX;
      return;
    }
    auto data = base + ctx.r4.u32;
    s.inbox.push_back({dest, Bytes(data, data + size)});
    s.cv.notify_one();
    if (size >= 8 && LoadBE16(data, 6) == 0x850)
      REXLOG_INFO("HCU LAN local lobby initialization queued");
    ctx.r3.u64 = size;
    return;
  }
  bool ok = s.connected && s.transmit(s.peer, Game, s.code, s.cookie, base + ctx.r4.u32, size);
  if (ok && size >= 8) s.trace(true, LoadBE16(base, ctx.r4.u32 + 6), size);
  if (ok && ++s.tx == 1) REXLOG_INFO("HCU LAN first game send {} bytes", size);
  ctx.r3.u64 = ok ? size : UINT32_MAX;
}
REX_EXTERN(__imp__sub_827CB1B0);
REX_HOOK_RAW(sub_827CB1B0) {
  if (ctx.r3.u32 != vdp) return __imp__sub_827CB1B0(ctx, base);
  auto& s = linkState;
  std::unique_lock lock(s.mutex);
  s.cv.wait(lock, [&] { return !s.enabled || !s.receiving || !s.inbox.empty(); });
  ctx.r3.u64 = UINT32_MAX;
  if (!s.enabled || !s.receiving || s.inbox.empty()) return;
  auto [source, data] = std::move(s.inbox.front());
  s.inbox.pop_front();
  if (data.size() > ctx.r5.u32) return;
  if (source == 0x7f000001 && data.size() >= 8 && LoadBE16(data.data(), 6) == 0x850)
    REXLOG_INFO("HCU LAN local lobby initialization delivered");
  if (ctx.r5.u32 == limit) std::memset(base + ctx.r4.u32, 0, limit);
  std::memcpy(base + ctx.r4.u32, data.data(), data.size());
  uint32_t from = ctx.r7.u32;
  StoreBE16(base, from, 2);
  StoreBE16(base, from + 2, 1000);
  StoreBE32(base, from + 4, source);
  StoreBE32(base, ctx.r8.u32, 16);
  ctx.r3.u64 = data.size();
}

// Both installations can have the same offline profile. Only the title's LAN
// packet builders see these temporary name and XUID. All storage, stats and
// player enumeration calls continue to use the real guest profile.
namespace {
// The local player is registered before the title decides whether to host or
// search. Its identity must stay the same when it later publishes a room.
const uint64_t lanId = 0x0009000000000000ull | arc4random();
uint32_t NetworkNames(uint8_t* base) {
  uint32_t p = rex::system::kernel_memory()->SystemHeapAlloc(0x50);
  if (p) {
    std::memset(base + p, 0, 0x50);
    std::snprintf(reinterpret_cast<char*>(base + p + 0x30), 16, "LAN-%04X",
                  unsigned(lanId & 0xffff));
    StoreBE64(base, p + 0x40, lanId);
  }
  return p;
}
}  // namespace

REX_EXTERN(__imp__sub_824B9560);
REX_HOOK_RAW(sub_824B9560) {
  if (lan::Enabled()) {
    switch (uint32_t(ctx.lr)) {
      case 0x82540E64: case 0x82540E6C: case 0x82540FDC: case 0x82541008:
      case 0x82541120: case 0x82541150: case 0x82541BDC: case 0x82541BE4:
      case 0x82541DEC: case 0x82541DF4: case 0x82541E4C: case 0x82541E54:
      case 0x825425B4: case 0x8254261C: case 0x825427E0: case 0x82542820:
      case 0x82542A08: case 0x82542A10: {
        static const uint32_t names = NetworkNames(base);
        if (names) {
          ctx.r3.u64 = names;
          return;
        }
        break;
      }
    }
  }
  __imp__sub_824B9560(ctx, base);
}

REX_EXTERN(__imp__sub_825706B0);
REX_HOOK_RAW(sub_825706B0) {
  if (lan::Enabled() && ctx.lr >= 0x82540120 && ctx.lr <= 0x82542804 &&
      ctx.r3.u32 == 0 && ctx.r4.u32) {
    StoreBE64(base, ctx.r4.u32, lanId);
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_825706B0(ctx, base);
}

// The create-room screen copies the saved UTF-16 name on entry. When empty,
// 82525450 substitutes the offline account name. Seed it before that copy.
namespace {
constexpr uint32_t roomName = 0x82CB9980;
void RollRoomName(uint8_t* base, uint32_t menu) {
  constexpr char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
  char name[] = "Room0000";
  bool same;
  do {
    same = true;
    for (unsigned i = 4; i < 8; ++i) {
      name[i] = alphabet[arc4random_uniform(sizeof(alphabet) - 1)];
      same &= LoadBE16(base, roomName + i * 2) == uint16_t(name[i]);
    }
  } while (same);
  for (unsigned i = 0; i < sizeof(name); ++i) {
    StoreBE16(base, roomName + i * 2, name[i]);
    if (menu) StoreBE16(base, menu + 0x48 + i * 2, name[i]);
  }
  if (menu) {
    // 82526468 renders the narrow copy. The next screen validates the wide one.
    std::memcpy(base + menu + 0x6a, name, sizeof(name));
  }
  REXLOG_INFO("HCU LAN room name {}", name);
}
}  // namespace

REX_EXTERN(__imp__sub_82525F18);
REX_HOOK_RAW(sub_82525F18) {
  if (lan::Enabled()) RollRoomName(base, 0);
  __imp__sub_82525F18(ctx, base);
}

// Only the two directional queries in online_create_room.bin, row 1.
// The game handles auto-repeat itself and keeps the other rows unchanged.
REX_EXTERN(__imp__sub_8250E998);
REX_HOOK_RAW(sub_8250E998) {
  const bool direction = (ctx.lr == 0x82526748 && ctx.r5.u32 == 0x80) ||
                         (ctx.lr == 0x825268B8 && ctx.r5.u32 == 0x20);
  const uint32_t menu = direction && ctx.r29.u32 == 1 ? ctx.r31.u32 : 0;
  __imp__sub_8250E998(ctx, base);
  if (!menu || !ctx.r3.u32 || !lan::Enabled()) return;
  uint32_t editor = LoadBE32(base, menu + 0x40);
  if (!editor || LoadBE32(base, editor + 4) == 3) RollRoomName(base, menu);
}

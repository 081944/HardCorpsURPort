// SPDX-License-Identifier: GPL-2.0-only
// One private LAN peer. Only the paired endpoint can feed the guest receiver.
// Transport framing stays outside the original title's packets.
#include "lan.h"
#include "guest_memory.h"
#include <jni.h>
#include <rex/hook.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/logging.h>
#include <arpa/inet.h>
#include <poll.h>
#include <unistd.h>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Bytes = std::vector<uint8_t>;
using namespace hcu;
constexpr uint16_t port = 34872;
constexpr uint32_t magic = 0x48435501;
constexpr size_t header = 16, limit = 1024;
enum Kind : uint32_t { Hello = 1, Room, Game, Bye };
constexpr uint32_t localHost = 0x0a000001, localGuest = 0x0a000002;
bool Private(uint32_t ip) {
  return (ip >> 24) == 10 || (ip >> 20) == 0xac1 || (ip >> 16) == 0xc0a8;
}

struct Link {
  std::atomic<bool> enabled{false}, host{false};
  std::mutex mutex;
  std::condition_variable cv;
  int fd = -1;
  std::thread worker;
  sockaddr_in peer{};
  uint32_t code = 0, cookie = 0;
  bool connected = false, receiving = false;
  Clock::time_point last{};
  Bytes room;
  struct Packet { uint32_t source; Bytes bytes; };
  std::deque<Packet> inbox;
  unsigned tx = 0, rx = 0;
  bool joinedRequest = false, joinedReply = false;
  uint32_t sessionError = 0;

  void trace(bool outgoing, uint16_t type, size_t size) {
    if (type == 0x804 && outgoing != host) {
      if (!joinedRequest) REXLOG_INFO("HCU LAN join request outgoing={} bytes={}", outgoing, size);
      joinedRequest = true;
    }
    if (type == 0x805 && outgoing == host) {
      if (!joinedReply) REXLOG_INFO("HCU LAN join reply outgoing={} bytes={}", outgoing, size);
      joinedReply = true;
    }
  }
  uint32_t self() const { return host ? localHost : localGuest; }
  uint32_t other() const { return host ? localGuest : localHost; }

  // Caller holds mutex. Both directions use a single socket, including keepalive.
  bool send(Kind kind, const uint8_t* data = nullptr, size_t size = 0) {
    if (fd < 0 || !peer.sin_addr.s_addr || size > limit) return false;
    std::array<uint8_t, header + limit> buf;
    StoreBE32(buf.data(), 0, magic);
    StoreBE32(buf.data(), 4, kind);
    StoreBE32(buf.data(), 8, code);
    StoreBE32(buf.data(), 12, cookie);
    if (size) std::memcpy(buf.data() + header, data, size);
    return sendto(fd, buf.data(), header + size, MSG_DONTWAIT, (sockaddr*)&peer,
                  sizeof(peer)) == ssize_t(header + size);
  }

  void lost() {
    connected = false;
    joinedRequest = joinedReply = false;
    if (!host) room.clear();
    inbox.clear();
    if (host) peer = {};
    REXLOG_INFO("HCU LAN disconnected tx={} rx={}", tx, rx);
  }

  void receive() {
    uint8_t buf[header + limit + 1];
    sockaddr_in addr{};
    socklen_t len = sizeof(addr);
    auto n = recvfrom(fd, buf, sizeof(buf), MSG_DONTWAIT, (sockaddr*)&addr, &len);
    if (n < ssize_t(header) || n > ssize_t(header + limit) ||
        !Private(ntohl(addr.sin_addr.s_addr)) || addr.sin_port != htons(port) ||
        LoadBE32(buf, 0) != magic || LoadBE32(buf, 8) != code) return;
    uint32_t kind = LoadBE32(buf, 4), token = LoadBE32(buf, 12);
    if (host && !connected && kind == Hello && token && n == header) {
      peer = addr;
      cookie = token;
    }
    if (addr.sin_addr.s_addr != peer.sin_addr.s_addr || token != cookie) return;
    if ((host && kind == Hello && n == header) ||
        (!host && kind == Room && (n == header || n >= header + 24))) {
      if (!connected) REXLOG_INFO("HCU LAN paired role={}", host ? "host" : "guest");
      connected = true;
      last = Clock::now();
      if (host) send(Room, room.data(), room.size());
      else room.assign(buf + header, buf + n);
    } else if (connected && kind == Bye) {
      lost();
    } else if (connected && receiving && kind == Game && n >= header + 8 &&
               inbox.size() < 128 && LoadBE16(buf, 4 + header) + 2 <= n - ssize_t(header)) {
      const size_t size = size_t(n) - header;
      const uint16_t type = LoadBE16(buf, header + 6);
      if ((type == 0x804 && size != 0x58) || (type == 0x805 && size != 0x268)) return;
      trace(false, type, size);
      inbox.push_back({other(), Bytes(buf + header, buf + n)});
      ++rx;
      cv.notify_one();
    }
  }

  void loop() {
    auto next = Clock::now();
    while (enabled) {
      pollfd p{fd, POLLIN, 0};
      int result = poll(&p, 1, 80);
      std::lock_guard lock(mutex);
      if (!enabled) break;
      if (result > 0 && (p.revents & POLLIN)) receive();
      auto now = Clock::now();
      if (connected && now - last > 5s) lost();
      if (!host && now >= next) {
        send(Hello);
        next = now + 500ms;
      }
    }
  }

  // Start/stop are serialized by the Android UI thread.
  void stop() {
    {
      std::lock_guard lock(mutex);
      if (!enabled.exchange(false)) return;
      cv.notify_all();
    }
    if (worker.joinable()) worker.join();
    std::lock_guard lock(mutex);
    if (connected) send(Bye);
    close(fd);
    fd = -1;
    connected = receiving = false;
    room.clear();
    inbox.clear();
    tx = rx = sessionError = 0;
    joinedRequest = joinedReply = false;
  }

  bool start(uint32_t ip, uint32_t pin) {
    if ((ip && !Private(ip)) || pin < 100000 || pin > 999999 || enabled) return false;
    std::lock_guard lock(mutex);
    fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (bind(fd, (sockaddr*)&addr, sizeof(addr)) != 0) {
      close(fd);
      fd = -1;
      return false;
    }
    host = !ip;
    code = pin;
    cookie = arc4random() | 1u;
    peer = addr;
    peer.sin_addr.s_addr = htonl(ip);
    enabled = true;
    worker = std::thread([this] { loop(); });
    return true;
  }
};
// The guest and its receiver can outlive Activity teardown.
Link& linkState = *new Link;
}  // namespace

bool hcu::lan::Enabled() { return linkState.enabled.load(std::memory_order_relaxed); }

extern "C" JNIEXPORT jboolean JNICALL Java_com_hcu_port_LanDialog_start(
    JNIEnv*, jclass, jint ip, jint code) {
  return linkState.start(ip, code);
}
extern "C" JNIEXPORT void JNICALL Java_com_hcu_port_LanDialog_stop(JNIEnv*, jclass) {
  linkState.stop();
}
extern "C" JNIEXPORT jstring JNICALL Java_com_hcu_port_LanDialog_status(JNIEnv* env, jclass) {
  auto& s = linkState;
  std::lock_guard lock(s.mutex);
  if (!s.enabled) return nullptr;
  std::string msg = s.host ? "房主  ·  配对码 " : "加入端  ·  配对码 ";
  msg += std::to_string(s.code);
  if (s.connected) {
    char ip[INET_ADDRSTRLEN]{};
    inet_ntop(AF_INET, &s.peer.sin_addr, ip, sizeof(ip));
    msg += "\n已配对  ";
    msg += ip;
  } else {
    msg += s.host ? "\n等待另一台设备" : "\n正在连接，请核对地址和配对码";
  }
  if (s.sessionError) msg += "\n会话错误 " + std::to_string(s.sessionError) + "，请检查房主和加入端的选择";
  else if (s.joinedReply) msg += s.host ? "\n已回复加入请求" : "\n已收到房主回复";
  else if (s.joinedRequest) msg += s.host ? "\n已收到加入请求" : "\n已发送加入请求";
  else msg += s.room.empty() ? "\n原版房间尚未发布" : "\n已获取原版房间信息";
  msg += "\n游戏包  发送 " + std::to_string(s.tx) + "  接收 " + std::to_string(s.rx);
  msg += s.host ? "\n返回游戏，在原版联机菜单创建公开房间。"
                : "\n房主建好房间后，在原版联机菜单搜索并加入。";
  return env->NewStringUTF(msg.c_str());
}

namespace {
thread_local uint32_t pendingQos = 0;
constexpr uint32_t vdp = 0x48435532;
constexpr uint32_t sessionSize = 0x3c, resultSize = 0x5c, qosSize = 32;
constexpr uint32_t searchSize = 8 + resultSize + qosSize + limit;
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

// Only expose the local LAN user while explicitly paired or setting up a room.
// No profile, storage or external service is changed.
REX_EXTERN(__imp__sub_82570478);
REX_HOOK_RAW(sub_82570478) {
  if (lan::Enabled() && ctx.r3.u32 == 0 &&
      (ctx.lr == 0x82541A70 || ctx.lr == 0x8253EF6C || ctx.lr == 0x824F4638))
    ctx.r3.u64 = 2;
  else __imp__sub_82570478(ctx, base);
}
REX_EXTERN(__imp__sub_82570488);
REX_HOOK_RAW(sub_82570488) {
  if (lan::Enabled() && ctx.r3.u32 == 0 && ctx.r4.u32 == 0xfe && ctx.r5.u32) {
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

// Keep ReX's own handle lifecycle. Its session service does not fill the host
// info or nonce, which the original search and join paths copy by value.
REX_EXTERN(__imp__sub_827CB758);
REX_HOOK_RAW(sub_827CB758) {
  bool create = (ctx.r3.u32 & 1) != 0;
  uint32_t info = ctx.r8.u32, nonce = ctx.r7.u32;
  if (!lan::Enabled()) return __imp__sub_827CB758(ctx, base);
  if (create != linkState.host || !info || !nonce) {
    std::lock_guard lock(linkState.mutex);
    linkState.sessionError = 87;
    ctx.r3.u64 = 87;
    return;
  }
  __imp__sub_827CB758(ctx, base);
  REXLOG_INFO("HCU LAN session create={} result={:08X}", create, ctx.r3.u32);
  std::lock_guard lock(linkState.mutex);
  linkState.sessionError = ctx.r3.u32;
  linkState.joinedRequest = linkState.joinedReply = false;
  if (!ctx.r3.u32 && create) {
    Session(base, info, linkState.code);
    StoreBE64(base, nonce, LoadBE64(base, info));
  }
}

REX_EXTERN(__imp__sub_827CAFB0);
REX_HOOK_RAW(sub_827CAFB0) {
  if (!lan::Enabled()) return __imp__sub_827CAFB0(ctx, base);
  auto& s = linkState;
  std::lock_guard lock(s.mutex);
  uint32_t size = ctx.r5.u32, data = ctx.r4.u32;
  if (!s.host || !data || size < 24 || size > limit) {
    ctx.r3.u64 = 87;
    return;
  }
  s.room.assign(base + data, base + data + size);
  s.room[15] = 0;
  if (s.connected) s.send(Room, s.room.data(), size);
  REXLOG_INFO("HCU LAN published {} bytes", size);
  ctx.r3.u64 = 0;
}
REX_EXTERN(__imp__sub_827CB9C8);
REX_HOOK_RAW(sub_827CB9C8) {
  if (lan::Enabled() && linkState.host) {
    std::lock_guard lock(linkState.mutex);
    linkState.room.clear();
  }
  __imp__sub_827CB9C8(ctx, base);
}

// The title uses a two-pass search. Keep QoS in the tail of the title-owned
// results buffer so a room update cannot invalidate pointers during a lookup.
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
  std::lock_guard lock(s.mutex);
  bool found = !s.host && s.connected && s.room.size() >= 24;
  REXLOG_INFO("HCU LAN search results={}", int(found));
  if (!found) return;
  uint32_t item = result + 8, qos = item + resultSize;
  StoreBE32(base, result, 1);
  StoreBE32(base, result + 4, item);
  Session(base, item, s.code);
  StoreBE32(base, item + 0x3c, 1);
  StoreBE32(base, item + 0x44, 1);
  pendingQos = qos;
  StoreBE32(base, qos, 1);
  base[qos + 8] = 3;
  StoreBE16(base, qos + 0xe, uint16_t(s.room.size()));
  StoreBE32(base, qos + 0x10, qos + qosSize);
  StoreBE16(base, qos + 0x16, 1);
  std::memcpy(base + qos + qosSize, s.room.data(), s.room.size());
  base[qos + qosSize + 15] = 0;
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
  if (!lan::Enabled() || ctx.r3.u32 != 2 || ctx.r4.u32 != 2 || ctx.r5.u32 != 254)
    return __imp__sub_827CB108(ctx, base);
  std::lock_guard lock(linkState.mutex);
  linkState.receiving = true;
  linkState.inbox.clear();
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
  std::lock_guard lock(linkState.mutex);
  linkState.receiving = false;
  linkState.inbox.clear();
  linkState.cv.notify_all();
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
  bool ok = s.connected && s.send(Game, base + ctx.r4.u32, size);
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
// packet builders see these immutable name/XUID pairs. All storage, stats and
// player enumeration calls continue to use the real guest profile.
namespace {
constexpr uint64_t hostId = 0x0009000048435501ull, guestId = hostId + 1;
uint32_t NetworkNames(uint8_t* base) {
  uint32_t p = rex::system::kernel_memory()->SystemHeapAlloc(0xa0);
  if (p) {
    std::memset(base + p, 0, 0xa0);
    std::memcpy(base + p + 0x30, "LAN-1P", 6);
    std::memcpy(base + p + 0x80, "LAN-2P", 6);
    StoreBE64(base, p + 0x40, hostId);
    StoreBE64(base, p + 0x90, guestId);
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
          ctx.r3.u64 = names + (linkState.host ? 0 : 0x50);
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
    StoreBE64(base, ctx.r4.u32, linkState.host ? hostId : guestId);
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_825706B0(ctx, base);
}

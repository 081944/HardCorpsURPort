// SPDX-License-Identifier: GPL-2.0-only
// HCU 0.0.0.3. Only the guest thread touches session, actor and resource data.
#include <atomic>
#include <bit>
#include <chrono>
#include <jni.h>
#include "hcu_pch.h"
#include <rex/hook.h>
#include <rex/logging.h>
#include "guest_memory.h"
#include "lan.h"

REX_EXTERN(__imp__sub_824A1E00);
REX_EXTERN(__imp__sub_824040D8);
REX_EXTERN(__imp__sub_824FD920);
REX_EXTERN(__imp__sub_8246A8B0);
REX_EXTERN(__imp__sub_8242BBB8);
REX_EXTERN(__imp__sub_82427D38);
REX_EXTERN(__imp__sub_82427CA0);
REX_EXTERN(__imp__sub_8246AD88);
REX_EXTERN(__imp__sub_82483638);
REX_EXTERN(__imp__sub_8240E730);
REX_EXTERN(__imp__sub_8246D4F8);
REX_EXTERN(__imp__sub_8242CE98);
REX_EXTERN(__imp__sub_8242CF08);
REX_EXTERN(__imp__sub_8242A180);
REX_EXTERN(__imp__sub_82487160);

namespace {
using hcu::LoadBE32;
using hcu::StoreBE32;
constexpr uint32_t kSession = 0x82CB96B4, kRegistry = 0x82CB96CC;
constexpr uint32_t kIds = 0x82C25D08, kNames = 0x82C1E9F0;
constexpr int kCount = 5;
std::atomic<bool> visible{}, expanded{}, ready{};
std::atomic<int> active{-1}, request{-1};
std::atomic<int64_t> heartbeat{};

int64_t Now() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void Reset() {
  active = -1;
  request = -1;
  heartbeat = 0;
}

bool Solo(uint8_t* base, uint32_t session) {
  return !hcu::lan::Enabled() && session && LoadBE32(base, session + 0x34) && !LoadBE32(base, session + 0xbc) &&
         LoadBE32(base, session + 0x30) < kCount;
}

// Mirror the registry lookup in 82481CA0 without writing the live actor.
uint32_t Resource(PPCContext& call, uint8_t* base, int target) {
  auto invoke = [&](uint32_t object, uint32_t slot) -> uint32_t {
    if (!object) return 0;
    uint32_t method = LoadBE32(base, LoadBE32(base, object) + slot);
    if (method - REX_CODE_BASE >= REX_CODE_SIZE) return 0;
    auto fn = REX_LOOKUP_FUNC(base, method);
    if (!fn) return 0;
    call.r3.u64 = object;
    fn(call, base);
    return call.r3.u32;
  };
  uint32_t registry = LoadBE32(base, kRegistry);
  if (!registry) return 0;
  call.r4.u64 = kIds + 4 * target;
  uint32_t entry = invoke(LoadBE32(base, registry), 8);
  uint32_t archive = entry ? invoke(LoadBE32(base, entry), 4) : 0;
  if (!archive || LoadBE32(base, archive + 8) != 5) return 0;
  // GIRT, GIRA, GIDS, GIDC, GIRP. The loader has converted words to guest order.
  constexpr uint32_t tags[] = {0x54524947, 0x41524947, 0x53444947, 0x43444947, 0x50524947};
  uint32_t table = archive + LoadBE32(base, archive + 0x10);
  for (uint32_t tag : tags) {
    if (LoadBE32(base, table) != tag) return 0;
    uint32_t chunk = LoadBE32(base, table + 4);
    if (!chunk || !LoadBE32(base, archive + chunk + 0x10)) return 0;
    table += 16;
  }
  return archive;
}

bool Switch(PPCContext& ctx, uint8_t* base, uint32_t session, uint32_t player, int target) {
  PPCContext call = ctx;
  call.r1.u64 -= 0x100;
  uint32_t archive = Resource(call, base, target);
  if (!archive || archive == LoadBE32(base, player + 0xf8)) return false;
  uint32_t action = LoadBE32(base, player + 0x11c);
  uint32_t life = LoadBE32(base, player + 0x1038);
  uint32_t stock = LoadBE32(base, player + 0x10e0);
  uint32_t position[3];
  for (int i = 0; i < 3; i++) position[i] = LoadBE32(base, player + 0xfc + i * 4);
  auto run = [&](PPCFunc* fn, uint32_t arg = 0) {
    call.r3.u64 = player;
    call.r4.u64 = arg;
    fn(call, base);
  };
  // The first two destructors in 8240C500 own script VMs and animation tracks.
  // Keep the actor itself registered, including its input and scene links.
  call.r3.u64 = player + 0xfe4;
  call.r4.u64 = player;
  __imp__sub_8242BBB8(call, base);
  run(__imp__sub_82427D38);
  run(__imp__sub_82427CA0);
  base[player + 0xfec] = 0;
  StoreBE32(base, player + 0xff0, 0);
  StoreBE32(base, session + 0x30, target);
  StoreBE32(base, player + 0x190, LoadBE32(base, kIds + target * 4));
  StoreBE32(base, player + 0x11ac, LoadBE32(base, kNames + target * 4));
  StoreBE32(base, player + 0xf8, archive);
  run(__imp__sub_8246AD88);
  run(__imp__sub_82483638);
  run(__imp__sub_8240E730, base[session + 0xa9]);
  run(__imp__sub_8246D4F8);
  uint32_t script = LoadBE32(base, player + 0xfe4);
  if (uint32_t init = LoadBE32(base, script + 0x18)) run(__imp__sub_8242CE98, init);
  if (uint32_t start = LoadBE32(base, script + 0x20)) run(__imp__sub_8242CF08, start);
  run(__imp__sub_8242A180, action);
  run(__imp__sub_82487160);
  for (int i = 0; i < 3; i++) StoreBE32(base, player + 0xfc + i * 4, position[i]);
  StoreBE32(base, player + 0x1038, life);
  StoreBE32(base, player + 0x10e0, stock);
  return true;
}
}  // namespace

REX_HOOK_RAW(sub_824A1E00) {
  if (ctx.r4.u32 == 1) {
    Reset();
    ready = false;
    expanded = visible && !hcu::lan::Enabled() && ctx.r5.u32 == 40 * 1024 * 1024;
    if (expanded) ctx.r5.u64 = 104 * 1024 * 1024;
  }
  __imp__sub_824A1E00(ctx, base);
}

REX_HOOK_RAW(sub_824040D8) {
  Reset();
  ready = false;
  uint32_t self = ctx.r3.u32;
  __imp__sub_824040D8(ctx, base);
  if (!expanded || !visible || !Solo(base, LoadBE32(base, kSession))) return;
  uint32_t list = LoadBE32(base, self + 4);
  PPCContext call = ctx;
  call.r1.u64 -= 0x100;
  // Use the title's vector append so it retains ownership across reallocations.
  for (int i = 0; i < kCount; i++) {
    uint32_t id = kIds + 4 * i;
    uint32_t it = LoadBE32(base, list), end = LoadBE32(base, list + 4);
    while (it < end && LoadBE32(base, it) != LoadBE32(base, id)) it += 4;
    if (it != end) continue;
    call.r3.u64 = list;
    call.r4.u64 = id;
    __imp__sub_824FD920(call, base);
  }
  ready = true;
  REXLOG_INFO("HCU character switch: five characters requested for stage");
}

REX_HOOK_RAW(sub_8246A8B0) {
  uint32_t player = ctx.r3.u32;
  if (visible && LoadBE32(base, player) == 0x823B3688 && !base[player + 0x129]) {
    uint32_t session = LoadBE32(base, kSession);
    int index = Solo(base, session) ? int(LoadBE32(base, session + 0x30)) : -1;
    if (index < 0 || LoadBE32(base, player + 0x190) != LoadBE32(base, kIds + 4 * index) ||
        !(std::bit_cast<float>(LoadBE32(base, player + 0x1038)) > 0.f)) {
      Reset();
    } else {
      int64_t now = Now();
      if (now - heartbeat > 500 || active != index) request = -1;
      // BH/CL/HD have 241 actions. Never carry a request past an extra HT/LV
      // action, a respawn, or an interruption in the player update callback.
      if (LoadBE32(base, player + 0x11c) >= 241) {
        active = -5;
        request = -1;
      } else {
        int queued = request.load();
        if (queued >= 0 && queued / kCount == index && ready) {
          int target = queued % kCount;
          bool ok = Switch(ctx, base, session, player, target);
          REXLOG_INFO("HCU character switch {} -> {}: {}", index, target,
                      ok ? "bound" : "missing resource");
          if (ok) index = target;
          else ready = false;
          active = index;
          request = -1;
        } else {
          active = index;
        }
      }
      heartbeat = now;
    }
  }
  __imp__sub_8246A8B0(ctx, base);
}

extern "C" JNIEXPORT void JNICALL Java_com_hcu_port_CharacterBar_nativePanel(
    JNIEnv*, jclass, jboolean shown) {
  visible = shown;
  Reset();
}

extern "C" JNIEXPORT jint JNICALL Java_com_hcu_port_CharacterBar_nativeState(
    JNIEnv*, jclass, jboolean paused) {
  if (hcu::lan::Enabled()) {
    request = -1;
    return -6;
  }
  if (paused || Now() - heartbeat > 500) {
    request = -1;
    return paused ? -4 : -1;
  }
  if (!ready) return -3;
  return request >= 0 ? -2 : active.load();
}

extern "C" JNIEXPORT jboolean JNICALL Java_com_hcu_port_CharacterBar_nativeRequest(
    JNIEnv*, jclass, jint from, jint to) {
  int empty = -1;
  return visible && ready && from >= 0 && from == active && to >= 0 && to < kCount &&
         from != to && Now() - heartbeat <= 500 &&
         request.compare_exchange_strong(empty, from * kCount + to);
}

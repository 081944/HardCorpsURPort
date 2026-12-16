// SPDX-License-Identifier: GPL-2.0-only
// HCU 0.0.0.3. Only the guest thread touches session, actor and resource data.
#include <atomic>
#include <bit>
#include <chrono>
#include <vector>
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
REX_EXTERN(__imp__sub_82429B18);
REX_EXTERN(__imp__sub_82483638);
REX_EXTERN(__imp__sub_8240E730);
REX_EXTERN(__imp__sub_8240CD60);
REX_EXTERN(__imp__sub_8240CD30);
REX_EXTERN(__imp__sub_8240CCD0);
REX_EXTERN(__imp__sub_8240CCF8);
REX_EXTERN(__imp__sub_8246D4F8);
REX_EXTERN(__imp__sub_824738A0);
REX_EXTERN(__imp__sub_82473BC0);
REX_EXTERN(__imp__sub_82473D48);
REX_EXTERN(__imp__sub_8242CE00);
REX_EXTERN(__imp__sub_8242CE98);
REX_EXTERN(__imp__sub_8242CF08);
REX_EXTERN(__imp__sub_8242A180);
REX_EXTERN(__imp__sub_82487160);
REX_EXTERN(__imp__sub_8248B308);
REX_EXTERN(__imp__sub_824881D8);
REX_EXTERN(__imp__sub_8240BE30);
REX_EXTERN(__imp__sub_825172D0);
REX_EXTERN(__imp__sub_82517A70);
REX_EXTERN(__imp__sub_8251A350);
REX_EXTERN(__imp__sub_8251A3C0);
REX_EXTERN(__imp__sub_825238D0);
REX_EXTERN(__imp__sub_825049F8);

extern "C" void hcu_android_set_local_player(uint32_t player);
extern "C" void hcu_android_on_player_damage();

namespace {
using hcu::LoadBE32;
using hcu::StoreBE32;
constexpr uint32_t kSession = 0x82CB96B4, kRegistry = 0x82CB96CC, kSaveData = 0x82CB96FC;
constexpr uint32_t kUiManager = 0x82CB974C, kHudSlots = 0x82CB9768, kSoundMgr = 0x82CB9708;
constexpr uint32_t kSoundBankTable = 0x82C248D0;
constexpr uint32_t kVoiceBankFirst = 13, kVoiceBankLast = 17;
constexpr uint16_t kSelectVoiceCues[5] = {348, 413, 477, 542, 604};
constexpr uint32_t kCockpitNames[2] = {0x823C9B44, 0x823C9B50};  // "p1_cockpit", "p2_cockpit"
constexpr uint32_t kCockpitDefFile = 0x823C9B5C, kCockpitHtFile = 0x823C9B6C;
constexpr uint32_t kIds = 0x82C25D08, kNames = 0x82C1E9F0;
constexpr int kCount = 5;
constexpr int kColorCount = 7;
constexpr uint8_t kOpState = 3;

std::atomic<bool> visible{true}, expanded{}, ready{};
std::atomic<int> active{-1}, request{-1};
std::atomic<int> activeColor{-1}, colorRequest{-1};
std::atomic<int> activeSlot{0};
std::atomic<int64_t> heartbeat{};
uint32_t hudSlots[2] = {0, 0};

// Instant desired-state LAN sync (no fragile tick-offset matching).
uint32_t localSyncSeq = 0;
uint32_t lastRemoteSeq[2] = {0, 0};
int remoteDesiredChar[2] = {-1, -1};
int remoteDesiredColor[2] = {-1, -1};
int64_t lastSyncSendMs = 0;
int burstRemaining = 0;

// Local player damage tracking for Android haptic feedback.
uint32_t trackedLocalPlayer = 0;
float trackedLife = -1.f;
uint32_t trackedStock = 0;

uint32_t SlotBase(uint32_t session, int slot) {
  return session + 0x30u + uint32_t(slot) * 0x88u;
}

uint64_t LoadBE64(const uint8_t* base, uint32_t addr) {
  return (uint64_t(LoadBE32(base, addr)) << 32) | LoadBE32(base, addr + 4);
}
void StoreBE64(uint8_t* base, uint32_t addr, uint64_t value) {
  StoreBE32(base, addr, uint32_t(value >> 32));
  StoreBE32(base, addr + 4, uint32_t(value));
}

int64_t Now() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void Reset() {
  active = -1;
  request = -1;
  activeColor = -1;
  colorRequest = -1;
  heartbeat = 0;
  hudSlots[0] = 0;
  hudSlots[1] = 0;
  localSyncSeq = 0;
  lastRemoteSeq[0] = lastRemoteSeq[1] = 0;
  remoteDesiredChar[0] = remoteDesiredChar[1] = -1;
  remoteDesiredColor[0] = remoteDesiredColor[1] = -1;
  lastSyncSendMs = 0;
  burstRemaining = 0;
  trackedLocalPlayer = 0;
  trackedLife = -1.f;
  trackedStock = 0;
  hcu_android_set_local_player(0);
  hcu::lan::ClearSync();
}

bool SlotActive(uint8_t* base, uint32_t session, int slot) {
  if (!session || (slot != 0 && slot != 1)) return false;
  uint32_t sb = SlotBase(session, slot);
  return LoadBE32(base, sb + 0x04) != 0 && LoadBE32(base, sb) < kCount;
}

bool CanPreloadSession(uint8_t* base, uint32_t session) {
  return session && (SlotActive(base, session, 0) || SlotActive(base, session, 1));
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

void RebuildHud(PPCContext& call, uint8_t* base, uint32_t player, int slot, int target) {
  uint32_t uiMgr = LoadBE32(base, kUiManager);
  if (!uiMgr || (slot != 0 && slot != 1)) return;
  if (hudSlots[slot]) {
    base[hudSlots[slot] + 4] = 1;
    hudSlots[slot] = 0;
  }
  uint32_t cockpitName = kCockpitNames[slot];
  call.r3.u64 = uiMgr;
  call.r4.u64 = cockpitName;
  __imp__sub_825172D0(call, base);

  call.r3.u64 = uiMgr;
  call.r4.u64 = (target == 3) ? kCockpitHtFile : kCockpitDefFile;
  call.r5.u64 = cockpitName;
  call.r6.u64 = 1;
  call.r7.u64 = uint32_t(target);
  __imp__sub_82517A70(call, base);
  if (uint32_t layout = call.r3.u32) base[layout + 5] = 0;

  call.r3.u64 = player;
  call.r4.u64 = uint32_t(slot);
  if (target == 3) __imp__sub_8251A3C0(call, base);
  else __imp__sub_8251A350(call, base);
  uint32_t newHud = call.r3.u32;
  if (!newHud) return;
  uint32_t vtable = LoadBE32(base, uiMgr);
  uint32_t regFnAddr = vtable ? LoadBE32(base, vtable + 4) : 0;
  if (regFnAddr - REX_CODE_BASE < REX_CODE_SIZE) {
    if (auto fn = REX_LOOKUP_FUNC(base, regFnAddr)) {
      call.r3.u64 = uiMgr;
      call.r4.u64 = newHud;
      call.r5.u64 = 1;
      fn(call, base);
      hudSlots[slot] = newHud;
    }
  }
}

void DestroyAttachedChildren(PPCContext& call, uint8_t* base, uint32_t player) {
  auto callV = [&](uint32_t obj, uint32_t slot) -> uint32_t {
    if (!obj) return 0;
    uint32_t vt = LoadBE32(base, obj);
    uint32_t fnAddr = vt ? LoadBE32(base, vt + slot) : 0;
    if (fnAddr - REX_CODE_BASE >= REX_CODE_SIZE) return 0;
    auto fn = REX_LOOKUP_FUNC(base, fnAddr);
    if (!fn) return 0;
    call.r3.u64 = obj;
    fn(call, base);
    return call.r3.u32;
  };
  uint32_t child = callV(player, 464);
  for (int guard = 0; child && guard < 32; ++guard) {
    uint32_t next = callV(child, 480);
    callV(child, 100);  // Actor::Destroy (unregisters child actor from scene)
    child = next;
  }
  call.r3.u64 = player;
  __imp__sub_824881D8(call, base);  // detach child list pointers
  call.r3.u64 = player;
  __imp__sub_8248B308(call, base);  // destroy attached particle/script effects
}

bool ApplyColor(PPCContext& ctx, uint8_t* base, uint32_t session, uint32_t player, int slot, int color) {
  if (color < 0 || color >= kColorCount) return false;
  if (!LoadBE32(base, player + 0x1184)) return false;
  uint32_t sb = SlotBase(session, slot);
  base[sb + 0x79] = uint8_t(color);
  PPCContext call = ctx;
  call.r1.u64 -= 0x100;
  call.r3.u64 = player;
  call.r4.u64 = uint32_t(color);
  __imp__sub_8240E730(call, base);
  return true;
}

bool Switch(PPCContext& ctx, uint8_t* base, uint32_t session, uint32_t player, int slot, int target) {
  PPCContext call = ctx;
  call.r1.u64 -= 0x100;
  uint32_t archive = Resource(call, base, target);
  if (!archive || archive == LoadBE32(base, player + 0xf8)) return false;
  uint32_t sb = SlotBase(session, slot);
  int oldTarget = int(LoadBE32(base, sb));
  uint32_t action = LoadBE32(base, player + 0x11c);
  uint8_t facing = base[player + 0x128];
  float oldLife = std::bit_cast<float>(LoadBE32(base, player + 0x1038));
  float oldMaxLife = std::bit_cast<float>(LoadBE32(base, player + 0x103c));
  uint32_t stock = LoadBE32(base, player + 0x10e0);
  uint8_t usedAirDash = base[player + 0x119d];
  uint8_t usedAirJump = base[player + 0x119f];
  uint32_t position[3];
  for (int i = 0; i < 3; i++) position[i] = LoadBE32(base, player + 0xfc + i * 4);
  auto run = [&](PPCFunc* fn, uint32_t arg = 0) {
    call.r3.u64 = player;
    call.r4.u64 = arg;
    fn(call, base);
  };
  // Destroy character-owned child actors (e.g. hair/ponytail/scarf) and effects.
  DestroyAttachedChildren(call, base, player);
  // The first two destructors in 8240C500 own script VMs and animation tracks.
  // Keep the actor itself registered, including its input and scene links.
  call.r3.u64 = player + 0xfe4;
  call.r4.u64 = player;
  __imp__sub_8242BBB8(call, base);
  run(__imp__sub_82427D38);
  run(__imp__sub_82427CA0);
  base[player + 0xfec] = 0;
  StoreBE32(base, player + 0xff0, 0);
  // Reset rotation, angular velocity, pivot, and slope-align flag to prevent
  // stale jump/flip transforms from carrying over to the new character.
  for (uint32_t off : {0xc4u, 0xc8u, 0xccu, 0x134u, 0x138u, 0x13cu, 0x140u, 0x144u, 0x154u}) {
    StoreBE32(base, player + off, 0);
  }

  // Sync Rising Mode 67-byte upgrade table and Rising Points (offline solo Rising Mode only).
  uint32_t modeFlags = LoadBE32(base, session + 0x18);
  if (!hcu::lan::Enabled() && slot == 0 && (modeFlags & 0x10001u) == 1u) {
    if (uint32_t saveData = LoadBE32(base, kSaveData)) {
      if (oldTarget >= 0 && oldTarget < kCount) {
        uint64_t liveRp = LoadBE64(base, player + 0x10f0);
        StoreBE64(base, saveData + (oldTarget + 101) * 8, liveRp);
      }
      uint64_t newRp = LoadBE64(base, saveData + (target + 101) * 8);
      StoreBE64(base, sb + 0x18, newRp);
      StoreBE64(base, player + 0x10f0, newRp);
      uint32_t src = saveData + 466 + uint32_t(target) * 67;
      for (uint32_t i = 0; i < 67; ++i) {
        base[sb + 0x34 + i] = (base[src + i] == 1) ? 1 : 0;
      }
    }
  }

  StoreBE32(base, sb, target);
  StoreBE32(base, player + 0x190, LoadBE32(base, kIds + target * 4));
  StoreBE32(base, player + 0x11ac, LoadBE32(base, kNames + target * 4));
  StoreBE32(base, player + 0xf8, archive);
  run(__imp__sub_8246AD88);
  run(__imp__sub_82429B18);
  run(__imp__sub_82483638);
  uint8_t color = base[sb + 0x79];
  if (color >= kColorCount) color = 0;
  run(__imp__sub_8240E730, color);

  // Clear per-character ability bitmask, flags and air-action counters before init/start.
  StoreBE32(base, player + 0x1174, 0);
  StoreBE32(base, player + 0x1178, 0);
  StoreBE32(base, player + 0x117c, 0);
  base[player + 0x119c] = 0;
  base[player + 0x119d] = 0;
  base[player + 0x119e] = 0;
  base[player + 0x119f] = 0;
  run(__imp__sub_8240CD60, 0xFFFFFFFFu);
  run(__imp__sub_8246D4F8);
  run(__imp__sub_8240CD30);
  if (oldTarget == 3 || target == 3) {
    base[player + 0x10fb] = 0;
    StoreBE32(base, player + 0x1100, 0);
    StoreBE32(base, player + 0x1104, 0);
    StoreBE32(base, player + 0x1108, 0);
    StoreBE32(base, player + 0x110c, 0);
  }

  uint32_t script = LoadBE32(base, player + 0xfe4);
  if (uint32_t init = LoadBE32(base, script + 0x18)) run(__imp__sub_8242CE98, init);
  if (uint32_t start = LoadBE32(base, script + 0x20)) run(__imp__sub_8242CF08, start);

  // Apply per-character Rising Mode / Arcade Mode spawn upgrades (mirroring sub_8246C4A0):
  // max HP (upgrades 22..28), weapon/sword levels (46..50, 60..65), triple jump (40), double air dash (41).
  run(__imp__sub_82473BC0);
  run(__imp__sub_82473D48);
  run(__imp__sub_824738A0, 40);
  if (call.r3.s32 != 0) run(__imp__sub_8240CCF8, uint32_t(base[player + 0x119e] + 1));
  run(__imp__sub_824738A0, 41);
  if (call.r3.s32 != 0) run(__imp__sub_8240CCD0, uint32_t(base[player + 0x119c] + 1));

  run(__imp__sub_8242A180, action);
  run(__imp__sub_82487160);
  run(__imp__sub_8240BE30, facing);

  for (int i = 0; i < 3; i++) StoreBE32(base, player + 0xfc + i * 4, position[i]);
  float newMaxLife = std::bit_cast<float>(LoadBE32(base, player + 0x103c));
  float finalLife = (oldMaxLife > 0.f && oldLife >= oldMaxLife - 0.01f)
                        ? newMaxLife
                        : (oldLife < newMaxLife ? oldLife : newMaxLife);
  if (finalLife <= 0.f && newMaxLife > 0.f) finalLife = 1.f;
  StoreBE32(base, player + 0x1038, std::bit_cast<uint32_t>(finalLife));
  StoreBE32(base, player + 0x10e0, stock);
  if (usedAirDash < base[player + 0x119c]) base[player + 0x119d] = usedAirDash;
  else base[player + 0x119d] = base[player + 0x119c];
  if (usedAirJump < base[player + 0x119e]) base[player + 0x119f] = usedAirJump;
  else base[player + 0x119f] = base[player + 0x119e];

  RebuildHud(call, base, player, slot, target);

  // Play the character's official deploy/select voice line from Voice_Common.
  if (uint32_t soundMgr = LoadBE32(base, kSoundMgr)) {
    uint32_t vt = LoadBE32(base, soundMgr);
    uint32_t playAddr = vt ? LoadBE32(base, vt + 24) : 0;
    if (playAddr - REX_CODE_BASE < REX_CODE_SIZE) {
      if (auto playFn = REX_LOOKUP_FUNC(base, playAddr)) {
        uint32_t req = call.r1.u32 + 0x60;
        call.r3.u64 = req;
        call.r4.u64 = kSelectVoiceCues[target];
        call.r5.u64 = 0;
        call.r7.u64 = uint32_t(107 + slot);
        call.f1.f64 = 1.0;
        __imp__sub_8242CE00(call, base);
        uint32_t built = call.r3.u32;
        StoreBE32(base, built + 16, 4);  // Voice category
        call.r3.u64 = soundMgr;
        call.r4.u64 = built;
        call.r5.u64 = 0;
        playFn(call, base);
      }
    }
  }
  return true;
}

void DrainLanSync() {
  hcu::lan::SyncEvent ev;
  while (hcu::lan::PollSync(ev)) {
    if (ev.slot <= 1 && ev.op == kOpState && ev.seq >= lastRemoteSeq[ev.slot]) {
      lastRemoteSeq[ev.slot] = ev.seq;
      if (ev.char_idx < kCount) remoteDesiredChar[ev.slot] = int(ev.char_idx);
      if (ev.color_idx < kColorCount) remoteDesiredColor[ev.slot] = int(ev.color_idx);
    }
  }
}

void BroadcastLocalState(int slot, int charIdx, int colorIdx, bool burst) {
  if (!hcu::lan::Connected()) return;
  if (burst) {
    ++localSyncSeq;
    burstRemaining = 3;
  }
  hcu::lan::SyncEvent ev;
  ev.seq = localSyncSeq;
  ev.slot = uint8_t(slot);
  ev.op = kOpState;
  ev.char_idx = (charIdx >= 0 && charIdx < kCount) ? uint8_t(charIdx) : 0xff;
  ev.color_idx = (colorIdx >= 0 && colorIdx < kColorCount) ? uint8_t(colorIdx) : 0xff;
  hcu::lan::SendSync(ev);
  lastSyncSendMs = Now();
}
}  // namespace

REX_HOOK_RAW(sub_8251A350) {
  uint32_t slot = ctx.r4.u32;
  __imp__sub_8251A350(ctx, base);
  if (slot < 2 && ctx.r3.u32) hudSlots[slot] = ctx.r3.u32;
}

REX_HOOK_RAW(sub_8251A3C0) {
  uint32_t slot = ctx.r4.u32;
  __imp__sub_8251A3C0(ctx, base);
  if (slot < 2 && ctx.r3.u32) hudSlots[slot] = ctx.r3.u32;
}

REX_HOOK_RAW(sub_825238D0) {
  uint32_t self = ctx.r3.u32;
  uint32_t cur0 = LoadBE32(base, kHudSlots);
  uint32_t cur1 = LoadBE32(base, kHudSlots + 4);
  __imp__sub_825238D0(ctx, base);
  if (cur0 && cur0 != self) StoreBE32(base, kHudSlots, cur0);
  if (cur1 && cur1 != self) StoreBE32(base, kHudSlots + 4, cur1);
  if (hudSlots[0] == self) hudSlots[0] = 0;
  if (hudSlots[1] == self) hudSlots[1] = 0;
}

REX_HOOK_RAW(sub_825049F8) {
  uint32_t mgr = ctx.r3.u32;
  uint32_t bankId = ctx.r4.u32;
  uint32_t flags = ctx.r6.u32;
  uint32_t userParam = ctx.r7.u32;
  __imp__sub_825049F8(ctx, base);
  if (!expanded || (!visible && !hcu::lan::Enabled())) return;
  if (bankId < kVoiceBankFirst || bankId > kVoiceBankLast) return;
  if (!mgr || !LoadBE32(base, mgr + 3856)) return;
  uint32_t banksBegin = LoadBE32(base, mgr + 3840);
  uint32_t banksEnd = LoadBE32(base, mgr + 3844);
  if (!banksBegin || banksEnd <= banksBegin) return;
  uint32_t bankCount = (banksEnd - banksBegin) / 4;
  int loaded = 0;
  for (uint32_t id = kVoiceBankFirst; id <= kVoiceBankLast; ++id) {
    if (id == bankId || id >= bankCount) continue;
    if (LoadBE32(base, banksBegin + id * 4) != 0) continue;
    uint32_t pathPtr = LoadBE32(base, kSoundBankTable + (id - 1) * 12 + 8);
    if (!pathPtr) continue;
    PPCContext call = ctx;
    call.r3.u64 = mgr;
    call.r4.u64 = id;
    call.r5.u64 = pathPtr;
    call.r6.u64 = flags;
    call.r7.u64 = userParam;
    call.r8.u64 = 0;  // force_reload = false
    __imp__sub_825049F8(call, base);
    uint32_t bankObj = LoadBE32(base, banksBegin + id * 4);
    if (bankObj && (LoadBE32(base, bankObj + 8) || LoadBE32(base, bankObj + 12))) {
      ++loaded;
    }
  }
  if (loaded > 0) {
    REXLOG_INFO("HCU preloaded {} extra character voice banks (trigger={}, flags=0x{:x}, pool={}B)",
                loaded, bankId, flags, LoadBE32(base, mgr + 3864));
  }
}

REX_HOOK_RAW(sub_824A1E00) {
  if (ctx.r4.u32 == 1) {
    Reset();
    ready = false;
    expanded = (visible || hcu::lan::Enabled()) && ctx.r5.u32 == 40 * 1024 * 1024;
    if (expanded) ctx.r5.u64 = 104 * 1024 * 1024;
  }
  __imp__sub_824A1E00(ctx, base);
}

REX_HOOK_RAW(sub_824040D8) {
  Reset();
  ready = false;
  uint32_t self = ctx.r3.u32;
  __imp__sub_824040D8(ctx, base);
  if (!expanded || (!visible && !hcu::lan::Enabled()) || !CanPreloadSession(base, LoadBE32(base, kSession))) return;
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
  REXLOG_INFO("HCU character switch: five characters requested for stage (lan={})", hcu::lan::Enabled());
}

REX_HOOK_RAW(sub_8246A8B0) {
  uint32_t player = ctx.r3.u32;
  if (LoadBE32(base, player) == 0x823B3688) {
    int slot = int(base[player + 0x129]);
    if (slot == 0 || slot == 1) {
      const bool lanMode = hcu::lan::Enabled();
      const bool lanConnected = lanMode && hcu::lan::Connected();
      const int localSlot = lanMode ? (hcu::lan::IsHost() ? 0 : 1) : 0;

      if (lanMode) DrainLanSync();

      uint32_t session = LoadBE32(base, kSession);
      bool validSlot = SlotActive(base, session, slot);
      int index = validSlot ? int(LoadBE32(base, SlotBase(session, slot))) : -1;
      bool alive = validSlot && index >= 0 && index < kCount &&
                   LoadBE32(base, player + 0x190) == LoadBE32(base, kIds + 4 * index) &&
                   (std::bit_cast<float>(LoadBE32(base, player + 0x1038)) > 0.f);

      if (slot == localSlot) {
        hcu_android_set_local_player(alive ? player : 0);
        if (validSlot) {
          float curLife = std::bit_cast<float>(LoadBE32(base, player + 0x1038));
          uint32_t curStock = LoadBE32(base, player + 0x10e0);
          if (player == trackedLocalPlayer && trackedLife >= 0.f) {
            if (curLife < trackedLife - 0.01f || curStock < trackedStock) {
              hcu_android_on_player_damage();
            }
          }
          trackedLocalPlayer = player;
          trackedLife = curLife;
          trackedStock = curStock;
        }
      }

      // Apply remote peer's desired character & color immediately when alive and safe.
      if (lanMode && slot != localSlot && alive) {
        int wantChar = remoteDesiredChar[slot];
        if (wantChar >= 0 && wantChar < kCount && wantChar != index && ready &&
            LoadBE32(base, player + 0x11c) < 241) {
          bool ok = Switch(ctx, base, session, player, slot, wantChar);
          REXLOG_INFO("HCU LAN remote switch slot={} {} -> {}: {}", slot, index, wantChar,
                      ok ? "ok" : "missing");
          if (ok) index = wantChar;
        }
        int wantColor = remoteDesiredColor[slot];
        if (wantColor >= 0 && wantColor < kColorCount) {
          int curColor = int(base[player + 0x118c]);
          if (curColor != wantColor) {
            if (ApplyColor(ctx, base, session, player, slot, wantColor)) {
              REXLOG_INFO("HCU LAN remote color slot={} -> {}", slot, wantColor);
            }
          }
        }
      }

      // Update local UI state and accept local requests on this device's slot
      // (1P in solo and local 2P co-op; 1P for LAN host, 2P for LAN guest).
      if (visible && slot == localSlot) {
        activeSlot = localSlot;
        if (!alive) {
          active = -1;
          activeColor = -1;
          request = -1;
          colorRequest = -1;
          heartbeat = 0;
        } else {
          int64_t now = Now();
          if (now - heartbeat > 500 || active != index) request = -1;
          int curColor = int(base[player + 0x118c]);
          if (curColor < 0 || curColor >= kColorCount) curColor = int(base[SlotBase(session, slot) + 0x79]);
          if (curColor < 0 || curColor >= kColorCount) curColor = 0;

          bool changed = false;
          // Handle pending local color switch request immediately.
          int qColor = colorRequest.exchange(-1);
          if (qColor >= 0 && qColor < kColorCount && qColor != curColor) {
            if (ApplyColor(ctx, base, session, player, slot, qColor)) {
              curColor = qColor;
              changed = true;
            }
          }
          activeColor = curColor;

          // BH/CL/HD have 241 actions. Never carry a request past an extra HT/LV
          // action, a respawn, or an interruption in the player update callback.
          if (LoadBE32(base, player + 0x11c) >= 241) {
            active = -5;
            request = -1;
          } else {
            int queued = request.load();
            if (queued >= 0 && queued / kCount == index && ready) {
              int target = queued % kCount;
              bool ok = Switch(ctx, base, session, player, slot, target);
              REXLOG_INFO("HCU character switch slot={} {} -> {}: {}", slot, index, target,
                          ok ? "bound" : "missing resource");
              if (ok) {
                index = target;
                changed = true;
                trackedLocalPlayer = player;
                trackedLife = std::bit_cast<float>(LoadBE32(base, player + 0x1038));
                trackedStock = LoadBE32(base, player + 0x10e0);
              } else {
                ready = false;
              }
              active = index;
              request = -1;
            } else {
              active = index;
            }
          }

          if (lanConnected) {
            if (changed) {
              BroadcastLocalState(slot, index, curColor, true);
            } else if (burstRemaining > 0 && now - lastSyncSendMs >= 40) {
              --burstRemaining;
              BroadcastLocalState(slot, index, curColor, false);
            } else if (now - lastSyncSendMs >= 500) {
              BroadcastLocalState(slot, index, curColor, false);
            }
          }
          heartbeat = now;
        }
      }
    }
  }
  __imp__sub_8246A8B0(ctx, base);
}

extern "C" JNIEXPORT void JNICALL Java_com_hcu_port_CharacterBar_nativePanel(
    JNIEnv*, jclass, jboolean /*shown*/) {
  // Keep character switching enabled even when the lower screen is off so
  // gamepad SELECT can always cycle through all 5 characters.
  visible = true;
}

extern "C" JNIEXPORT jint JNICALL Java_com_hcu_port_CharacterBar_nativeState(
    JNIEnv*, jclass, jboolean paused) {
  if (paused || Now() - heartbeat > 500) {
    request = -1;
    colorRequest = -1;
    return paused ? -4 : -1;
  }
  if (!ready) return -3;
  return request >= 0 ? -2 : active.load();
}

extern "C" JNIEXPORT jint JNICALL Java_com_hcu_port_CharacterBar_nativeColor(JNIEnv*, jclass) {
  if (Now() - heartbeat > 500) return -1;
  return activeColor.load();
}

extern "C" JNIEXPORT jint JNICALL Java_com_hcu_port_CharacterBar_nativeSlot(JNIEnv*, jclass) {
  return activeSlot.load();
}

extern "C" JNIEXPORT jboolean JNICALL Java_com_hcu_port_CharacterBar_nativeRequest(
    JNIEnv*, jclass, jint from, jint to) {
  int empty = -1;
  return visible && ready && from >= 0 && from == active && to >= 0 && to < kCount &&
         from != to && Now() - heartbeat <= 500 &&
         request.compare_exchange_strong(empty, from * kCount + to);
}

extern "C" JNIEXPORT jboolean JNICALL Java_com_hcu_port_CharacterBar_nativeRequestColor(
    JNIEnv*, jclass, jint color) {
  if (!visible || color < 0 || color >= kColorCount || Now() - heartbeat > 500 || active.load() < 0) {
    return false;
  }
  colorRequest = color;
  return true;
}

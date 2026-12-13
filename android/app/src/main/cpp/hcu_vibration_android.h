#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

#include <rex/hook.h>
#include "guest_memory.h"

REX_EXTERN(__imp__sub_82B71180);  // XInputSetState
REX_EXTERN(__imp__sub_82507900);  // RumbleManager::Update
REX_EXTERN(__imp__sub_8248B578);  // Actor::PlaySound (2D/3D)
REX_EXTERN(__imp__sub_8248B688);  // Actor::PlaySound (positioned)

namespace hcu::android::vibration {
// Event encoding returned by WaitEvent() to the dedicated Android vibrator thread:
//   0                                        : timeout / wake without new event
//   (1ULL << 48) | (durMs << 8) | amp        : discrete one-shot pulse (hurt/damage)
//   (2ULL << 48) | (left << 16) | right      : continuous XInputSetState update (0 = stop)
//   (3ULL << 48) | (primType << 8) | scale   : instant hardware LRA primitive (zero ramp-up lag)
//     primType 1 = gunfire (PRIMITIVE_CLICK)
//     primType 2 = heavy/charged shot (PRIMITIVE_THUD)
//     primType 3 = sword hit enemy / deflect (double PRIMITIVE_THUD punch)
inline std::mutex g_mtx;
inline std::condition_variable g_cv;
inline uint64_t g_pending_event = 0;
inline bool g_has_event = false;
inline bool g_stop_wait = false;

inline int64_t g_pulse_end_ms = 0;
inline uint8_t g_pulse_prio = 0;
inline int64_t g_last_gun_ms = 0;
inline int64_t g_last_sword_ms = 0;
inline int64_t g_last_hurt_ms = 0;
inline uint32_t g_last_xinput_packed = 0;
inline int64_t g_last_xinput_ms = 0;

inline std::atomic<uint32_t> g_local_player{0};

inline int64_t NowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

inline void EmitEvent(uint64_t eventVal, uint16_t holdMs, uint8_t priority,
                      int64_t& lastTierMs, int64_t cooldownMs) {
  const int64_t now = NowMs();
  {
    std::lock_guard<std::mutex> lock(g_mtx);
    if (now - lastTierMs < cooldownMs) return;
    if (now < g_pulse_end_ms && priority < g_pulse_prio) return;
    lastTierMs = now;
    g_pulse_end_ms = now + holdMs;
    g_pulse_prio = priority;
    g_pending_event = eventVal;
    g_has_event = true;
  }
  g_cv.notify_one();
}

inline void OnXInputRumble(uint16_t left, uint16_t right) {
  const uint32_t packed = (uint32_t(left) << 16) | uint32_t(right);
  const int64_t now = NowMs();
  bool shouldNotify = false;
  {
    std::lock_guard<std::mutex> lock(g_mtx);
    if (packed != g_last_xinput_packed || (packed != 0 && now - g_last_xinput_ms >= 80)) {
      g_last_xinput_packed = packed;
      g_last_xinput_ms = now;
      g_pending_event = (2ULL << 48) | uint64_t(packed);
      g_has_event = true;
      shouldNotify = true;
    }
  }
  if (shouldNotify) g_cv.notify_one();
}

inline uint64_t WaitEvent(int timeoutMs) {
  std::unique_lock<std::mutex> lock(g_mtx);
  g_cv.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                [] { return g_has_event || g_stop_wait; });
  if (g_stop_wait) {
    g_stop_wait = false;
    return 0;
  }
  if (!g_has_event) return 0;
  g_has_event = false;
  return g_pending_event;
}

inline void WakeWaiter() {
  {
    std::lock_guard<std::mutex> lock(g_mtx);
    g_stop_wait = true;
    g_has_event = false;
    g_last_xinput_packed = 0;
  }
  g_cv.notify_all();
}

inline void OnActorSoundCue(const uint8_t* base, uint32_t actor, uint32_t cueId) {
  const uint32_t lp = g_local_player.load(std::memory_order_acquire);
  if (!lp || !actor) return;

  // Sword hit enemy (HIT_SWD_A/B/C/METAL: 46..49) & sword bullet deflect (REFRACT_SWD: 67).
  if ((cueId >= 46 && cueId <= 49) || cueId == 67) {
    EmitEvent((1ULL << 48) | (45ULL << 8) | 255ULL, 45, 2, g_last_sword_ms, 50);
    return;
  }

  // Player gunfire (SHT_CHARGE..SHT_SP: 72..83).
  // Player weapon shots are often played by spawned projectile/effect actors (kind 2/10/11)
  // rather than the player actor itself, so filter out enemy actors (kind 3/5) and remote players.
  if (cueId >= 72 && cueId <= 83) {
    const uint8_t kind = (actor >= 0x80000000u && actor < 0xC0000000u) ? base[actor + 298] : 0xff;
    if (kind == 3 || kind == 5) return;
    if (kind == 0 && actor != lp) return;
    if (cueId == 72 || cueId == 77) {
      // Charged shot / launcher.
      EmitEvent((1ULL << 48) | (34ULL << 8) | 230ULL, 34, 2, g_last_gun_ms, 65);
    } else {
      // Regular gunfire: crisp, brief, clearly felt.
      EmitEvent((1ULL << 48) | (24ULL << 8) | 180ULL, 24, 1, g_last_gun_ms, 50);
    }
  }
}

inline void SetLocalPlayer(uint32_t player) {
  g_local_player.store(player, std::memory_order_release);
}

inline void OnPlayerDamage() {
  EmitEvent((1ULL << 48) | (110ULL << 8) | 255ULL, 110, 3, g_last_hurt_ms, 180);
}
}  // namespace hcu::android::vibration

// Unlock the game's built-in RumbleManager (retail Xbox 360 binary initializes enabled_0 = 0
// and never enables it, even though screen-shake sub_82405328 writes rumble pulses every time).
REX_HOOK_RAW(sub_82507900) {
  if (ctx.r3.u32 != 0) {
    hcu::StoreBE32(base, ctx.r3.u32, 1);
  }
  __imp__sub_82507900(ctx, base);
}

REX_HOOK_RAW(sub_8248B578) {
  hcu::android::vibration::OnActorSoundCue(base, ctx.r3.u32, ctx.r4.u32);
  __imp__sub_8248B578(ctx, base);
}

REX_HOOK_RAW(sub_8248B688) {
  hcu::android::vibration::OnActorSoundCue(base, ctx.r3.u32, ctx.r4.u32);
  __imp__sub_8248B688(ctx, base);
}

REX_HOOK_RAW(sub_82B71180) {
  if (ctx.r3.u32 == 0 && ctx.r4.u32 != 0) {
    const uint16_t left = hcu::LoadBE16(base, ctx.r4.u32);
    const uint16_t right = hcu::LoadBE16(base, ctx.r4.u32 + 2);
    hcu::android::vibration::OnXInputRumble(left, right);
  }
  __imp__sub_82B71180(ctx, base);
}

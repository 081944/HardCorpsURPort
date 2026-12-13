// SPDX-License-Identifier: GPL-2.0-only
// HCU 0.0.0.3 player layout and hook sites from the project's read-only
// reference, third_party/hcu-upstream/src/cheats.{h,cpp}.
#include <atomic>
#include <bit>
#include <cstdint>
#include <numbers>

#include <jni.h>
#include <rex/hook.h>

#include "guest_memory.h"
#include "lan.h"

namespace {
constexpr uint32_t kPlayerVtable = 0x823B3688;
constexpr uint32_t kLife = 4152;
constexpr uint32_t kStock = 4320;

// Session only. The Android menu is updated on the UI thread while the
// hooks run on the guest thread. No title settings or save edits.
enum Option : uint32_t { Invincible = 1, InfiniteStock = 2, HighJump = 4 };
std::atomic<uint32_t> options{0};

bool ForPlayer(Option flag, const uint8_t* base, uint32_t object) {
  return (options.load(std::memory_order_relaxed) & flag) && !hcu::lan::Enabled() && object &&
         hcu::LoadBE32(base, object) == kPlayerVtable;
}
}  // namespace

extern "C" JNIEXPORT jint JNICALL Java_com_hcu_port_PauseMenuView_nativePlaytestOptions(
    JNIEnv*, jclass) {
  return jint(options.load(std::memory_order_relaxed));
}

extern "C" JNIEXPORT void JNICALL Java_com_hcu_port_PauseMenuView_nativeSetPlaytestOption(
    JNIEnv*, jclass, jint flag, jboolean enabled) {
  if (enabled) options.fetch_or(uint32_t(flag), std::memory_order_relaxed);
  else options.fetch_and(~uint32_t(flag), std::memory_order_relaxed);
}

// Shared hit handler. A rejected hit returns zero. Only the victim matters,
// so player attacks still hit enemies. Leave scripted deaths and respawn alone.
REX_EXTERN(__imp__sub_824B2728);
REX_HOOK_RAW(sub_824B2728) {
  const uint32_t victim = ctx.r4.u32;
  if (ForPlayer(Invincible, base, victim) &&
      std::bit_cast<float>(hcu::LoadBE32(base, victim + kLife)) > 0.f) {
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_824B2728(ctx, base);
}

// Life deltas can also be applied outside collision processing. Keep healing
// and run both original setters so that their clamps still apply.
REX_EXTERN(__imp__sub_8240D8D0);
REX_HOOK_RAW(sub_8240D8D0) {
  if (ctx.f1.f64 < 0 && ForPlayer(Invincible, base, ctx.r3.u32)) ctx.f1.f64 = 0;
  __imp__sub_8240D8D0(ctx, base);
}

REX_EXTERN(__imp__sub_8240DB28);
REX_HOOK_RAW(sub_8240DB28) {
  if (ctx.f1.f64 < 0 && ForPlayer(Invincible, base, ctx.r3.u32)) ctx.f1.f64 = 0;
  __imp__sub_8240DB28(ctx, base);
}

// Respawn decrements stock directly. Sharing a continue uses SetStock.
REX_EXTERN(__imp__sub_8240D7D0);
REX_HOOK_RAW(sub_8240D7D0) {
  if (!ForPlayer(InfiniteStock, base, ctx.r3.u32)) __imp__sub_8240D7D0(ctx, base);
}

REX_EXTERN(__imp__sub_8240E5F0);
REX_HOOK_RAW(sub_8240E5F0) {
  if (ForPlayer(InfiniteStock, base, ctx.r3.u32)) {
    const uint32_t current = hcu::LoadBE32(base, ctx.r3.u32 + kStock);
    if (current <= 99 && ctx.r4.u32 < current) ctx.r4.u64 = current;
  }
  __imp__sub_8240E5F0(ctx, base);
}

// Keep gravity and horizontal movement intact. At constant gravity, doubling
// the jump height requires multiplying both launch speeds by sqrt(2).
REX_EXTERN(__imp__sub_824884C8);
REX_HOOK_RAW(sub_824884C8) {
  if (ForPlayer(HighJump, base, ctx.r3.u32)) {
    ctx.f1.f64 *= std::numbers::sqrt2;
    ctx.f2.f64 *= std::numbers::sqrt2;
  }
  __imp__sub_824884C8(ctx, base);
}

#include "skip_intro.h"

#include <cstdint>
#include <optional>
#include <vector>

#include <rex/hook.h>

#include "guest_memory.h"
#include <rex/cvar.h>
#include <rex/logging.h>
REXCVAR_DEFINE_BOOL(hcu_skip_intro, false, "Hard Corps", "Start directly at the title screen");

namespace {

constexpr uint32_t kBootIntroFlag = 0x82C1EEE2;
constexpr uint32_t kBootStepListOffset = 28;
constexpr uint32_t kBootStepIndexOffset = 32;
constexpr uint32_t kMaxBootSteps = 64;

std::vector<uint32_t> BootSteps(const uint8_t* base, uint32_t list) {
  std::vector<uint32_t> steps;
  steps.reserve(kMaxBootSteps);
  for (uint32_t i = 0; i < kMaxBootSteps; ++i) {
    steps.push_back(hcu::LoadBE32(base, list + 4 * i));
  }
  return steps;
}

}  // namespace

// First boot only: skip ESRB rating (7), save notice (4), and opening movie (3),
// keeping Konami + Arc System Works logos (2) before entering "Press Start" (11).
// Subsequent attract-mode idle loops have kBootIntroFlag == 0 and still play the movie.
REX_EXTERN(__imp__sub_824E57B8);
REX_HOOK_RAW(sub_824E57B8) {
  if (base[kBootIntroFlag] != 0 && !REXCVAR_GET(hcu_skip_intro)) {
    const uint32_t boot = ctx.r3.u32;
    const uint32_t list = hcu::LoadBE32(base, boot + kBootStepListOffset);
    if (list != 0) {
      uint32_t index = hcu::LoadBE32(base, boot + kBootStepIndexOffset);
      uint32_t step = ctx.r4.u32;
      bool skipped = false;
      while ((step == 7 || step == 4 || step == 3) && index + 1 < kMaxBootSteps) {
        ++index;
        step = hcu::LoadBE32(base, list + 4 * index);
        skipped = true;
      }
      if (skipped) {
        hcu::StoreBE32(base, boot + kBootStepIndexOffset, index);
        ctx.r4.u64 = step;
        REXLOG_INFO("HCU first-boot step skipped to index={}, step={}", index, step);
      }
    }
  }
  __imp__sub_824E57B8(ctx, base);
}

// The director starts at its completion step, so no presentation item is entered.
REX_EXTERN(__imp__sub_824E52C8);
REX_HOOK_RAW(sub_824E52C8) {
  const uint32_t boot = ctx.r3.u32;
  __imp__sub_824E52C8(ctx, base);
  if (!hcu::SkipsBootIntro(REXCVAR_GET(hcu_skip_intro), base[kBootIntroFlag])) {
    return;
  }
  const uint32_t list = hcu::LoadBE32(base, boot + kBootStepListOffset);
  if (list == 0) {
    return;
  }
  const std::optional<uint32_t> step = hcu::BootCompleteIndex(BootSteps(base, list));
  if (step) {
    hcu::StoreBE32(base, boot + kBootStepIndexOffset, *step);
    REXLOG_INFO("HCU intro skipped: boot={:08X}, step={}", boot, *step);
  }
}


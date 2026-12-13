// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstdint>

namespace hcu::lan {
struct SyncEvent {
  uint32_t seq = 0;
  uint8_t slot = 0;       // 0 = P1, 1 = P2
  uint8_t op = 0;         // 3 = state sync (char + color)
  uint8_t char_idx = 0xff;
  uint8_t color_idx = 0xff;
};

bool Enabled();
bool IsHost();
bool Connected();
bool SendSync(const SyncEvent& ev);
bool PollSync(SyncEvent& out);
void ClearSync();
}  // namespace hcu::lan

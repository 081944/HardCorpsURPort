#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include <rex/system/achievement_manager.h>
#include <rex/system/kernel_state.h>
#include <rex/system/util/xdbf_utils.h>

#include "achievement_alias.h"

namespace hcu::android {

struct AchievementRow {
  uint32_t id = 0;
  std::string label;
  std::string description;
  uint32_t gamerscore = 0;
  bool unlocked = false;
  uint32_t image_id = 0;
};

namespace detail {
inline std::atomic<rex::system::KernelState*> g_kernel{nullptr};
inline std::atomic<bool> g_open_requested{false};
inline std::mutex g_toast_mutex;
inline std::deque<std::string> g_toast_queue;

struct LocalizedAchievement {
  const char* label;
  const char* description;
};

inline const LocalizedAchievement* LookupChinese(uint32_t id) {
  static constexpr LocalizedAchievement kTable[12] = {
      {"好好干一场吧！", "[街机模式] 击败 10 名以上普通杂兵"},
      {"关卡突破", "[街机模式] 通关第 1 关"},
      {"全关卡制霸", "[崛起模式] 通关全部任务"},
      {"授勋战士", "[崛起模式] 收集全部星章芯片"},
      {"燃烧之魂", "[崛起模式] 所有关卡均获得最高评价"},
      {"玩得再多也不嫌够", "[崛起模式] 在商店购买全部可购道具"},
      {"最强战士", "[街机模式] 通关全部任务"},
      {"天生游击战", "[街机模式] 在击败不超过 50 名普通杂兵的情况下通关全部任务"},
      {"消耗型战士", "[街机模式] 累计拥有 20 条以上残机"},
      {"世界和平", "[街机模式] 与联机伙伴共同通关全部任务"},
      {"这才是战士！", "[街机模式] 不拾取任何武器道具通关全部任务"},
      {"我要让他们付出代价……", "[街机模式] 全程不阵亡通关全部任务"},
  };
  const uint32_t num = hcu::GameAchievementNumber(id);
  return num < 12 ? &kTable[num] : nullptr;
}

inline std::string Sanitize(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    out.push_back((c == '\t' || c == '\r' || c == '\n') ? ' ' : c);
  }
  return out;
}
}  // namespace detail

inline void AttachAchievements(rex::system::KernelState* kernel) {
  detail::g_kernel.store(kernel, std::memory_order_release);
  if (!kernel) return;
  kernel->achievements().RegisterNotificationCallback([](const rex::system::AchievementEvent& ev) {
    const auto* zh = detail::LookupChinese(ev.achievement.id);
    const std::string title = zh ? zh->label : detail::Sanitize(ev.achievement.label);
    std::string line = title + "\t" +
                       std::to_string(ev.achievement.gamerscore) + "\t" +
                       std::to_string(ev.achievement.image_id);
    std::lock_guard lock(detail::g_toast_mutex);
    if (detail::g_toast_queue.size() < 16) detail::g_toast_queue.push_back(std::move(line));
  });
}

inline void RequestOpenAchievements() {
  detail::g_open_requested.store(true, std::memory_order_release);
}

inline bool ConsumeOpenAchievements() {
  return detail::g_open_requested.exchange(false, std::memory_order_acq_rel);
}

inline bool PopAchievementToast(std::string& out) {
  std::lock_guard lock(detail::g_toast_mutex);
  if (detail::g_toast_queue.empty()) return false;
  out = std::move(detail::g_toast_queue.front());
  detail::g_toast_queue.pop_front();
  return true;
}

inline std::vector<AchievementRow> ListAchievements() {
  std::vector<AchievementRow> rows;
  auto* kernel = detail::g_kernel.load(std::memory_order_acquire);
  if (!kernel) return rows;
  auto& mgr = kernel->achievements();
  for (const auto& info : mgr.ListAchievements()) {
    const bool unlocked = mgr.IsUnlocked(info.id);
    const auto* zh = detail::LookupChinese(info.id);
    const std::string& rawDesc =
        (unlocked || info.unachieved_description.empty()) ? info.description : info.unachieved_description;
    rows.push_back({
        info.id,
        zh ? std::string(zh->label) : detail::Sanitize(info.label),
        zh ? std::string(zh->description) : detail::Sanitize(rawDesc),
        info.gamerscore,
        unlocked,
        info.image_id,
    });
  }
  std::stable_sort(rows.begin(), rows.end(), [](const AchievementRow& a, const AchievementRow& b) {
    return hcu::GameAchievementNumber(a.id) < hcu::GameAchievementNumber(b.id);
  });
  return rows;
}

inline std::vector<uint8_t> ReadAchievementIcon(uint32_t image_id) {
  auto* kernel = detail::g_kernel.load(std::memory_order_acquire);
  if (!kernel || !image_id) return {};
  const auto db = kernel->title_xdbf();
  if (!db.is_valid()) return {};
  const auto block = db.GetEntry(rex::system::util::XdbfSection::kImage, image_id);
  if (!block || !block.size) return {};
  return std::vector<uint8_t>(block.buffer, block.buffer + block.size);
}

}  // namespace hcu::android

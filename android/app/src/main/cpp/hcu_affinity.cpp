#include "hcu_affinity.h"

#if defined(__ANDROID__)

#include <android/log.h>
#include <sched.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define AFF_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "HcuAffinity", __VA_ARGS__)
#define AFF_LOGW(...) __android_log_print(ANDROID_LOG_WARN, "HcuAffinity", __VA_ARGS__)

namespace hcu::affinity {
namespace {

struct CpuTopology {
  bool ready = false;
  bool distinctPrime = false;
  cpu_set_t little{};
  cpu_set_t middle{};
  cpu_set_t prime{};
  cpu_set_t fast{};  // middle + prime (everything above slowest)
  std::string little_str;
  std::string middle_str;
  std::string prime_str;
  std::string fast_str;
};

std::string FormatCpuSet(const cpu_set_t& set) {
  std::string out;
  for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
    if (CPU_ISSET(cpu, &set)) {
      if (!out.empty()) out += ',';
      out += std::to_string(cpu);
    }
  }
  return out;
}

const CpuTopology& GetTopology() {
  static CpuTopology topo = []() {
    CpuTopology t;
    CPU_ZERO(&t.little);
    CPU_ZERO(&t.middle);
    CPU_ZERO(&t.prime);
    CPU_ZERO(&t.fast);

    std::vector<long> max_khz;
    for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
      char path[96];
      std::snprintf(path, sizeof(path),
                    "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", cpu);
      FILE* f = std::fopen(path, "r");
      if (!f) break;
      long khz = 0;
      if (std::fscanf(f, "%ld", &khz) != 1 || khz <= 0) { std::fclose(f); return t; }
      std::fclose(f);
      max_khz.push_back(khz);
    }
    if (max_khz.empty()) {
      return t;
    }

    const long slowest = *std::min_element(max_khz.begin(), max_khz.end());
    const long fastest = *std::max_element(max_khz.begin(), max_khz.end());
    int fastest_count = 0;
    int middle_count = 0;
    for (long khz : max_khz) {
      if (khz == fastest) ++fastest_count;
      if (khz > slowest && khz < fastest) ++middle_count;
    }

    t.distinctPrime = (fastest > slowest && fastest_count <= 2 && middle_count >= 4);
    for (size_t cpu = 0; cpu < max_khz.size(); ++cpu) {
      const long khz = max_khz[cpu];
      if (khz == slowest && fastest > slowest) {
        CPU_SET(static_cast<int>(cpu), &t.little);
      }
      if (khz > slowest || fastest == slowest) {
        CPU_SET(static_cast<int>(cpu), &t.fast);
      }
      if (khz == fastest) {
        CPU_SET(static_cast<int>(cpu), &t.prime);
      }
      if (t.distinctPrime) {
        if (khz > slowest && khz < fastest) {
          CPU_SET(static_cast<int>(cpu), &t.middle);
        }
      } else if (khz > slowest || fastest == slowest) {
        CPU_SET(static_cast<int>(cpu), &t.middle);
      }
    }

    t.little_str = FormatCpuSet(t.little);
    t.middle_str = FormatCpuSet(t.middle);
    t.prime_str = FormatCpuSet(t.prime);
    t.fast_str = FormatCpuSet(t.fast);
    t.ready = true;
    AFF_LOGI("CPU topology: little=[%s] middle=[%s] prime=[%s] fast=[%s]",
             t.little_str.c_str(), t.middle_str.c_str(),
             t.prime_str.c_str(), t.fast_str.c_str());
    return t;
  }();
  return topo;
}

// An explicit process mask (including "all") takes precedence over role masks.
bool UseRoles() {
  const char* mask = std::getenv("HCU_AFFINITY");
  return !mask || !*mask;
}

bool Pin(int tid, const cpu_set_t& set, const char* role) {
  if (CPU_COUNT(&set) == 0) return false;
  if (sched_setaffinity(tid, sizeof(set), &set) == 0) {
    AFF_LOGI("%s tid=%d cpus=[%s]", role, tid, FormatCpuSet(set).c_str());
    return true;
  }
  AFF_LOGW("%s tid=%d affinity failed: %s", role, tid, std::strerror(errno));
  return false;
}

}  // namespace

std::string PinProcessToMiddleCores() {
  const char* env = std::getenv("HCU_AFFINITY");
  const std::string want = env ? env : "";
  if (want == "all" || want == "0") {
    AFF_LOGI("Process affinity disabled (HCU_AFFINITY=%s)", want.c_str());
    return "all";
  }

  cpu_set_t set;
  CPU_ZERO(&set);
  std::string desc;
  if (!want.empty()) {
    const unsigned long long mask = std::strtoull(want.c_str(), nullptr, 16);
    for (int cpu = 0; cpu < 64 && cpu < CPU_SETSIZE; ++cpu) {
      if ((mask >> cpu) & 1ULL) CPU_SET(cpu, &set);
    }
    desc = FormatCpuSet(set) + " (HCU_AFFINITY=" + want + ")";
  } else {
    const CpuTopology& topo = GetTopology();
    if (!topo.ready || CPU_COUNT(&topo.middle) == 0) {
      AFF_LOGI("Process affinity unchanged (no heterogeneous CPU clusters detected)");
      return "all";
    }
    set = topo.middle;
    desc = topo.middle_str + " (worker cluster)";
  }

  if (CPU_COUNT(&set) == 0) return "all";
  if (sched_setaffinity(0, sizeof(set), &set) != 0) {
    AFF_LOGW("sched_setaffinity failed for [%s]: %s", desc.c_str(), std::strerror(errno));
    return "all";
  }
  AFF_LOGI("Process default threads pinned to cpus [%s]", desc.c_str());
  return desc;
}

void ConfigureNamedThread(int tid, std::string_view name) {
  if (tid <= 0 || !UseRoles()) return;
  const auto& t = GetTopology();
  if (!t.ready) return;

  // ReXGlue names the guest entry thread "Main XThread" before guest code
  // runs. It is the same thread that records native draws and submits swaps.
  if (name.starts_with("Main XThread")) {
    const char* mode = std::getenv("HCU_MAIN_PRIME");
    if (mode && *mode == '0') return;
    if ((!mode || *mode != '2') && t.distinctPrime && Pin(tid, t.prime, "guest main")) return;
    Pin(tid, t.fast, "guest main (fast cluster)");
    return;
  }
  // New XThreads inherit the creating thread's mask. Keep latency-sensitive
  // audio on the worker cluster with its original scheduling priority.
  if (name.starts_with("XThread") || name.starts_with("GPU Commands") ||
      name.starts_with("GPU VSync") || name.starts_with("Audio Worker") ||
      name.starts_with("XMA Decoder")) {
    Pin(tid, t.middle, "worker");
    return;
  }
  const char* aux = std::getenv("HCU_AUX_LITTLE");
  if (aux && *aux == '0') return;
  if (name.starts_with("mpfw ") || name.starts_with("mnp Session") ||
      name.starts_with("Vulkan Storage") || name.starts_with("prebuild") ||
      name.starts_with("Prebuild")) {
    Pin(tid, t.little, "background");
  }
}

void ResetInheritedPrimeMask() {
  if (!UseRoles()) return;
  const auto& t = GetTopology();
  if (!t.distinctPrime) return;
  cpu_set_t mask{};
  if (sched_getaffinity(0, sizeof(mask), &mask) == 0 && CPU_EQUAL(&mask, &t.prime))
    Pin(gettid(), t.middle, "child of guest main");
}

}  // namespace hcu::affinity
#endif

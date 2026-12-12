#include "hcu_affinity.h"

#if defined(__ANDROID__)

#include <android/log.h>
#include <dirent.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#define AFF_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "HcuAffinity", __VA_ARGS__)
#define AFF_LOGW(...) __android_log_print(ANDROID_LOG_WARN, "HcuAffinity", __VA_ARGS__)

namespace hcu::affinity {
namespace {

struct CpuTopology {
  bool ready = false;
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
      if (std::fscanf(f, "%ld", &khz) != 1) khz = 0;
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

    const bool has_distinct_prime = (fastest > slowest && fastest_count <= 2 && middle_count >= 4);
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
      if (has_distinct_prime) {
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

bool IsGuestWorkerThreadName(const std::string& comm) {
  return comm.rfind("Main XThread", 0) == 0 ||
         comm.rfind("Main Thread", 0) == 0 ||
         comm.rfind("XThread", 0) == 0;
}

bool TryPinBusiestGuestThread(const CpuTopology& topo, int mode, int& pinned_tid,
                              std::unordered_map<int, unsigned long long>& prev_ticks) {
  const cpu_set_t& target = (mode == 1) ? topo.prime : topo.fast;
  const std::string& target_str = (mode == 1) ? topo.prime_str : topo.fast_str;
  if (CPU_COUNT(&target) == 0) return false;

  DIR* dir = opendir("/proc/self/task");
  if (!dir) return false;

  struct GuestThreadInfo {
    int tid = 0;
    unsigned long long ticks = 0;
    unsigned long long delta = 0;
    std::string comm;
  };
  std::vector<GuestThreadInfo> guests;

  while (dirent* e = readdir(dir)) {
    if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
    char path[64];
    char stat_buf[512] = {};
    std::snprintf(path, sizeof(path), "/proc/self/task/%s/stat", e->d_name);
    FILE* f = std::fopen(path, "r");
    if (!f) continue;
    size_t n = std::fread(stat_buf, 1, sizeof(stat_buf) - 1, f);
    std::fclose(f);
    stat_buf[n] = '\0';

    const char* open = std::strchr(stat_buf, '(');
    const char* close = std::strrchr(stat_buf, ')');
    if (!open || !close || close <= open + 1) continue;

    std::string comm(open + 1, static_cast<size_t>(close - (open + 1)));
    if (!IsGuestWorkerThreadName(comm)) continue;

    unsigned long long utime = 0;
    unsigned long long stime = 0;
    if (std::sscanf(close + 2,
                    "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu",
                    &utime, &stime) != 2) {
      continue;
    }
    const int tid = std::atoi(e->d_name);
    if (tid <= 0) continue;
    const unsigned long long ticks = utime + stime;
    unsigned long long delta = 0;
    if (auto it = prev_ticks.find(tid); it != prev_ticks.end() && ticks >= it->second) {
      delta = ticks - it->second;
    } else {
      delta = ticks;
    }
    prev_ticks[tid] = ticks;
    guests.push_back({tid, ticks, delta, std::move(comm)});
  }
  closedir(dir);

  if (guests.empty()) return false;

  // Pick the single guest thread with the highest recent CPU delta (tie-break by total ticks).
  // Require a small hysteresis margin before switching away from the currently pinned thread
  // to avoid thrashing between two similarly loaded threads.
  const GuestThreadInfo* best = nullptr;
  const GuestThreadInfo* current = nullptr;
  for (const auto& g : guests) {
    if (g.tid == pinned_tid) current = &g;
    if (!best || g.delta > best->delta || (g.delta == best->delta && g.ticks > best->ticks)) {
      best = &g;
    }
  }
  if (!best) return false;
  if (current && best->tid != current->tid && best->delta < current->delta * 5 / 4 + 40) {
    best = current;
  }

  // Ensure ALL other guest threads (including any child XThreads spawned by the X3 thread)
  // stay on the middle cluster so only ONE thread owns X3 exclusively.
  if (mode == 1 && CPU_COUNT(&topo.middle) > 0) {
    for (const auto& g : guests) {
      if (g.tid == best->tid) continue;
      cpu_set_t cur_mask;
      CPU_ZERO(&cur_mask);
      if (sched_getaffinity(g.tid, sizeof(cur_mask), &cur_mask) == 0 &&
          !CPU_EQUAL(&cur_mask, &topo.middle)) {
        sched_setaffinity(g.tid, sizeof(topo.middle), &topo.middle);
      }
    }
  }

  if (best->tid == pinned_tid) return true;

  if (sched_setaffinity(best->tid, sizeof(target), &target) == 0) {
    if (pinned_tid > 0 && pinned_tid != best->tid && CPU_COUNT(&topo.middle) > 0) {
      sched_setaffinity(pinned_tid, sizeof(topo.middle), &topo.middle);
      AFF_LOGI("Returned previous prime guest thread tid=%d to middle cores [%s]",
               pinned_tid, topo.middle_str.c_str());
    }
    pinned_tid = best->tid;
    AFF_LOGI("Pinned busiest guest thread tid=%d (%s) to cpus [%s] (HCU_MAIN_PRIME=%d, delta=%llu, ticks=%llu)",
             best->tid, best->comm.c_str(), target_str.c_str(), mode, best->delta, best->ticks);
    return true;
  }
  AFF_LOGW("Failed to pin guest thread tid=%d to [%s]: %s",
           best->tid, target_str.c_str(), std::strerror(errno));
  return false;
}

bool IsAuxiliaryThreadName(const std::string& comm) {
  static const char* kPatterns[] = {
      "XMA",
      "Audio",
      "audio",
      "OpenSL",
      "SLES",
      "prebuild",
      "Prebuild",
      "renut pipeline",
  };
  for (const char* pat : kPatterns) {
    if (comm.find(pat) != std::string::npos) return true;
  }
  return false;
}

void SweepAuxiliaryThreadsToLittle(const CpuTopology& topo, std::unordered_set<int>& moved_tids) {
  if (CPU_COUNT(&topo.little) == 0) return;
  DIR* dir = opendir("/proc/self/task");
  if (!dir) return;

  int moved_now = 0;
  std::string names;
  while (dirent* e = readdir(dir)) {
    if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
    int tid = std::atoi(e->d_name);
    if (tid <= 0 || moved_tids.count(tid)) continue;

    char path[64];
    char comm_buf[64] = {};
    std::snprintf(path, sizeof(path), "/proc/self/task/%s/comm", e->d_name);
    FILE* f = std::fopen(path, "r");
    if (!f) continue;
    size_t n = std::fread(comm_buf, 1, sizeof(comm_buf) - 1, f);
    std::fclose(f);
    while (n > 0 && (comm_buf[n - 1] == '\n' || comm_buf[n - 1] == '\r')) --n;
    comm_buf[n] = '\0';

    std::string comm(comm_buf);
    if (!IsAuxiliaryThreadName(comm)) continue;

    if (sched_setaffinity(tid, sizeof(topo.little), &topo.little) == 0) {
      setpriority(PRIO_PROCESS, static_cast<id_t>(tid), 10);
      moved_tids.insert(tid);
      ++moved_now;
      if (!names.empty()) names += ", ";
      names += comm + "(" + std::to_string(tid) + ")";
    }
  }
  closedir(dir);
  if (moved_now > 0) {
    AFF_LOGI("Moved %d auxiliary thread(s) to little cores [%s]: %s",
             moved_now, topo.little_str.c_str(), names.c_str());
  }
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
    desc = topo.middle_str + " (middle cluster; X3 reserved for guest main thread)";
  }

  if (CPU_COUNT(&set) == 0) return "all";
  if (sched_setaffinity(0, sizeof(set), &set) != 0) {
    AFF_LOGW("sched_setaffinity failed for [%s]: %s", desc.c_str(), std::strerror(errno));
    return "all";
  }
  AFF_LOGI("Process default threads pinned to cpus [%s]", desc.c_str());
  return desc;
}

void PinCurrentThreadToLittleCores(const char* tag) {
  const CpuTopology& topo = GetTopology();
  if (!topo.ready || CPU_COUNT(&topo.little) == 0) return;
  if (sched_setaffinity(0, sizeof(topo.little), &topo.little) == 0) {
    setpriority(PRIO_PROCESS, 0, 10);
    AFF_LOGI("Pinned thread '%s' (tid=%d) to little cores [%s] (nice +10)",
             tag ? tag : "aux", static_cast<int>(syscall(SYS_gettid)), topo.little_str.c_str());
  }
}

void StartAffinitySupervisor() {
  static std::atomic<bool> started{false};
  if (started.exchange(true)) return;

  const char* env_prime = std::getenv("HCU_MAIN_PRIME");
  int prime_mode = 0;
  if (env_prime && env_prime[0]) {
    prime_mode = env_prime[0] - '0';
  } else {
#ifdef HCU_RENUT
    // Pin the single busiest guest thread to Cortex-X3 (cpu7) so the 4 middle
    // cores (cpu3-6) can drop to low-voltage frequencies when X3 is capped to its
    // efficiency sweet spot (~1.6-1.85 GHz). Hysteresis (+25% + 40 ticks) prevents ping-pong.
    prime_mode = 1;
#else
    prime_mode = 2;
#endif
  }

  const char* env_aux = std::getenv("HCU_AUX_LITTLE");
  const bool aux_little = !(env_aux && env_aux[0] == '0');

  if (prime_mode != 1 && prime_mode != 2 && !aux_little) {
    AFF_LOGI("Affinity supervisor disabled (HCU_MAIN_PRIME=%d, HCU_AUX_LITTLE=0)", prime_mode);
    return;
  }

  std::thread([prime_mode, aux_little]() {
    PinCurrentThreadToLittleCores("hcu-affinity-supervisor");
    const CpuTopology& topo = GetTopology();
    if (!topo.ready) return;

    int pinned_main_tid = 0;
    std::unordered_map<int, unsigned long long> prev_guest_ticks;
    std::unordered_set<int> moved_aux_tids;

    // Poll faster for the first 15s while the game spawns its main & audio threads,
    // then settle into a low-overhead 10s check.
    for (int iter = 0;; ++iter) {
      std::this_thread::sleep_for(std::chrono::seconds(iter < 8 ? 2 : 10));
      if (prime_mode == 1 || prime_mode == 2) {
        TryPinBusiestGuestThread(topo, prime_mode, pinned_main_tid, prev_guest_ticks);
      }
      if (aux_little) {
        SweepAuxiliaryThreadsToLittle(topo, moved_aux_tids);
      }
    }
  }).detach();
}

}  // namespace hcu::affinity

extern "C" void hcu_pin_current_thread_to_little_cores(const char* tag) {
  hcu::affinity::PinCurrentThreadToLittleCores(tag);
}

#else

namespace hcu::affinity {
std::string PinProcessToMiddleCores() { return "all"; }
void PinCurrentThreadToLittleCores(const char*) {}
void StartAffinitySupervisor() {}
}  // namespace hcu::affinity

#endif


#include <rex/hook.h>
#include <rex/logging.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <sys/resource.h>
#include <time.h>
#include <dlfcn.h>
#include <cstdio>
#include <mutex>
#include "performance.h"
#include "guest_memory.h"
#include "d3d_capture.h"
#include "native_backend.h"

namespace hcu::performance {
namespace {
using Clock=std::chrono::steady_clock;
std::mutex statsMutex;
double fps=0, frameMs=0, cpuMs=-1;
double gpuMs=-1, processCpu=-1;
uint64_t frames=0;
Clock::time_point lastSample{};
double ThreadCpuMs() {
  timespec t{};
  if(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t)) return -1;
  return double(t.tv_sec)*1000+double(t.tv_nsec)/1e6;
}
void RefreshGpu() {
  using ReadGpu=bool(*)(double*,uint64_t*);
  static ReadGpu readGpu=nullptr;
  if(!readGpu) {
    if(auto handle=dlopen("librexgpu-xenosrd.so",RTLD_NOW|RTLD_NOLOAD)) {
      readGpu=reinterpret_cast<ReadGpu>(dlsym(handle,"HcuReadGpuTiming"));
      dlclose(handle);
    }
  }
  static double previousNs=0;
  static uint64_t previousFrames=0;
  static auto lastGpu=Clock::time_point{};
  const auto now=Clock::now();
  double ns=0;
  uint64_t gpuFrames=0;
  if(readGpu && readGpu(&ns,&gpuFrames) && gpuFrames>previousFrames) {
    gpuMs=(ns-previousNs)/(gpuFrames-previousFrames)/1e6;
    previousNs=ns;previousFrames=gpuFrames;lastGpu=now;
  }
  if(now-lastGpu>std::chrono::seconds(2)) gpuMs=-1;
  if(hcu::native_backend::Enabled()) gpuMs=hcu::native_backend::GpuMs();
}
}
void FrameSubmitted() {
  // The guest game thread reaches this once per swap. Its CPU clock excludes
  // fence waits and scheduling gaps; it is not the sum over worker threads.
  static thread_local auto previousWall=Clock::now();
  static thread_local double previousCpu=ThreadCpuMs();
  static thread_local double elapsed=0,cpu=0;
  static thread_local uint32_t count=0;
  static thread_local bool initialized=false;
  const auto now=Clock::now();
  double currentCpu=ThreadCpuMs();
  if(!initialized) {previousWall=now;previousCpu=currentCpu;initialized=true;return;}
  const double interval=std::chrono::duration<double,std::milli>(now-previousWall).count();
  const double spent=currentCpu>=0 && previousCpu>=0 ? currentCpu-previousCpu : -1;
  elapsed+=interval;
  if (spent>=0) cpu+=spent;

  // Use every swap for percentiles. The 120-frame renderer log is sparse.
  static thread_local std::array<double,300> intervals;
  static thread_local size_t samples=0;
  static thread_local double mainCpu=0;
  intervals[samples++]=interval;
  if (spent<0) mainCpu=-1;
  else if (mainCpu>=0) mainCpu+=spent;
  if (samples==intervals.size()) {
    std::sort(intervals.begin(), intervals.end());
    const auto over=intervals.end()-std::upper_bound(intervals.begin(), intervals.end(), 16.67);
    REXLOG_INFO("HCU swaps n={} mainCpu={:.2f}ms p95={:.2f}ms p99={:.2f}ms max={:.2f}ms over16.67={}",
                samples, mainCpu<0 ? -1.0 : mainCpu/samples, intervals[284], intervals[296], intervals.back(), over);
    samples=0;
    mainCpu=0;
  }
  previousWall=now;previousCpu=currentCpu;
  ++count;
  if(elapsed<500) return;
  std::lock_guard lock(statsMutex);
  frameMs=elapsed/count;fps=1000/frameMs;cpuMs=currentCpu>=0?cpu/count:-1;lastSample=now;
  elapsed=cpu=0;count=0;
}
void ProcessSampled(double percent) {
  std::lock_guard lock(statsMutex);
  processCpu=percent;
}
Sample Read() {
  RefreshGpu();
  std::lock_guard lock(statsMutex);
  const auto now=Clock::now();
  const bool active=fps>0 && now-lastSample<std::chrono::seconds(2);
  return Sample{active?fps:0,active?frameMs:0,active?cpuMs:-1,gpuMs,processCpu,frames,
                hcu::native_backend::Paused()};
}
void CountFrame() {
  std::lock_guard lock(statsMutex);
  ++frames;
}
std::string PanelText() {
  const Sample sample=Read();
  char gpu[48],cpu[48],panel[320];
  if(sample.gpuMs>=0) std::snprintf(gpu,sizeof(gpu),"%.2f ms",sample.gpuMs);
  else std::snprintf(gpu,sizeof(gpu),"未采集");
  if(sample.cpuMs>=0) std::snprintf(cpu,sizeof(cpu),"%.2f ms",sample.cpuMs);
  else std::snprintf(cpu,sizeof(cpu),"未采集");
  std::snprintf(panel,sizeof(panel),"FPS    %.1f\nGPU    %s\nCPU    %s\n整帧    %.2f ms\nGPU 游戏渲染 · CPU 主线程",
                sample.fps,gpu,cpu,sample.frameMs);
  return panel;
}
}

// Count only calls that actually enter VdSwap (the game's stopped-device path skips it).
// This counter measures game submissions, independently of host UI repaints.
REX_EXTERN(__imp__sub_825520F8);
REX_HOOK_RAW(sub_825520F8) {
  const bool swaps = hcu::LoadBE32(base, ctx.r3.u32 + 21748) == 0;
  if (swaps) hcu::d3d::CaptureFrameBoundary();
  __imp__sub_825520F8(ctx, base);
  if (!swaps) return;
  hcu::performance::FrameSubmitted();
  hcu::performance::CountFrame();
  using Clock = std::chrono::steady_clock;
  static auto started = Clock::now();
  static uint64_t frames = 0;
  static double previous_cpu = 0;
  static bool ready = false;
  ++frames;
  const auto now = Clock::now();
  const double seconds = std::chrono::duration<double>(now - started).count();
  if (seconds < 5.0) return;
  rusage usage{};
  getrusage(RUSAGE_SELF, &usage);
  const double cpu = usage.ru_utime.tv_sec + usage.ru_utime.tv_usec / 1e6 +
                     usage.ru_stime.tv_sec + usage.ru_stime.tv_usec / 1e6;
  const double percent = 100.0 * (cpu - previous_cpu) / seconds;
  if (ready) REXLOG_INFO("HCU performance: guest_fps={:.2f}, process_cpu={:.1f}%", frames / seconds, percent);
  hcu::performance::ProcessSampled(percent);
  previous_cpu = cpu;
  ready = true;
  frames = 0;
  started = now;
}

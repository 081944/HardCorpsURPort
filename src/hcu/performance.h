#pragma once
#include <cstdint>
#include <string>
namespace hcu::performance {
struct Sample {
  double fps;      // guest frames per second, 0 when the guest stopped swapping
  double frameMs;  // wall time between guest swaps
  double cpuMs;    // guest main thread CPU time per frame, <0 when unknown
  double gpuMs;    // GPU time per frame, <0 when unknown
  double processCpu;  // whole process CPU load in percent, <0 before first sample
  uint64_t frames;    // guest swaps since start
  bool paused;        // the port pause gate is holding the guest
};
void FrameSubmitted();
Sample Read();
std::string PanelText();
}

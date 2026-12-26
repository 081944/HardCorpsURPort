#pragma once

#include <string>

namespace hcu::driver {

struct DriverConfig {
  bool use_turnip = false;
  std::string driver_dir;
  std::string driver_name;
  std::string hook_lib_dir;
  bool enable_turbo = true;
};

void SetDriverConfig(const DriverConfig& config);
const DriverConfig& GetDriverConfig();
bool InitializeDriver();
bool IsTurnipActive();
void* GetVulkanInstanceProcAddr();
void ShutdownDriver();
void LogTextureCompressionSupport();

}  // namespace hcu::driver


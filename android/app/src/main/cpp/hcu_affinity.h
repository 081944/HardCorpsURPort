#pragma once
#include <string>
#include <string_view>

namespace hcu::affinity {
// The SDL launcher and workers inherit the middle cluster. HCU_AFFINITY
// (0, all or a hexadecimal mask) takes precedence over automatic placement.
std::string PinProcessToMiddleCores();
void ResetInheritedPrimeMask();
void ConfigureNamedThread(int tid, std::string_view name);
}  // namespace hcu::affinity

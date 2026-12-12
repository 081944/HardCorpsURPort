#pragma once
#include <filesystem>
#include <stdexcept>

namespace hcu::android {
inline const std::filesystem::path kRoot = "/storage/emulated/0/Games/HardCorpsUprising";
inline void PrepareDirectories() {
  for (const char* name : {"game", "user_data", "cache", "cache/mesa_shader_cache", "logs",
                           "Content/0000000000000000/58410A18/00000002"}) {
    std::filesystem::create_directories(kRoot / name);
  }
}
}  // namespace hcu::android

#pragma once
#include <array>
#include <fstream>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include "hcu_paths.h"

namespace hcu::android {
inline void InstallDlc(rex::system::KernelState& kernel) {
  const auto source = kRoot / "Content/0000000000000000/58410A18/00000002";
  const auto installed = kRoot / "user_data/0000000000000000/58410A18";
  for (const auto& entry : std::filesystem::directory_iterator(source)) {
    if (!entry.is_regular_file()) continue;
    // Reject packages for other titles or content types before invoking the SDK installer.
    std::array<uint8_t, 0x364> header{};
    std::ifstream file(entry.path(), std::ios::binary);
    if (!file.read(reinterpret_cast<char*>(header.data()), header.size())) {
      REXLOG_WARN("DLC header unreadable: {}", entry.path().filename().string());
      continue;
    }
    auto be32 = [&](size_t i) {
      return (uint32_t(header[i]) << 24) | (uint32_t(header[i + 1]) << 16) |
             (uint32_t(header[i + 2]) << 8) | uint32_t(header[i + 3]);
    };
    const auto signature = be32(0);
    if ((signature != 0x4C495645 && signature != 0x50495253 && signature != 0x434F4E20) ||
        be32(0x360) != 0x58410A18 || be32(0x344) != 2) {
      REXLOG_WARN("DLC package rejected: {}", entry.path().filename().string());
      continue;
    }
    const auto name = entry.path().filename();
    const auto metadata = installed / "Headers/00000002" / (name.string() + ".header");
    const auto info = installed / "00000002" / name / "info.dat";
    if (std::filesystem::is_regular_file(metadata) && std::filesystem::is_regular_file(info)) continue;
    const auto result = kernel.content_manager()->InstallContent(entry.path());
    if (result != 0) throw std::runtime_error("DLC installation failed: " + name.string());
    REXLOG_INFO("Installed DLC: {}", name.string());
  }
}
}  // namespace hcu::android

#pragma once
#include <rex/rex_app.h>
#include <rex/cvar.h>
#include <rex/input/flags.h>
#include <rex/input/input_system.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/user_profile.h>
#include "generated/android/hcu_init.h"
#include "hcu_paths.h"
#include "hcu_dlc.h"
#include "hcu_achievements_android.h"
#include "live_fix.h"
#include "title_start.h"
#include "d3d_capture.h"
#include "native_backend.h"

class HcuApp : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;
  static std::unique_ptr<rex::ui::WindowedApp> Create(rex::ui::WindowedAppContext& ctx) {
    return std::unique_ptr<HcuApp>(new HcuApp(ctx, "hcu", PPCImageConfig));
  }
 protected:
  void OnConfigurePaths(rex::PathConfig& paths) override {
    using hcu::android::kRoot;
    paths.game_data_root = kRoot / "game";
    paths.user_data_root = kRoot / "user_data";
    paths.cache_root = kRoot / "cache";
    paths.metadata_root = kRoot / "user_data/metadata";
    paths.config_path = kRoot / "hcu.toml";
    paths.update_data_root = kRoot / "updates";
  }
  void OnPreSetup(rex::RuntimeConfig& config) override {
    config.gpu_plugin = hcu::native_backend::Enabled()?"null":"xenos";
    REXCVAR_SET(input_backend, std::string("sdl"));
    rex::cvar::SetFlagByName("mnk_mode", "false");
  }
  void OnLoadXexImage(std::string& image) override { image = "game:\\default.xex"; }
  void OnPreLaunchModule() override {
    hcu::d3d::InitializeCapture(runtime()->memory());
    hcu::native_backend::Initialize(runtime()->memory());
    auto* kernel = runtime()->kernel_state();
    hcu::android::InstallDlc(*kernel);
    auto* profile = kernel->user_profile();
    hcu::live::Install({
        .stats_file = hcu::StatsFilePath(user_data_root(), 0x58410A18),
        .user = {profile->xuid(), profile->name()},
        .bridge = {.open_achievements = [] { hcu::android::RequestOpenAchievements(); }},
        .kernel = kernel,
    });
    hcu::android::AttachAchievements(kernel);
    hcu::SetTitleStartInputSystem(static_cast<rex::input::InputSystem*>(runtime()->input_system()));
  }
};

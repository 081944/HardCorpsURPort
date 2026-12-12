#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_events.h>
#include <android/log.h>
#include <jni.h>
#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/thread.h>
#include <rex/ui/windowed_app_context_sdl.h>
#include <algorithm>
#include <cstdlib>
#include <exception>
#include <map>
#include "hcu_app.h"
#include "hcu_driver.h"
#include "hcu_affinity.h"
#include "performance.h"

extern "C" JNIEXPORT jstring JNICALL Java_com_hcu_port_MainActivity_nativeGetPerformance(
    JNIEnv* env,jclass) {
  auto text=hcu::performance::PanelText();
  return env->NewStringUTF(text.c_str());
}

extern "C" SDLMAIN_DECLSPEC int SDLCALL SDL_main(int argc, char* argv[]) {
  try {
    using hcu::android::kRoot;
    hcu::android::PrepareDirectories();
    setenv("MESA_SHADER_CACHE_DIR", (kRoot / "cache/mesa_shader_cache").c_str(), 1);
    setenv("MESA_SHADER_CACHE_MAX_SIZE", "256M", 1);
    rex::memory::AndroidInitialize();
    rex::thread::AndroidInitialize();
    rex::filesystem::AndroidInitialize();
    hcu::affinity::PinProcessToMiddleCores();
    if (hcu::driver::GetDriverConfig().use_turnip && !hcu::driver::InitializeDriver()) {
      throw std::runtime_error("Selected Turnip driver could not be loaded");
    }
    auto remaining = rex::cvar::Init(argc, argv);
    for (auto [name, value] : std::initializer_list<std::pair<const char*, const char*>>{
             {"gpu_plugin", "xenos"}, {"license_mask", "1"}, {"mnk_mode", "false"},
             {"hid_mappings_file", ""}, {"video_mode_width", "853"}, {"video_mode_height", "480"},
             {"vsync", "true"}, {"resolution_scale", "1"}, {"async_shader_compilation", "false"},
             {"native_2x_msaa", "false"}, {"vulkan_dynamic_rendering", "false"},
             {"render_target_path_vulkan", "fbo"}, {"vulkan_pipeline_creation_threads", "2"},
             {"vulkan_sparse_shared_memory", "false"}, {"vulkan_push_constants_descriptors", "false"},
             {"vulkan_deferred_resolve_clears", "false"}, {"ignore_thread_affinities", "true"},
             {"ignore_thread_priorities", "true"}, {"audio_maxqframes", "64"}, {"log_level", "info"}}) {
      rex::cvar::SetFlagByName(name, value);
    }
    const auto config = kRoot / "hcu.toml";
    if (std::filesystem::exists(config)) rex::cvar::LoadConfig(config);
    // Paths are fixed after config loading so old PC configs cannot relocate user files.
    rex::cvar::SetFlagByName("game_data_root", (kRoot / "game").string());
    rex::cvar::SetFlagByName("user_data_root", (kRoot / "user_data").string());
    rex::cvar::SetFlagByName("cache_root", (kRoot / "cache").string());
    rex::cvar::SetFlagByName("log_file", (kRoot / "logs/hcu.log").string());
    rex::InitLoggingEarly();
    SDL_SetHintWithPriority(SDL_HINT_POLL_SENTINEL, "0", SDL_HINT_OVERRIDE);
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_HIDAPI, "0", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "openslES", SDL_HINT_OVERRIDE);
    rex::ui::SDLWindowedAppContext context;
    if (!context.Initialize()) throw std::runtime_error("SDL initialization failed");
    SDL_AddEventWatch([](void*, SDL_Event* event) -> bool {
      if (event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event->type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
        __android_log_print(ANDROID_LOG_INFO, "HcuInput", "SDL pad=%u button=%u down=%d",
                            event->gbutton.which, event->gbutton.button, event->gbutton.down);
      }
      return true;
    }, nullptr);
    auto app = HcuApp::Create(context);
    std::map<std::string, std::string> parsed;
    const auto& names = app->GetPositionalOptions();
    for (size_t i = 0; i < std::min(names.size(), remaining.size()); ++i) parsed[names[i]] = remaining[i];
    app->SetParsedArguments(std::move(parsed));
    if (!app->OnInitialize()) throw std::runtime_error("ReXGlue initialization failed (see Games/HardCorpsUprising/logs)");
    hcu::affinity::StartAffinitySupervisor();
    __android_log_print(ANDROID_LOG_INFO, "HcuDiagnostics", "Entering SDL message loop");
    int result = context.RunMainMessageLoop();
    app->InvokeOnDestroy();
    return result;
  } catch (const std::exception& error) {
    __android_log_print(ANDROID_LOG_ERROR, "HcuMain", "%s", error.what());
    return EXIT_FAILURE;
  }
}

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
#include "hcu_vibration_android.h"
#include "hcu_driver.h"
#include "hcu_affinity.h"
#include "performance.h"

extern "C" JNIEXPORT jstring JNICALL Java_com_hcu_port_MainActivity_nativeGetPerformance(
    JNIEnv* env,jclass) {
  auto text=hcu::performance::PanelText();
  return env->NewStringUTF(text.c_str());
}

// The pause menu holds the guest swap thread, so the game stops between frames
// and only the Android overlay keeps updating.
extern "C" JNIEXPORT void JNICALL Java_com_hcu_port_MainActivity_nativeSetPaused(
    JNIEnv*,jclass,jboolean paused) {
  hcu::native_backend::SetPaused(paused!=JNI_FALSE);
}

extern "C" JNIEXPORT void JNICALL Java_com_hcu_port_MainActivity_nativeSetBackgroundPaused(
    JNIEnv*,jclass,jboolean paused) {
  hcu::native_backend::SetBackgroundPaused(paused!=JNI_FALSE);
}

extern "C" void hcu_android_set_local_player(uint32_t player) {
  hcu::android::vibration::SetLocalPlayer(player);
}

extern "C" void hcu_android_on_player_damage() {
  hcu::android::vibration::OnPlayerDamage();
}

extern "C" JNIEXPORT jlong JNICALL Java_com_hcu_port_MainActivity_nativeWaitVibrationEvent(
    JNIEnv*, jclass, jint timeoutMs) {
  return static_cast<jlong>(hcu::android::vibration::WaitEvent(timeoutMs));
}

extern "C" JNIEXPORT void JNICALL Java_com_hcu_port_MainActivity_nativeWakeVibration(
    JNIEnv*, jclass) {
  hcu::android::vibration::WakeWaiter();
}

extern "C" JNIEXPORT jboolean JNICALL Java_com_hcu_port_MainActivity_nativeConsumeOpenAchievements(
    JNIEnv*, jclass) {
  return hcu::android::ConsumeOpenAchievements() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jstring JNICALL Java_com_hcu_port_MainActivity_nativePopAchievementToast(
    JNIEnv* env, jclass) {
  std::string line;
  if (!hcu::android::PopAchievementToast(line)) return nullptr;
  return env->NewStringUTF(line.c_str());
}

extern "C" JNIEXPORT jobjectArray JNICALL Java_com_hcu_port_AchievementsView_nativeListAchievements(
    JNIEnv* env, jclass) {
  const auto rows = hcu::android::ListAchievements();
  jclass stringClass = env->FindClass("java/lang/String");
  if (!stringClass) return nullptr;
  jobjectArray out = env->NewObjectArray(static_cast<jsize>(rows.size()), stringClass, nullptr);
  if (!out) return nullptr;
  for (size_t i = 0; i < rows.size(); ++i) {
    const auto& r = rows[i];
    std::string packed = std::to_string(r.id) + "\t" + r.label + "\t" + r.description + "\t" +
                         std::to_string(r.gamerscore) + "\t" + (r.unlocked ? "1" : "0") + "\t" +
                         std::to_string(r.image_id);
    jstring js = env->NewStringUTF(packed.c_str());
    env->SetObjectArrayElement(out, static_cast<jsize>(i), js);
    env->DeleteLocalRef(js);
  }
  return out;
}

extern "C" JNIEXPORT jbyteArray JNICALL Java_com_hcu_port_AchievementsView_nativeGetIcon(
    JNIEnv* env, jclass, jint imageId) {
  const auto bytes = hcu::android::ReadAchievementIcon(static_cast<uint32_t>(imageId));
  if (bytes.empty()) return nullptr;
  jbyteArray out = env->NewByteArray(static_cast<jsize>(bytes.size()));
  if (out) env->SetByteArrayRegion(out, 0, static_cast<jsize>(bytes.size()),
                                   reinterpret_cast<const jbyte*>(bytes.data()));
  return out;
}

// Second-screen sample: fps, frame ms, guest CPU ms, GPU ms, process CPU %,
// guest swaps, paused flag, draws, textures, pipelines.
extern "C" JNIEXPORT jdoubleArray JNICALL Java_com_hcu_port_MainActivity_nativeGetStats(
    JNIEnv* env,jclass) {
  const auto sample=hcu::performance::Read();
  uint32_t draws=0,textures=0,pipelines=0;
  hcu::native_backend::FrameCounters(draws,textures,pipelines);
  const jdouble values[10]={sample.fps,sample.frameMs,sample.cpuMs,sample.gpuMs,
                            sample.processCpu,double(sample.frames),
                            sample.paused?1.0:0.0,double(draws),double(textures),
                            double(pipelines)};
  jdoubleArray out=env->NewDoubleArray(10);
  if(out) env->SetDoubleArrayRegion(out,0,10,values);
  return out;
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
    if (hcu::driver::GetDriverConfig().use_turnip) {
      if (hcu::driver::InitializeDriver()) {
        hcu::driver::LogTextureCompressionSupport();
      } else {
        __android_log_print(ANDROID_LOG_WARN, "HcuMain",
                            "Turnip driver failed to load; falling back to system Vulkan");
      }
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
      } else if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND ||
                 event->type == SDL_EVENT_DID_ENTER_BACKGROUND) {
        hcu::native_backend::SetBackgroundPaused(true);
      } else if (event->type == SDL_EVENT_DID_ENTER_FOREGROUND) {
        hcu::native_backend::SetBackgroundPaused(false);
      } else if (event->type == SDL_EVENT_WINDOW_RESTORED ||
                 event->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
        hcu::native_backend::MarkSurfaceDirty();
      }
      return true;
    }, nullptr);
    auto app = HcuApp::Create(context);
    std::map<std::string, std::string> parsed;
    const auto& names = app->GetPositionalOptions();
    for (size_t i = 0; i < std::min(names.size(), remaining.size()); ++i) parsed[names[i]] = remaining[i];
    app->SetParsedArguments(std::move(parsed));
    if (!app->OnInitialize()) throw std::runtime_error("ReXGlue initialization failed (see Games/HardCorpsUprising/logs)");
    __android_log_print(ANDROID_LOG_INFO, "HcuDiagnostics", "Entering SDL message loop");
    int result = context.RunMainMessageLoop();
    app->InvokeOnDestroy();
    return result;
  } catch (const std::exception& error) {
    __android_log_print(ANDROID_LOG_ERROR, "HcuMain", "%s", error.what());
    return EXIT_FAILURE;
  }
}

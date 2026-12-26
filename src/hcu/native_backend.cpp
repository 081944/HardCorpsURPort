#include "native_backend.h"
#include "hcu_paths.h"
#include "tools/native_renderer/hcu_layout.h"

namespace hcu::driver {
void* GetVulkanInstanceProcAddr();
bool IsTurnipActive();
}
#include <rex/logging.h>
#include <rex/memory.h>
#include <SDL3/SDL.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <memory>
#include <mutex>
#include <thread>

REXCVAR_DEFINE_BOOL(hcu_native_renderer, true, "HCU", "Render intercepted D3D calls directly with native Vulkan");

namespace hcu::native_backend {
namespace {
std::unique_ptr<native::Renderer> renderer;
SDL_Window* window=nullptr;
ANativeWindow* activeWindow=nullptr;
ANativeWindow* pendingWindow=nullptr;
ANativeWindow* surfaceFactoryWindow=nullptr;
bool frameOpen=false;
std::atomic<uint32_t> requestedHeight{0};
std::atomic<bool> smoothSprites{true};
std::atomic<bool> powerSaving{true};
std::atomic<bool> surfaceDirty{false};

void BeginFrameIfNeeded() {
  if (frameOpen) return;
  renderer->SetRenderHeight(requestedHeight.load(std::memory_order_relaxed));
  renderer->SetSpriteSmoothing(smoothSprites.load(std::memory_order_relaxed));
  renderer->SetPowerSaving(powerSaving.load(std::memory_order_relaxed));
  renderer->BeginFrame();
  frameOpen=true;
}
std::atomic<double> gpuMs{-1};
// The guest swap runs on the guest thread, so holding it here stops the game
// between frames instead of only stopping presentation.
std::mutex pauseMutex;
std::condition_variable pauseSignal;
bool menuPaused=false;
bool backgroundPaused=false;
bool exiting=false;
uint32_t U32(const uint8_t* p,size_t offset) {uint32_t v;std::memcpy(&v,p+offset,4);return v;}
uint64_t U64(const uint8_t* p,size_t offset) {uint64_t v;std::memcpy(&v,p+offset,8);return v;}
ANativeWindow* AcquirePendingWindow() {
  std::lock_guard lock(pauseMutex);
  if (pendingWindow) {
    ANativeWindow_acquire(pendingWindow);
    return pendingWindow;
  }
  return nullptr;
}
ANativeWindow* FallbackSdlWindow() {
  if(!window) return nullptr;
  auto* w = static_cast<ANativeWindow*>(SDL_GetPointerProperty(
      SDL_GetWindowProperties(window),SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER,nullptr));
  if (w) ANativeWindow_acquire(w);
  return w;
}
VkSurfaceKHR MakeSurface(VkInstance instance) {
  ANativeWindow* nativeWindow = surfaceFactoryWindow;
  if(!nativeWindow) return VK_NULL_HANDLE;
  VkAndroidSurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
  info.window=nativeWindow;
  VkSurfaceKHR surface=VK_NULL_HANDLE;
  VkResult r = vkCreateAndroidSurfaceKHR(instance,&info,nullptr,&surface);
  if (r != VK_SUCCESS) {
    REXLOG_ERROR("HCU native Vulkan: vkCreateAndroidSurfaceKHR failed ({}) for window={}", int(r), static_cast<const void*>(nativeWindow));
    return VK_NULL_HANDLE;
  }
  return surface;
}
}
extern "C" JNIEXPORT void JNICALL Java_com_hcu_port_MainActivity_nativeSetSurface(
    JNIEnv* env, jclass, jobject surface) {
  ANativeWindow* next = surface ? ANativeWindow_fromSurface(env, surface) : nullptr;
  {
    std::lock_guard lock(pauseMutex);
    if (pendingWindow == next) {
      if (next) ANativeWindow_release(next);
      return;
    }
    if (pendingWindow) ANativeWindow_release(pendingWindow);
    pendingWindow = next;
    surfaceDirty.store(true, std::memory_order_relaxed);
    REXLOG_INFO("HCU native surface updated: window={}", static_cast<const void*>(pendingWindow));
  }
  pauseSignal.notify_all();
}
extern "C" JNIEXPORT void JNICALL Java_com_hcu_port_MainActivity_nativeSetExiting(
    JNIEnv*, jclass) {
  {
    std::lock_guard lock(pauseMutex);
    exiting = true;
  }
  pauseSignal.notify_all();
}
extern "C" JNIEXPORT void JNICALL Java_com_hcu_port_PauseMenuView_nativeSetPowerSaving(
    JNIEnv*, jclass, jboolean enabled) {
  powerSaving.store(enabled == JNI_TRUE, std::memory_order_relaxed);
}
extern "C" JNIEXPORT void JNICALL Java_com_hcu_port_PauseMenuView_nativeSetSpriteSmoothing(
    JNIEnv*, jclass, jboolean enabled) {
  smoothSprites.store(enabled == JNI_TRUE, std::memory_order_relaxed);
}
extern "C" JNIEXPORT void JNICALL Java_com_hcu_port_RenderResolution_nativeSetHeight(
    JNIEnv*, jclass, jint height) {
  // The Android menu may be changing a setting while Present is paused.
  // Only the guest thread may touch renderer resources.
  if (height == 0 || height == 720 || height == 900 || height == 1080)
    requestedHeight.store(uint32_t(height), std::memory_order_relaxed);
}
bool Enabled() {return REXCVAR_GET(hcu_native_renderer);}
void Initialize(rex::memory::Memory* memory) {
  if(!Enabled() || renderer) return;
  int count=0;
  auto** windows=SDL_GetWindows(&count);
  window=count?windows[0]:nullptr;
  SDL_free(windows);
  if(!window) {REXLOG_ERROR("HCU native Vulkan: no SDL window");return;}
  int width=1280,height=720;
  SDL_GetWindowSizeInPixels(window,&width,&height);
  auto candidate=std::make_unique<native::Renderer>();
  candidate->log=[](const char* message){REXLOG_INFO("HCU native Vulkan: {}",message);};
  ANativeWindow* initWindow = AcquirePendingWindow();
  if (!initWindow) initWindow = FallbackSdlWindow();
  surfaceFactoryWindow = initWindow;
  auto* loader = reinterpret_cast<PFN_vkGetInstanceProcAddr>(hcu::driver::GetVulkanInstanceProcAddr());
  if (loader) {
    REXLOG_INFO("HCU native Vulkan: using custom Turnip loader ({})", reinterpret_cast<const void*>(loader));
  }
  if(!candidate->Init(loader,{VK_KHR_SURFACE_EXTENSION_NAME,VK_KHR_ANDROID_SURFACE_EXTENSION_NAME},MakeSurface,width,height)) {
    surfaceFactoryWindow = nullptr;
    if (initWindow) ANativeWindow_release(initWindow);
    REXLOG_ERROR("HCU native Vulkan initialization failed: {}",candidate->error());return;
  }
  surfaceFactoryWindow = nullptr;
  candidate->SetLayoutSource(hcu::native_layout::Layout);
  candidate->SetShaderSource([](uint64_t hash,bool vertex) {
    char name[64];std::snprintf(name,sizeof(name),"%016llX_%s.spv",(unsigned long long)hash,vertex?"vs":"ps");
    std::ifstream file(hcu::android::kRoot/"cache/native_renderer/spirv"/name,std::ios::binary|std::ios::ate);
    if(!file) {REXLOG_ERROR("HCU native Vulkan missing shader {}",name);return std::vector<uint32_t>{};}
    auto size=file.tellg();std::vector<uint32_t> code(size_t(size)/4);
    file.seekg(0);file.read(reinterpret_cast<char*>(code.data()),code.size()*4);return code;
  });
  candidate->SetMemory([memory](uint32_t pa,uint32_t size)->const uint8_t* {
    return uint64_t(pa)+size<=0x20000000ull?memory->physical_membase()+pa:nullptr;
  });
  renderer=std::move(candidate);
  activeWindow=initWindow;
  REXLOG_INFO("HCU native Vulkan LIVE ready {}x{} window={}; Xenos drawing disabled",width,height,static_cast<const void*>(activeWindow));
}
void SubmitDraw(native::DrawCall call) {
  if (!renderer) return;
  BeginFrameIfNeeded();
  uint64_t signature=0xcbf29ce484222325ull;
  for(uint32_t k=52;k<call.declarationSize;++k)
    if((k-52)%12!=11) signature=(signature^call.declaration[k])*0x100000001b3ull;
  call.layoutHash=signature;
  renderer->Draw(call);
}
void Submit(const uint8_t* d,uint32_t size) {
  if(!renderer || size<140) return;
  const uint32_t entry=U32(d,8),stateSize=U32(d,136),declSize=U32(d,132);
  if(stateSize!=native::kStateEnd-native::kStateBegin || 140ull+stateSize+declSize>size) return;
  const uint8_t* state=d+140;
  if(entry<4) {
    native::DrawCall call{state,entry,U32(d,20),U32(d,24),U32(d,28),U32(d,32),U64(d,100),U64(d,108),U32(d,120),U32(d,124)};
    if(entry==2) {call.entry=1;call.startIndex=call.baseVertex;call.baseVertex=0;}
    else if(entry==3) {call.entry=0;call.startIndex=0;}
    call.declaration=d+140+stateSize;call.declarationSize=declSize;
    SubmitDraw(call);return;
  }
  std::array<const uint8_t*,6> pointers{};std::array<uint32_t,6> lengths{};
  size_t q=140+stateSize+declSize;
  for(uint32_t k=0;k<6;++k) {
    if(q+4>size) return;
    lengths[k]=U32(d,q);q+=4;if(q+lengths[k]>size) return;
    pointers[k]=lengths[k]?d+q:nullptr;q+=lengths[k];
  }
  double depth;std::memcpy(&depth,d+84,8);
  SubmitTarget(state, entry, U32(d,20), lengths[0]>=16 ? pointers[0] : nullptr,
               lengths[1]>=(entry==4 ? 16u : 52u) ? pointers[1] : nullptr, depth, U32(d,36));
}

// Consume borrowed D3D state immediately. The renderer retains only decoded values.
void SubmitTarget(const uint8_t* state, uint32_t entry, uint32_t flags, const uint8_t* rectData,
                  const uint8_t* value, double depth, uint32_t stencil) {
  if (!renderer) return;
  BeginFrameIfNeeded();
  if (entry==4 && (flags&63)) {
    uint32_t argb=0;
    if (value) {
      uint32_t channels[4];
      for (uint32_t k=0;k<4;++k) {
        auto bits=xenos::BE32(value+k*4);float channel;std::memcpy(&channel,&bits,4);
        channels[k]=uint32_t(std::clamp(channel,0.f,1.f)*255+.5f);
      }
      argb=channels[3]<<24|channels[0]<<16|channels[1]<<8|channels[2];
    }
    renderer->Clear(state,argb,(flags&15?1u:0u)|(flags&16?2u:0u)|(flags&32?4u:0u),float(depth),stencil);
  } else if (entry==5 && value) {
    int32_t rect[4];
    if (rectData)
      for (uint32_t k=0;k<4;++k) rect[k]=int32_t(xenos::BE32(rectData+k*4));
    // 0x200 copies the scene before bloom. 0x100 is the final guest present.
    renderer->Resolve(state,rectData?rect:nullptr,value+28,(flags&4)!=0,flags==0x200);
    auto destination=xenos::DecodeFetch(value+28);
    if(destination.width==1280 && destination.height==720 && destination.format==6)
      renderer->SetPresentTarget(native::Renderer::TargetOf(state));
  }
}
void Present() {
  ANativeWindow* current = nullptr;
  {
    std::unique_lock lock(pauseMutex);
    while (!exiting && (menuPaused || backgroundPaused || !pendingWindow)) {
      if ((backgroundPaused || !pendingWindow) && renderer && renderer->hasSwapchain()) {
        lock.unlock();
        renderer->DetachSurface();
        if (activeWindow) {
          ANativeWindow_release(activeWindow);
          activeWindow = nullptr;
        }
        surfaceDirty.store(true, std::memory_order_relaxed);
        REXLOG_INFO("HCU native Vulkan surface detached (background)");
        lock.lock();
        continue;
      }
      pauseSignal.wait(lock);
    }
    if (exiting) {
      if (renderer && frameOpen) {
        renderer->DiscardFrame();
        frameOpen = false;
      }
      return;
    }
    current = pendingWindow;
    if (current) ANativeWindow_acquire(current);
  }
  if(!renderer || !frameOpen) {
    if (current) ANativeWindow_release(current);
    return;
  }
  if (!current) {
    renderer->DiscardFrame();
    frameOpen = false;
    surfaceDirty.store(true, std::memory_order_relaxed);
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
    return;
  }
  if (current != activeWindow || surfaceDirty.load(std::memory_order_relaxed) ||
      renderer->stale() || !renderer->hasSwapchain()) {
    surfaceFactoryWindow = current;
    bool ok = renderer->Recreate(MakeSurface);
    surfaceFactoryWindow = nullptr;
    if (!ok) {
      REXLOG_WARN("HCU native Vulkan surface recreate deferred: {} (window={})", renderer->error(), static_cast<const void*>(current));
      ANativeWindow_release(current);
      renderer->DiscardFrame();
      frameOpen = false;
      surfaceDirty.store(true, std::memory_order_relaxed);
      std::this_thread::sleep_for(std::chrono::milliseconds(16));
      return;
    }
    if (activeWindow) ANativeWindow_release(activeWindow);
    activeWindow = current;  // transfer acquired ref
    surfaceDirty.store(false, std::memory_order_relaxed);
    REXLOG_INFO("HCU native Vulkan swapchain recreated (window={})", static_cast<const void*>(activeWindow));
  } else {
    ANativeWindow_release(current);
  }
  renderer->EndFrame(nullptr);frameOpen=false;
  gpuMs.store(renderer->GpuMs(),std::memory_order_relaxed);
  static uint32_t frames=0;
  if(++frames%120==0) {
    const auto& s=renderer->stats();
    REXLOG_INFO("HCU native LIVE frame={} draws={} skipped={} GPU={:.2f}ms record={:.2f}ms wait={:.2f}ms textures={} pipelines={} evictions={} resourceFailures={}",frames,s.draws,s.skipped,renderer->GpuMs(),s.recordMs,s.waitMs,s.textures,s.pipelines,s.evictions,s.resourceFailures);
    for(const auto& [reason,n]:renderer->TakeSkipReasons()) REXLOG_WARN("HCU native skip {}: {}",n,reason);
    renderer->TakeNotes();
  }
}
void SetPaused(bool value) {
  std::lock_guard lock(pauseMutex);
  if(menuPaused==value) return;
  menuPaused=value;
  REXLOG_INFO("HCU pause={}",menuPaused);
  if(!menuPaused && !backgroundPaused) pauseSignal.notify_all();
}
void SetBackgroundPaused(bool value) {
  std::lock_guard lock(pauseMutex);
  if(backgroundPaused==value) return;
  backgroundPaused=value;
  surfaceDirty.store(true, std::memory_order_relaxed);
  REXLOG_INFO("HCU backgroundPause={}",backgroundPaused);
  if(!menuPaused && !backgroundPaused) pauseSignal.notify_all();
}
void MarkSurfaceDirty() {
  surfaceDirty.store(true, std::memory_order_relaxed);
}
bool Paused() {
  std::lock_guard lock(pauseMutex);
  return menuPaused || backgroundPaused;
}
void FrameCounters(uint32_t& draws,uint32_t& textures,uint32_t& pipelines) {
  draws=textures=pipelines=0;
  if(!renderer) return;
  const auto& s=renderer->stats();
  draws=s.draws;textures=s.textures;pipelines=s.pipelines;
}
double GpuMs() {return gpuMs.load(std::memory_order_relaxed);}
}

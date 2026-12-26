#include "hcu_driver.h"
#include "hcu_paths.h"

#if defined(__ANDROID__)

#include <adrenotools/driver.h>
#include <SDL3/SDL.h>
#include <jni.h>
#include <vulkan/vulkan.h>

#include <android/log.h>
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <vector>

#define LOG_TAG "HcuDriver"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)

namespace hcu::driver {

namespace {

static DriverConfig g_driver_config;
static std::mutex g_driver_mutex;
static void* g_adrenotools_vulkan_handle = nullptr;

static void* (*g_real_dlopen)(const char* filename, int flags) = nullptr;
static int (*g_real_dlclose)(void* handle) = nullptr;

static void* HookedDlopen(const char* filename, int flags) {
  if (filename && g_adrenotools_vulkan_handle) {
    if (strstr(filename, "libvulkan.so") != nullptr || strcmp(filename, "vulkan") == 0) {
      LOGI("HookedDlopen: Intercepted '%s' -> AdrenoTools Turnip handle (%p)",
           filename, g_adrenotools_vulkan_handle);
      return g_adrenotools_vulkan_handle;
    }
  }
  if (!g_real_dlopen) {
    g_real_dlopen = reinterpret_cast<void* (*)(const char*, int)>(dlsym(RTLD_DEFAULT, "dlopen"));
  }
  return g_real_dlopen ? g_real_dlopen(filename, flags) : nullptr;
}

static int HookedDlclose(void* handle) {
  if (handle && g_adrenotools_vulkan_handle && handle == g_adrenotools_vulkan_handle) {
    LOGI("HookedDlclose: Preserving Turnip handle (%p)", handle);
    return 0;
  }
  if (!g_real_dlclose) {
    g_real_dlclose = reinterpret_cast<int (*)(void*)>(dlsym(RTLD_DEFAULT, "dlclose"));
  }
  return g_real_dlclose ? g_real_dlclose(handle) : 0;
}

static bool PatchGotSlot(void* target_addr, void* new_func, void** old_func) {
  if (!target_addr) return false;
  uintptr_t page_size = sysconf(_SC_PAGESIZE);
  uintptr_t addr = reinterpret_cast<uintptr_t>(target_addr);
  uintptr_t page_start = addr & ~(page_size - 1);

  if (mprotect(reinterpret_cast<void*>(page_start), page_size * 2, PROT_READ | PROT_WRITE) != 0) {
    LOGE("mprotect failed on GOT slot %p: %s", target_addr, strerror(errno));
    return false;
  }

  if (old_func && !*old_func) {
    *old_func = *reinterpret_cast<void**>(target_addr);
  }
  *reinterpret_cast<void**>(target_addr) = new_func;
  return true;
}

static void ScanLibraryGot(const struct dl_phdr_info* info, void**& out_got_dlopen, void**& out_got_dlclose) {
  ElfW(Addr) base = info->dlpi_addr;
  const ElfW(Phdr)* dynamic_phdr = nullptr;
  for (int i = 0; i < info->dlpi_phnum; ++i) {
    if (info->dlpi_phdr[i].p_type == PT_DYNAMIC) {
      dynamic_phdr = &info->dlpi_phdr[i];
      break;
    }
  }
  if (!dynamic_phdr) return;

  const ElfW(Dyn)* dyn = reinterpret_cast<const ElfW(Dyn)*>(base + dynamic_phdr->p_vaddr);
  const ElfW(Rela)* jmprel = nullptr;
  size_t pltrelsz = 0;
  const ElfW(Rela)* rela = nullptr;
  size_t relasz = 0;
  const ElfW(Sym)* symtab = nullptr;
  const char* strtab = nullptr;

  for (; dyn->d_tag != DT_NULL; ++dyn) {
    switch (dyn->d_tag) {
      case DT_JMPREL:
        jmprel = reinterpret_cast<const ElfW(Rela)*>(
            dyn->d_un.d_ptr < base ? base + dyn->d_un.d_ptr : dyn->d_un.d_ptr);
        break;
      case DT_PLTRELSZ:
        pltrelsz = dyn->d_un.d_val;
        break;
      case DT_RELA:
        rela = reinterpret_cast<const ElfW(Rela)*>(
            dyn->d_un.d_ptr < base ? base + dyn->d_un.d_ptr : dyn->d_un.d_ptr);
        break;
      case DT_RELASZ:
        relasz = dyn->d_un.d_val;
        break;
      case DT_SYMTAB:
        symtab = reinterpret_cast<const ElfW(Sym)*>(
            dyn->d_un.d_ptr < base ? base + dyn->d_un.d_ptr : dyn->d_un.d_ptr);
        break;
      case DT_STRTAB:
        strtab = reinterpret_cast<const char*>(
            dyn->d_un.d_ptr < base ? base + dyn->d_un.d_ptr : dyn->d_un.d_ptr);
        break;
    }
  }

  auto scan_relas = [&](const ElfW(Rela)* r, size_t sz) {
    if (!r || !symtab || !strtab) return;
    size_t count = sz / sizeof(ElfW(Rela));
    for (size_t i = 0; i < count; ++i) {
      uint32_t sym_idx = ELF64_R_SYM(r[i].r_info);
      const char* sym_name = strtab + symtab[sym_idx].st_name;
      if (strcmp(sym_name, "dlopen") == 0 && !out_got_dlopen) {
        out_got_dlopen = reinterpret_cast<void**>(base + r[i].r_offset);
      } else if (strcmp(sym_name, "dlclose") == 0 && !out_got_dlclose) {
        out_got_dlclose = reinterpret_cast<void**>(base + r[i].r_offset);
      }
    }
  };

  scan_relas(jmprel, pltrelsz);
  scan_relas(rela, relasz);
}

static int DlIteratePatchDlopenCallback(struct dl_phdr_info* info, size_t, void*) {
  if (!info || !info->dlpi_name || info->dlpi_name[0] == '\0') {
    return 0;
  }

  const char* name = info->dlpi_name;
  bool is_target = (strstr(name, "libhcu") != nullptr) ||
                   (strstr(name, "librexruntime") != nullptr) ||
                   (strstr(name, "librexgpu-xenos") != nullptr) ||
                   (strstr(name, "libSDL3") != nullptr);
  if (!is_target) return 0;

  void** got_dlopen = nullptr;
  void** got_dlclose = nullptr;
  ScanLibraryGot(info, got_dlopen, got_dlclose);

  if (got_dlopen) {
    void* old_func = nullptr;
    if (PatchGotSlot(got_dlopen, reinterpret_cast<void*>(HookedDlopen), &old_func)) {
      LOGI("Hooked dlopen in %s (GOT: %p)", name, got_dlopen);
      if (!g_real_dlopen && old_func) {
        g_real_dlopen = reinterpret_cast<void* (*)(const char*, int)>(old_func);
      }
    }
  }

  if (got_dlclose) {
    void* old_func = nullptr;
    if (PatchGotSlot(got_dlclose, reinterpret_cast<void*>(HookedDlclose), &old_func)) {
      LOGI("Hooked dlclose in %s (GOT: %p)", name, got_dlclose);
      if (!g_real_dlclose && old_func) {
        g_real_dlclose = reinterpret_cast<int (*)(void*)>(old_func);
      }
    }
  }

  return 0;
}

}  // namespace

#ifdef HCU_RENUT
extern "C" __attribute__((visibility("default"))) void* plume_android_vulkan_library() {
  return g_adrenotools_vulkan_handle;
}
#endif

void SetDriverConfig(const DriverConfig& config) {
  std::lock_guard<std::mutex> lock(g_driver_mutex);
  g_driver_config = config;
  LOGI("DriverConfig: use_turnip=%d, dir='%s', name='%s', turbo=%d",
       config.use_turnip, config.driver_dir.c_str(), config.driver_name.c_str(), config.enable_turbo);
}

const DriverConfig& GetDriverConfig() {
  std::lock_guard<std::mutex> lock(g_driver_mutex);
  return g_driver_config;
}

bool InitializeDriver() {
  std::lock_guard<std::mutex> lock(g_driver_mutex);

  if (g_adrenotools_vulkan_handle != nullptr) {
    return true;
  }
  if (!g_driver_config.use_turnip) {
#ifdef HCU_RENUT
    LOGE("Turnip is required by this Renut build; enable a compatible custom driver.");
#else
    LOGI("Turnip disabled; using system Vulkan driver.");
#endif
    return false;
  }

  std::string driver_dir = g_driver_config.driver_dir;
  if (!driver_dir.empty() && driver_dir.back() != '/') {
    driver_dir += '/';
  }
  std::string driver_name = g_driver_config.driver_name.empty()
                                ? "vulkan.adreno.so"
                                : g_driver_config.driver_name;
  std::string full_path = driver_dir + driver_name;

  std::error_code ec;
  if (!std::filesystem::exists(full_path, ec)) {
    LOGE("Custom driver missing at '%s'.", full_path.c_str());
    return false;
  }

  std::string cache_dir = (hcu::android::kRoot / "cache/mesa_shader_cache").string();
  ec.clear();
  std::filesystem::create_directories(cache_dir, ec);
  setenv("MESA_SHADER_CACHE_DIR", cache_dir.c_str(), 1);
  setenv("MESA_DISK_CACHE_SINGLE_FILE", "1", 1);

  void* handle = adrenotools_open_libvulkan(
      RTLD_NOW,
      ADRENOTOOLS_DRIVER_CUSTOM,
      nullptr,
      g_driver_config.hook_lib_dir.c_str(),
      driver_dir.c_str(),
      driver_name.c_str(),
      nullptr,
      nullptr);

  if (!handle) {
    LOGE("adrenotools_open_libvulkan failed for '%s'.", full_path.c_str());
    return false;
  }

  g_adrenotools_vulkan_handle = handle;
  LOGI("AdrenoTools Turnip opened: %p", handle);

  if (!g_real_dlopen) {
    g_real_dlopen = reinterpret_cast<void* (*)(const char*, int)>(dlsym(RTLD_DEFAULT, "dlopen"));
  }
  dl_iterate_phdr(DlIteratePatchDlopenCallback, nullptr);
  SDL_SetHint("SDL_VULKAN_LIBRARY", "libvulkan.so");

  if (g_driver_config.enable_turbo) {
    adrenotools_set_turbo(true);
  }
  return true;
}

bool IsTurnipActive() {
  std::lock_guard<std::mutex> lock(g_driver_mutex);
  return g_adrenotools_vulkan_handle != nullptr;
}

void* GetVulkanInstanceProcAddr() {
  std::lock_guard<std::mutex> lock(g_driver_mutex);
  if (!g_adrenotools_vulkan_handle) return nullptr;
  return dlsym(g_adrenotools_vulkan_handle, "vkGetInstanceProcAddr");
}

void ShutdownDriver() {
#ifndef HCU_RENUT
  std::lock_guard<std::mutex> lock(g_driver_mutex);
  if (g_adrenotools_vulkan_handle) {
    void* handle = g_adrenotools_vulkan_handle;
    g_adrenotools_vulkan_handle = nullptr;
    if (!g_real_dlclose) {
      g_real_dlclose = reinterpret_cast<int (*)(void*)>(dlsym(RTLD_DEFAULT, "dlclose"));
    }
    if (g_real_dlclose) {
      g_real_dlclose(handle);
    }
  }
#else
  // Renut's static Vulkan state can still call the driver during process teardown.
  // Keep the loader reference for the lifetime of this Android process.
#endif
}

void LogTextureCompressionSupport() {
  void* vk_lib = g_adrenotools_vulkan_handle;
  if (!vk_lib) vk_lib = dlopen("libvulkan.so", RTLD_NOW);
  if (!vk_lib) {
    LOGW("Failed to dlopen libvulkan.so: %s", dlerror());
    return;
  }
  auto pfn_get = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(vk_lib, "vkGetInstanceProcAddr"));
  if (!pfn_get) return;
  auto pfn_create = reinterpret_cast<PFN_vkCreateInstance>(pfn_get(VK_NULL_HANDLE, "vkCreateInstance"));
  if (!pfn_create) return;

  VkApplicationInfo app_info{};
  app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app_info.pApplicationName = "HcuGpuCaps";
  app_info.apiVersion = VK_API_VERSION_1_0;

  VkInstanceCreateInfo inst_info{};
  inst_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  inst_info.pApplicationInfo = &app_info;

  VkInstance instance = VK_NULL_HANDLE;
  if (pfn_create(&inst_info, nullptr, &instance) != VK_SUCCESS || !instance) return;

  auto pfn_enum = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(pfn_get(instance, "vkEnumeratePhysicalDevices"));
  auto pfn_props = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(pfn_get(instance, "vkGetPhysicalDeviceProperties"));
  auto pfn_feats = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures>(pfn_get(instance, "vkGetPhysicalDeviceFeatures"));
  auto pfn_destroy = reinterpret_cast<PFN_vkDestroyInstance>(pfn_get(instance, "vkDestroyInstance"));

  if (pfn_enum && pfn_props && pfn_feats) {
    uint32_t count = 0;
    pfn_enum(instance, &count, nullptr);
    if (count > 0) {
      std::vector<VkPhysicalDevice> devs(count);
      pfn_enum(instance, &count, devs.data());
      for (uint32_t i = 0; i < count; ++i) {
        VkPhysicalDeviceProperties props{};
        VkPhysicalDeviceFeatures feats{};
        pfn_props(devs[i], &props);
        pfn_feats(devs[i], &feats);
        LOGI("GPU[%u]: %s (driver=0x%x, API=%u.%u.%u) BC=%d ETC2=%d ASTC=%d",
             i, props.deviceName, props.driverVersion,
             VK_VERSION_MAJOR(props.apiVersion),
             VK_VERSION_MINOR(props.apiVersion),
             VK_VERSION_PATCH(props.apiVersion),
             feats.textureCompressionBC,
             feats.textureCompressionETC2,
             feats.textureCompressionASTC_LDR);
      }
    }
  }
  if (pfn_destroy) pfn_destroy(instance, nullptr);
  if (vk_lib != g_adrenotools_vulkan_handle && g_real_dlclose) g_real_dlclose(vk_lib);
}

}  // namespace hcu::driver

extern "C" JNIEXPORT void JNICALL
Java_com_hcu_port_MainActivity_nativeSetDriverConfig(
    JNIEnv* env, jclass,
    jstring driverDir, jstring driverName, jstring hookLibDir,
    jboolean useTurnip, jboolean enableTurbo) {
  hcu::driver::DriverConfig cfg;
  cfg.use_turnip = useTurnip;
  cfg.enable_turbo = enableTurbo;

  if (driverDir) {
    const char* s = env->GetStringUTFChars(driverDir, nullptr);
    if (s) { cfg.driver_dir = s; env->ReleaseStringUTFChars(driverDir, s); }
  }
  if (driverName) {
    const char* s = env->GetStringUTFChars(driverName, nullptr);
    if (s) { cfg.driver_name = s; env->ReleaseStringUTFChars(driverName, s); }
  }
  if (hookLibDir) {
    const char* s = env->GetStringUTFChars(hookLibDir, nullptr);
    if (s) { cfg.hook_lib_dir = s; env->ReleaseStringUTFChars(hookLibDir, s); }
  }

  hcu::driver::SetDriverConfig(cfg);
}

#else

namespace hcu::driver {
void SetDriverConfig(const DriverConfig&) {}
const DriverConfig& GetDriverConfig() { static DriverConfig cfg; return cfg; }
bool InitializeDriver() { return false; }
bool IsTurnipActive() { return false; }
void* GetVulkanInstanceProcAddr() { return nullptr; }
void ShutdownDriver() {}
void LogTextureCompressionSupport() {}
}  // namespace hcu::driver

#endif


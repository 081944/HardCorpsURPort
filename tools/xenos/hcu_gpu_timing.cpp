#include "hcu_gpu_timing.h"
#include <array>
#include <map>
#include <mutex>
#include <vector>
#include <rex/logging.h>

namespace hcu::gpu_timing {
namespace {
constexpr uint32_t kSlots=256;
struct Slot { uint64_t submission=0, frame=0; };
struct Frame { uint32_t pending=0; double ns=0; bool closed=false, valid=true; };
std::array<Slot,kSlots> slots;
std::map<uint64_t,Frame> frames;
VkDevice owner=VK_NULL_HANDLE;
VkQueryPool pool=VK_NULL_HANDLE;
PFN_vkCmdWriteTimestamp writeTimestamp=nullptr;
PFN_vkCmdResetQueryPool resetQueries=nullptr;
PFN_vkGetQueryPoolResults getResults=nullptr;
double period=0;
uint64_t mask=UINT64_MAX;
bool initialized=false;
std::mutex publishedMutex;
double totalNs=0;
uint64_t totalFrames=0;

void PublishReady() {
  for(auto it=frames.begin();it!=frames.end();) {
    auto& f=it->second;
    if(!f.closed || f.pending) {++it;continue;}
    if(f.valid) {std::lock_guard lock(publishedMutex);totalNs+=f.ns;++totalFrames;}
    it=frames.erase(it);
  }
}
void Initialize(const rex::ui::vulkan::VulkanDevice* d) {
  initialized=true;owner=d->device();
  const auto& instance=d->vulkan_instance()->functions();
  VkPhysicalDeviceProperties properties{};
  instance.vkGetPhysicalDeviceProperties(d->physical_device(),&properties);
  uint32_t count=0;
  instance.vkGetPhysicalDeviceQueueFamilyProperties(d->physical_device(),&count,nullptr);
  std::vector<VkQueueFamilyProperties> queues(count);
  instance.vkGetPhysicalDeviceQueueFamilyProperties(d->physical_device(),&count,queues.data());
  uint32_t family=d->queue_family_graphics_compute();
  if(family>=count || !queues[family].timestampValidBits || !properties.limits.timestampPeriod) return;
  period=properties.limits.timestampPeriod;
  uint32_t bits=queues[family].timestampValidBits;
  mask=bits>=64?UINT64_MAX:(uint64_t(1)<<bits)-1;
  auto proc=instance.vkGetDeviceProcAddr;
  writeTimestamp=reinterpret_cast<PFN_vkCmdWriteTimestamp>(proc(owner,"vkCmdWriteTimestamp"));
  resetQueries=reinterpret_cast<PFN_vkCmdResetQueryPool>(proc(owner,"vkCmdResetQueryPool"));
  getResults=reinterpret_cast<PFN_vkGetQueryPoolResults>(proc(owner,"vkGetQueryPoolResults"));
  if(!writeTimestamp || !resetQueries || !getResults) return;
  VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
  info.queryType=VK_QUERY_TYPE_TIMESTAMP;info.queryCount=kSlots*2;
  if(d->functions().vkCreateQueryPool(owner,&info,nullptr,&pool)!=VK_SUCCESS) {pool=VK_NULL_HANDLE;return;}
  REXLOG_INFO("HCU GPU timing: {} timestamp bits, period {} ns, asynchronous per-submission queries",bits,period);
}
}
uint32_t Begin(const rex::ui::vulkan::VulkanDevice* d,VkCommandBuffer command,
               uint64_t submission,uint64_t frame,uint64_t completed) {
  if(!initialized) Initialize(d);
  if(!pool || d->device()!=owner) return 0;
  for(uint32_t i=0;i<kSlots;++i) {
    auto& s=slots[i];
    if(!s.submission || s.submission>completed) continue;
    uint64_t result[4]{};
    // Availability + 64-bit values; never WAIT and never block the render loop.
    VkResult status=getResults(owner,pool,i*2,2,sizeof(result),result,16,
                              VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    auto& f=frames[s.frame];
    if(status==VK_SUCCESS && result[1] && result[3]) f.ns+=double((result[2]-result[0])&mask)*period;
    else f.valid=false;
    if(f.pending) --f.pending;
    s={};
  }
  PublishReady();
  for(uint32_t i=0;i<kSlots;++i) if(!slots[i].submission) {
    slots[i]={submission,frame};++frames[frame].pending;
    resetQueries(command,pool,i*2,2);
    writeTimestamp(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,pool,i*2);
    return i+1;
  }
  frames[frame].valid=false;
  return 0;
}
void End(VkCommandBuffer command,uint32_t token) {
  if(token) writeTimestamp(command,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,pool,(token-1)*2+1);
}
void CloseFrame(uint64_t frame) {
  if(!pool) return;
  frames[frame].closed=true;PublishReady();
}
void Shutdown(const rex::ui::vulkan::VulkanDevice* d) {
  if(pool && d->device()==owner) d->functions().vkDestroyQueryPool(owner,pool,nullptr);
  pool=VK_NULL_HANDLE;owner=VK_NULL_HANDLE;initialized=false;
  slots={};frames.clear();
  std::lock_guard lock(publishedMutex);totalNs=0;totalFrames=0;
}
}
extern "C" __attribute__((visibility("default"))) bool HcuReadGpuTiming(double* ns,uint64_t* count) {
  std::lock_guard lock(hcu::gpu_timing::publishedMutex);
  *ns=hcu::gpu_timing::totalNs;*count=hcu::gpu_timing::totalFrames;
  return *count!=0;
}

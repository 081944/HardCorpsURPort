#pragma once
#include <rex/ui/vulkan/device.h>

namespace hcu::gpu_timing {
// One non-blocking timestamp pair per submission; durations are summed per
// guest frame. This measures game GPU work, excluding the UI presenter.
uint32_t Begin(const rex::ui::vulkan::VulkanDevice* device, VkCommandBuffer command,
               uint64_t submission, uint64_t frame, uint64_t completed);
void End(VkCommandBuffer command, uint32_t token);
void CloseFrame(uint64_t frame);
void Shutdown(const rex::ui::vulkan::VulkanDevice* device);
}

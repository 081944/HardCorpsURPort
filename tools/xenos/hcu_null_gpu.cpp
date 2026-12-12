// Protocol-only GPU, adapted from RaymanOriginsRecomp's BSD-3-Clause null GPU.
#include <rex/graphics/command_processor.h>
#include <rex/graphics/graphics_system.h>
#include <rex/system/gpu_plugin.h>
#include <rex/ui/vulkan/provider.h>

namespace {
class NullCommandProcessor final : public rex::graphics::CommandProcessor {
 public:
  NullCommandProcessor(rex::graphics::GraphicsSystem* graphics,rex::system::KernelState* kernel)
      :CommandProcessor(graphics,kernel) {}
  void IssueSwap(uint32_t,uint32_t,uint32_t) override {}
 protected:
  bool SetupContext() override {return true;}
  void ShutdownContext() override {}
  rex::graphics::Shader* LoadShader(rex::graphics::xenos::ShaderType,uint32_t,const uint32_t*,uint32_t) override {return nullptr;}
  bool IssueDraw(rex::graphics::xenos::PrimitiveType,uint32_t,IndexBufferInfo*,bool) override {return true;}
  bool IssueCopy() override {return true;}
};
class NullGraphicsSystem final : public rex::graphics::GraphicsSystem {
 public:
  std::string name() const override {return "HCU native Vulkan / protocol-only GPU";}
  rex::X_STATUS SetupPresentation(rex::ui::WindowedAppContext*) override {return 0;}
 protected:
  void CreateProvider(bool presentation) override {
    provider_=rex::ui::vulkan::VulkanProvider::Create(true,presentation);
  }
  std::unique_ptr<rex::graphics::CommandProcessor> CreateCommandProcessor() override {
    return std::make_unique<NullCommandProcessor>(this,kernel_state_);
  }
};
}
rex::system::IGraphicsSystem* HcuCreateNullGpu() {return new NullGraphicsSystem();}

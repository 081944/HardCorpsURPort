#pragma once
#include <cstdint>
#include <rex/cvar.h>
#include "tools/native_renderer/draw_call.h"
REXCVAR_DECLARE(bool,hcu_native_renderer);
namespace rex::memory {class Memory;}
namespace hcu::native_backend {
bool Enabled();
void Initialize(rex::memory::Memory* memory);
void SubmitDraw(native::DrawCall call);
void SubmitTarget(const uint8_t* state, uint32_t entry, uint32_t flags, const uint8_t* rect,
                  const uint8_t* value, double depth, uint32_t stencil);
void Submit(const uint8_t* record,uint32_t size);
void Present();
// Blocks the guest swap thread until Resume, freezing the whole frame loop.
void SetPaused(bool paused);
void SetBackgroundPaused(bool paused);
void MarkSurfaceDirty();
bool Paused();
// Last full frame's draw count and live texture/pipeline counts.
void FrameCounters(uint32_t& draws,uint32_t& textures,uint32_t& pipelines);
double GpuMs();
}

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
void Submit(const uint8_t* record,uint32_t size);
void Present();
double GpuMs();
}

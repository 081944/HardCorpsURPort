#pragma once
#include <cstdint>
#include <rex/cvar.h>
REXCVAR_DECLARE(bool,hcu_native_renderer);
namespace rex::memory {class Memory;}
namespace hcu::native_backend {
bool Enabled();
void Initialize(rex::memory::Memory* memory);
void Submit(const uint8_t* record,uint32_t size);
void Present();
double GpuMs();
}

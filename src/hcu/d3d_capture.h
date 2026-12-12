#pragma once

namespace rex::memory { class Memory; }

namespace hcu::d3d {
// Call before launching guest code; all captures remain under the Games root.
void InitializeCapture(rex::memory::Memory* memory);
// A frame ends at the actual guest swap path (before VdSwap).
void CaptureFrameBoundary();
}

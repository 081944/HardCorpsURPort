#pragma once

// The prebuilt ReXGlue SDK's public Vulkan headers refer to this opaque API
// table. The Android app neither loads RenderDoc nor calls through the table.
// Keep the tag and alias consistent with RenderDoc's public header.
struct RENDERDOC_API_1_6_0;
using RENDERDOC_API_1_0_0 = RENDERDOC_API_1_6_0;

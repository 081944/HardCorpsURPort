#pragma once
#include "rayman/vk_renderer.h"
namespace hcu::native_layout {
uint32_t Location(uint8_t usage,uint8_t index) {
  switch(usage) {
    case 0:return index==0?0:index==1?15:UINT32_MAX;
    case 1:return index==0?14:UINT32_MAX;
    case 2:return index==0?15:UINT32_MAX;
    case 3:return index==0?5:UINT32_MAX;
    case 5:return index<4?8+index:index<11?12+index:UINT32_MAX;
    case 6:return index==0?6:UINT32_MAX;
    case 7:return index==0?7:UINT32_MAX;
    case 10:return index==0?12:index==1?13:UINT32_MAX;
    default:return UINT32_MAX;
  }
}
native::Renderer::Layout Layout(const native::DrawCall& d,uint32_t stride) {
  native::Renderer::Layout out{stride,{},{}};
  if(!d.declaration || d.declarationSize<52) return out;
  uint32_t count=xenos::BE32(d.declaration+24);
  if(count>64 || 52+count*12>d.declarationSize) return out;
  for(uint32_t i=0;i<count;++i) {
    const uint8_t* e=d.declaration+52+i*12;
    uint32_t stream=e[0]*256+e[1],offset=e[2]*256+e[3],type=xenos::BE32(e+4);
    if(stream || offset>=stride) continue;
    uint32_t loc=Location(e[9],e[10]);
    if(loc==UINT32_MAX) continue;
    VkFormat format=VK_FORMAT_UNDEFINED;
    switch(type&63) {
      case 36:format=VK_FORMAT_R32_SFLOAT;break;
      case 37:format=VK_FORMAT_R32G32_SFLOAT;break;
      case 57:format=VK_FORMAT_R32G32B32_SFLOAT;break;
      case 38:format=VK_FORMAT_R32G32B32A32_SFLOAT;break;
      case 6:
        if(((type>>10)&7)==2 && ((type>>13)&7)==1 && ((type>>16)&7)==0) format=VK_FORMAT_B8G8R8A8_UNORM;
        else if((type&0x300)==0) format=VK_FORMAT_R8G8B8A8_UNORM;
        // BLENDINDICES0 is uint4 at the shader boundary (build-native-shaders).
        // The normal 8-in-32 swap puts the low byte in X, e.g. 00000005 -> 5.
        else if((type&0x300)==0x200 && e[9]==2) format=VK_FORMAT_R8G8B8A8_UINT;
        else if((type&0x300)==0x200) format=VK_FORMAT_R8G8B8A8_USCALED;
        break;
    }
    if(format!=VK_FORMAT_UNDEFINED) out.attributes.push_back({loc,0,format,offset});
  }
  // These scene programs normalize NORMAL0 only for TEXCOORD6. Meshes
  // without normals still use them (including the shadow-receiving pair).
  // Don't infer a normal from position or read the next vertex as a normal.
  const bool sceneVS = d.vs == 0x58346269C747F574ull || d.vs == 0x3793E729CF30D987ull ||
                       d.vs == 0x4D2E0142FEC8BFB3ull || d.vs == 0x2597B57605B0DB51ull;
  auto has = [&](uint32_t location) {
    return std::any_of(out.attributes.begin(), out.attributes.end(),
                       [=](const auto& a) { return a.location == location; });
  };
  if (sceneVS && has(0) && !has(5))
    out.attributes.push_back({5, 1, VK_FORMAT_R32G32B32_SFLOAT, 0});
  // Point markers in the scene and shadow passes carry XYZ and color only.
  if (d.primitive == 1 && stride == 16 && has(0) && has(12) && !has(8))
    out.attributes.push_back({8, 1, VK_FORMAT_R32G32_SFLOAT, 0});
  return out;
}
}


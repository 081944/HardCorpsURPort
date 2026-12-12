#pragma once
#include <cstdint>

namespace native {
// Borrowed for the duration of Draw. The renderer copies the data it needs.
struct DrawCall {
  const uint8_t* state;  // device + kStateBegin .. kStateEnd, big-endian
  uint32_t entry;        // 0 DrawIndexed, 1 Draw, 2 DrawUP
  uint32_t primitive, baseVertex, startIndex, indexCount;
  uint64_t vs, ps;       // XXH3 hashes of the shader containers
  uint32_t ibWord0, ibAddress;
  const uint8_t* upData = nullptr;
  const uint8_t* declaration = nullptr;
  uint32_t declarationSize = 0;
  uint64_t layoutHash = 0;
};
}  // namespace native

#pragma once
#include <algorithm>
#include <cstdint>

namespace dantes::android_scale {
// Set before the first shader translation. A new session gets a new renderer
// and shader cache. Never switch this underneath an active set of shaders.
inline float active = 1.0f;
constexpr float Select(int edge, bool reduce540, bool native, bool rescue) {
  if (!native || rescue) return 1.0f;
  return edge == 360 ? 0.5f : (edge == 540 && reduce540 ? 0.75f : 1.0f);
}

// Different rounding at the source and destination of a partial resolve can
// leave the copy one pixel too large or zero pixels wide at fractional scale.
constexpr uint32_t ClipEnd(uint32_t begin, uint32_t end, uint32_t dest,
                           uint32_t capacity) {
  if (dest >= capacity || end <= begin) return begin;
  return begin + std::min(end - begin, capacity - dest);
}
}  // namespace dantes::android_scale

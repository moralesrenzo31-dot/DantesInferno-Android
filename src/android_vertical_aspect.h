#pragma once
#include <atomic>

namespace dantes::vertical {

// Zero means the two original display modes. Only the explicit Ver+ preset
// sends a narrower physical aspect. Changing settings may occur on the UI thread.
inline std::atomic<float> target{0.0f};

inline void Configure(double aspect, bool native) noexcept {
  target.store(native && aspect >= 1.0 && aspect < 1.77 ? static_cast<float>(aspect) : 0.0f,
               std::memory_order_relaxed);
}

inline double ProjectionAspect(double original) noexcept {
  const float physical = target.load(std::memory_order_relaxed);
  // Preserve shadow, reflection and other off-screen projections.
  return physical > 0.0f && original > 1.776 && original < 1.780 ? physical : original;
}

inline float FlatContentScale() noexcept {
  const float physical = target.load(std::memory_order_relaxed);
  return physical > 0.0f ? physical * (9.0f / 16.0f) : 1.0f;
}

}  // namespace dantes::vertical

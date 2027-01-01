#pragma once
#include <atomic>

namespace dantes::vertical {

// Ver+ protects the original shape of 2D layers. Full 4:3 explicitly fills
// the same viewport for the camera, UI and movies, including on Xenos.
inline std::atomic<float> target{0.0f};
inline std::atomic<bool> full_frame{false};

inline void Configure(double aspect, bool native, bool fill43 = false) noexcept {
  const bool full = fill43 && aspect >= 1.30 && aspect <= 1.37;
  full_frame.store(full, std::memory_order_relaxed);
  target.store((native || full) && aspect >= 1.0 && aspect < 1.77
                   ? static_cast<float>(aspect) : 0.0f, std::memory_order_relaxed);
}

inline bool FullFrame() noexcept {
  return full_frame.load(std::memory_order_relaxed);
}

inline double ProjectionAspect(double original) noexcept {
  const float physical = target.load(std::memory_order_relaxed);
  // Preserve shadow, reflection and other off-screen projections.
  return physical > 0.0f && original > 1.776 && original < 1.780 ? physical : original;
}

inline float FlatContentScale() noexcept {
  const float physical = target.load(std::memory_order_relaxed);
  return physical > 0.0f && !FullFrame() ? physical * (9.0f / 16.0f) : 1.0f;
}

}  // namespace dantes::vertical

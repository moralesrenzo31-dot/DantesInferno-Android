#pragma once
#include <atomic>
#include <cstdint>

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

// Tracks per-frame 4:3 Ver+ letterboxing state. A fullscreen 16:9 VP6 video
// (pause backdrop, front end, cutscenes) always needs the black mask on the
// very first and last overlapping frame even while 3D world passes still draw.
// Gameplay HUD layers never set has_fullscreen_video and keep full 4:3 Ver+.
struct FlatMaskState {
  bool has_centered_layer = false;
  bool has_world_geometry = false;
  bool has_fullscreen_video = false;
  uint32_t world_depth_draws = 0;
  unsigned flat_transition = 0;
  bool previous_flat = false;

  // A centered HUD can be drawn on any world frame. Only promote a full
  // movie or a screen-sized UI backdrop over a *live* 3D pass.
  void ObserveBackdrop(bool movie, bool ui, bool screen_texture, bool full_rect,
                       bool depth_test, uint32_t vertices) noexcept {
    if (movie || (ui && screen_texture && full_rect && !depth_test &&
                  vertices >= 3u && vertices <= 6u)) {
      has_fullscreen_video = true;
    }
  }

  float Consume(float flat_content_scale, bool repeat = false) noexcept {
    // A repeated front buffer is the same image, even if no VP6 draw was
    // submitted for this swap. Do not advance the fade on duplicate swaps.
    if (repeat && !has_centered_layer && !has_world_geometry && !has_fullscreen_video)
      return previous_flat ? flat_content_scale : 1.0f;
    const bool flat =
        has_fullscreen_video || (has_centered_layer && !has_world_geometry);
    const bool fade = !flat && has_centered_layer && world_depth_draws <= 2u &&
                      flat_transition != 0u;
    flat_transition = flat ? 2u : (fade ? flat_transition - 1u : 0u);
    previous_flat = (flat || fade) && flat_content_scale < 1.0f;
    const float scale = previous_flat ? flat_content_scale : 1.0f;
    world_depth_draws = 0;
    has_centered_layer = has_world_geometry = has_fullscreen_video = false;
    return scale;
  }
};

}  // namespace dantes::vertical

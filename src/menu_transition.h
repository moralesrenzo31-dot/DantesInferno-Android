#pragma once
#include <atomic>
#include <cstdint>

namespace dantes::menu {
// A new front end or movie player invalidates pending video matches.
inline std::atomic<uint32_t> session{0};
inline std::atomic<uint32_t> decoder{0};

struct SmokeSample {
  uint64_t signature{};
  bool matches{};
  bool backdrop{};
};

// Sample only the luma of the title's 1280x720 VP6 background. The seven
// region means separate its dark floor, upper left light and two smoke bands.
// Coordinates are in the unscaled movie, never in Android screen pixels.
template <typename Pixel>
SmokeSample SampleSmoke(Pixel pixel) noexcept {
  uint32_t top=0, middle=0, bottom=0, right=0, left=0, band=0, floor=0;
  uint32_t peak=0, corner=0, ridge=0, lower=0;
  uint64_t signature = 14695981039346656037ull;
  for (unsigned y = 0; y < 18; ++y) {
    for (unsigned x = 0; x < 32; ++x) {
      const uint32_t v = pixel(x * 40 + 20, y * 40 + 20);
      signature = (signature ^ v) * 1099511628211ull;
      if (y < 6 && x < 9) top += v;
      if (y >= 6 && y < 11 && x >= 12 && x < 27) middle += v;
      if (y >= 12 && x < 17) bottom += v;
      if (y < 5 && x >= 21) right += v;
      if (y >= 6 && y < 10 && x < 8) left += v;
      if (y >= 6 && y < 12 && x >= 25) band += v;
      if (y >= 13 && x >= 19) floor += v;
      if (y < 3 && x >= 8 && x < 16) peak += v;
      if (y < 3 && x >= 28) corner += v;
      if (y >= 6 && y < 9 && x >= 12 && x < 16) ridge += v;
      if (y >= 12) lower += v;
    }
  }
  const bool full = bottom < 11 * 102;
  const auto mean = [full](uint32_t sum, uint32_t n) {
    return full ? 16 + (219 * sum + 127 * n) / (255 * n) : (sum + n/2) / n;
  };
  const uint32_t t = mean(top,54), m = mean(middle,75), b = mean(bottom,102);
  const uint32_t r = mean(right,55), l = mean(left,32), s = mean(band,42);
  const uint32_t f = mean(floor,65);
  const bool matches = t >= 98 && t <= 136 && m >= 53 && m <= 98 &&
                       b <= 25 && r <= 35 && l <= 42 && s >= 43 && s <= 99 && f <= 26;
  // A stricter match for a menu decoder that keeps advancing behind gameplay.
  const bool backdrop = matches && mean(peak,24) >= 132 && mean(corner,12) <= 24 &&
                        mean(ridge,12) >= 90 && mean(lower,192) <= 22;
  return {signature, matches, backdrop};
}

// In-engine cutscenes can submit few meshes but many off-screen passes.
// Keep standalone menu planes and full-screen movies out of this path.
inline constexpr bool IsMultipassScene(uint32_t draws, uint32_t resolves) noexcept {
  return draws >= 24 && resolves >= 12;
}

// The EARS movie decoder and renderer run asynchronously. The same backdrop
// can recur on alternating buffers and need not be submitted on every swap.
// Remember content, never guest addresses. A moving background requires
// the stricter match and evidence of the actual menu-to-world transition.
class SmokeGuard {
 public:
  enum class Event { None, Seen, Filtered, Released, Scene };

  bool observe(SmokeSample sample, uint32_t player) noexcept {
    if (!sample.matches) return false;
    if (player != movie_ || epoch_ != session.load(std::memory_order_relaxed)) {
      reset(player);
    }
    // Count each signature at most once per swap, even for multiple passes.
    for (unsigned i = 0; i < pending_count_; ++i) {
      if (pending_[i] == sample.signature) return decisions_[i];
    }
    if (pending_count_ == kPlanes) return false;
    const unsigned slot = pending_count_++;
    pending_[slot] = sample.signature;
    backdrop_ |= sample.backdrop;
    bool omit = false;
    if (sample.backdrop && scene_bits_ && repeated_overlay_ >= 4 &&
        overlay_signature_ == sample.signature && gap_ < 2) {
      // Some titles submit the menu plane on a separate, very small swap.
      // Require a repeated, identical backdrop interleaved with real 3D.
      omit = true;
    } else if (world_ >= 3) {
      // A frame actually seen on the menu is stronger evidence than the
      // region means alone. Wait for the world to be present in both cases.
      bool known = false;
      for (unsigned i = 0; i < menu_count_; ++i)
        known |= menu_[i] == sample.signature;
      unsigned hits = 0;
      for (unsigned i = 0; i < kWindow; ++i) {
        for (unsigned j = 0; j < history_[i].size; ++j) {
          if (history_[i].values[j] == sample.signature) { ++hits; break; }
        }
      }
      omit = hits >= (known ? 3u : 6u) ||
             (sample.backdrop && menu_frames_ >= 3 && world_frames_ >= 6);
    }
    skipped_ |= omit;
    decisions_[slot] = omit;
    return omit;
  }

  Event finish(uint32_t draws, uint32_t resolves, uint32_t player) noexcept {
    if (movie_ != player || epoch_ != session.load(std::memory_order_relaxed)) reset(player);
    const bool scene = (draws >= 80 && resolves >= 5) || draws >= 180 ||
                       IsMultipassScene(draws, resolves);
    const bool split = !scene && draws < 40 && resolves <= 7 && backdrop_ &&
                       pending_count_ == 1 && (scene_bits_ & 1u);
    scene_bits_ = ((scene_bits_ << 1) | unsigned(scene)) & 0xffu;
    if (split) {
      const auto sig = pending_[0];
      if (sig != overlay_signature_) {
        overlay_signature_ = sig;
        repeated_overlay_ = 0;
      }
      if (repeated_overlay_ < 4) ++repeated_overlay_;
    } else if (!scene || pending_count_) {
      repeated_overlay_ = 0;
    }
    if (scene) {
      if (!backdrop_) world_frames_ = 0;
      else if (world_frames_ < 6) ++world_frames_;
      if (world_ < kWindow) ++world_;
      History& row = history_[cursor_];
      row.size = pending_count_;
      for (unsigned j = 0; j < pending_count_; ++j) row.values[j] = pending_[j];
      cursor_ = (cursor_ + 1) % kWindow;
      gap_ = 0;
    } else {
      // A real menu or movie must win immediately. A short empty swap
      // (pipeline warmup, temporary missing draw) needn't lose the history.
      if (split) {
        gap_ = 1;
      } else if (pending_count_ || ++gap_ >= 3) clearWorld();
      if (draws < 40 && resolves <= 7) {
        if (backdrop_ && menu_frames_ < 3) ++menu_frames_;
        for (unsigned j = 0; j < pending_count_; ++j) {
          menu_[menu_cursor_] = pending_[j];
          menu_cursor_ = (menu_cursor_ + 1) % kMenu;
          if (menu_count_ < kMenu) ++menu_count_;
        }
      }
    }
    // Leave the reporting state after four clean swaps. Keep the signature
    // history for alternating buffers. This state never gates controller input.
    if (pending_count_) absent_ = 0;
    else if (absent_ < 4) ++absent_;
    const bool end_filter = !world_ || pending_count_ || absent_ == 4;
    Event event = Event::None;
    if (skipped_ && !filtering_) event = Event::Filtered;
    else if (filtering_ && !skipped_ && end_filter) event = Event::Released;
    else if (pending_count_ && !seen_) { seen_ = true; event = Event::Seen; }
    else if (scene && !reported_scene_) { reported_scene_ = true; event = Event::Scene; }
    if (skipped_ || end_filter) filtering_ = skipped_;
    pending_count_ = 0;
    backdrop_ = false;
    skipped_ = false;
    return event;
  }

 private:
  static constexpr unsigned kPlanes = 4, kWindow = 24, kMenu = 32;
  struct History { uint64_t values[kPlanes]{}; unsigned size{}; };
  void clearWorld() noexcept {
    if (world_) for (auto& row : history_) row.size = 0;
    world_ = gap_ = cursor_ = world_frames_ = 0;
  }
  void reset(uint32_t player) noexcept {
    clearWorld();
    epoch_ = session.load(std::memory_order_relaxed);
    movie_ = player;
    menu_count_ = menu_cursor_ = pending_count_ = 0;
    menu_frames_ = absent_ = 0;
    scene_bits_ = repeated_overlay_ = 0;
    overlay_signature_ = 0;
    backdrop_ = false;
    seen_ = reported_scene_ = skipped_ = filtering_ = false;
  }
  History history_[kWindow]{};
  uint64_t pending_[kPlanes]{}, menu_[kMenu]{};
  bool decisions_[kPlanes]{};
  unsigned pending_count_{}, menu_count_{}, menu_cursor_{}, world_{}, gap_{}, cursor_{};
  uint32_t movie_{}, epoch_{};
  unsigned menu_frames_{}, world_frames_{}, absent_{};
  unsigned scene_bits_{}, repeated_overlay_{};
  uint64_t overlay_signature_{};
  bool backdrop_{};
  bool skipped_{}, filtering_{}, seen_{}, reported_scene_{};
};


}  // namespace dantes::menu


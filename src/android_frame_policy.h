#pragma once

#include <stdint.h>

namespace dantes::timing {

// Retain phase on normal timer jitter, but never follow a loading stall with
// back-to-back swaps trying to repay more than 1/8 of a frame.
constexpr int64_t NextDeadlineNs(int64_t due, int64_t actual, int64_t period) noexcept {
  if (!due || actual - due >= period) return actual + period;
  const int64_t floor = actual + period - period / 8;
  return due + period < floor ? floor : due + period;
}

struct GpuSpin {
  int64_t last_ns = 0;
  uint32_t streak = 0;

  void restart() noexcept {
    last_ns = 0;
    streak = 0;
  }

  bool sampleClock() const noexcept { return streak >= 512u || (streak & 15u) == 0u; }

  bool sample(int64_t now_ns) noexcept {
    const bool fresh = !last_ns || now_ns - last_ns >= 1500000LL;
    if (fresh) streak = 0;
    last_ns = now_ns;
    return fresh;
  }

  uint32_t advance() noexcept {
    if (streak < 10000u) ++streak;
    return streak;
  }
};

// Run on the SDL UI thread. A still guest (including a loading screen) is
// not evidence of a lost paint event. Require continuous guest progress.
struct PaintWatch {
  uint64_t guest = 0, presented = 0;
  int64_t last_ms = 0, stalled_since = 0, retry_after = 0;
  unsigned attempts = 0;

  bool check(int64_t now, uint64_t frames, uint64_t displays, bool active) noexcept {
    const bool valid = active && last_ms && now > last_ms && now - last_ms <= 650 &&
                       frames > guest && displays == presented;
    if (!active || displays != presented || frames < guest) {
      attempts = 0;
      retry_after = 0;
    }
    guest = frames;
    presented = displays;
    last_ms = now;
    if (!valid) {
      stalled_since = 0;
      return false;
    }
    if (!stalled_since) stalled_since = now;
    if (now - stalled_since < 1250 || now < retry_after || attempts >= 2) return false;
    ++attempts;
    retry_after = now + 3000;
    return true;
  }
};

}  // namespace dantes::timing

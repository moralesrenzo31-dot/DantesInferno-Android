#pragma once

#include <stdint.h>

namespace dantes::pcm {

// One 48 kHz mixer quantum is 5 1/3 ms. Integer nanoseconds plus carry
// keep the exact long-term ratio, including a 4-quantum device callback.
struct CreditClock {
  static constexpr int64_t period_ns = 5333333;
  int64_t due_ns = 0;
  unsigned carry = 0;

  int64_t delay(int64_t now, unsigned queued, bool paused) noexcept {
    // Protect refill first. Do not delay startup, resume or a starving stream.
    if (paused || queued < 6 || queued > 64) {
      due_ns = 0;
      carry = 0;
      return 0;
    }
    // Follow the device clock, never try to pay off a long stall in a burst.
    if (!due_ns || now - due_ns > period_ns || due_ns - now > period_ns) {
      due_ns = now;
      carry = 0;
    }
    if (due_ns < now - 1000000) due_ns = now - 1000000;
    const int64_t remaining = due_ns - now;
    due_ns += period_ns;
    if (++carry == 3) {
      ++due_ns;
      carry = 0;
    }
    // Don't enter the kernel for sub-200us timer jitter.
    return remaining >= 200000 ? remaining : 0;
  }
};

// Input and output are still in guest byte order. The sign bit of a
// big-endian IEEE float, read on little-endian ARM, is bit 7.
inline bool Deinterleave(const uint32_t* __restrict src, uint32_t* __restrict dst) noexcept {
  uint32_t any = 0;
  for (int i = 0; i < 256; ++i, src += 6) {
    for (int c = 0; c < 6; ++c) {
      const uint32_t word = src[c];
      any |= word;
      dst[256 * c + i] = word;
    }
  }
  return (any & ~0x80u) == 0;
}

struct EmptyRuns {
  unsigned queued_silent = 0, transitions = 0, run = 0;
  bool heard = false;

  void push(bool silent, bool queued) noexcept {
    if (silent) {
      if (queued) ++queued_silent;
      if (run < 10000) ++run;
    } else {
      if (heard && run > 0 && run <= 4) ++transitions;
      heard = true;
      run = 0;
    }
  }

  void resetCounters() noexcept {
    queued_silent = transitions = 0;
  }
};

}  // namespace dantes::pcm

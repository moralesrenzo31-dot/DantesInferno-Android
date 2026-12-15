#pragma once

#include <rex/ppc.h>
#include <rex/runtime.h>
#include <rex/logging/macros.h>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <csetjmp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#if defined(__ANDROID__)
#include <android/log.h>
#include "android_frame_policy.h"
#include "android_audio_policy.h"
namespace dantes { void ObserveMixedBlock(bool silent) noexcept; }
#include <sched.h>
#include <time.h>
#endif

// Real-time guest engine statistics & thermal FPS cap (hooked directly into VdSwap 0x827CEE14)
inline std::atomic<float> g_guest_fps{0.0f};
inline std::atomic<float> g_guest_frametime_ms{0.0f};
inline std::atomic<uint64_t> g_guest_frame_count{0};
#if defined(__ANDROID__)
inline std::atomic<uint32_t> g_long_guest_frames{0}, g_peak_guest_us{0};
#endif
// Count frames that completed work within a 60 Hz budget before the optional 40 FPS sleep.
inline std::atomic<uint64_t> g_fast_guest_frames{0};
inline std::atomic<uint64_t> g_audio_submit_count{0};
inline std::atomic<int> g_target_fps_limit{40};
inline std::atomic<int64_t> g_last_swap_ns{0};
inline std::chrono::steady_clock::time_point g_next_frame_deadline{};
inline int g_last_pacing_fps_cap = 0;
inline std::atomic<int64_t> g_last_watchdog_log_sec{0};
inline double g_smoothed_guest_fps = 0.0;
inline double g_smoothed_guest_ft = 0.0;

// =============================================================================
// Native ARM64 Fast Paths for Hottest Recompiled Xbox 360 CRT / Engine Routines
// =============================================================================

// Replaces sub_826FF020 (Xbox 360 CRT memset, 593 call sites) with native Bionic NEON memset.
inline bool FastGuestMemset(PPCContext& ctx, uint8_t* base) noexcept {
  const uint32_t dst = ctx.r3.u32;
  const uint32_t len = ctx.r5.u32;
  if (len == 0) return true;
  const uint64_t end = static_cast<uint64_t>(dst) + len;
  if (end > 0x100000000ull || (dst < 0x80000000u && end > 0x7F000000u)) {
    return false;
  }
#if defined(_WIN32) || (defined(__APPLE__) && defined(__aarch64__))
  if (dst < 0xE0000000u && end > 0xE0000000u) return false;
  const uint32_t off = (dst >= 0xE0000000u) ? 0x1000u : 0u;
#else
  const uint32_t off = 0u;
#endif
  std::memset(base + dst + off, ctx.r4.u8, len);
  return true;
}

// Replaces sub_826FF1E0 (Xbox 360 CRT memcpy, 1,026 call sites) with native Bionic NEON memmove.
inline bool FastGuestMemcpy(PPCContext& ctx, uint8_t* base) noexcept {
  const uint32_t dst = ctx.r3.u32;
  const uint32_t src = ctx.r4.u32;
  const uint32_t len = ctx.r5.u32;
  if (len == 0 || dst == src) return true;
  const uint64_t dst_end = static_cast<uint64_t>(dst) + len;
  const uint64_t src_end = static_cast<uint64_t>(src) + len;
  if (dst_end > 0x100000000ull || src_end > 0x100000000ull) return false;
  if ((dst < 0x80000000u && dst_end > 0x7F000000u) ||
      (src < 0x80000000u && src_end > 0x7F000000u)) {
    return false;
  }
#if defined(_WIN32) || (defined(__APPLE__) && defined(__aarch64__))
  if ((dst < 0xE0000000u && dst_end > 0xE0000000u) ||
      (src < 0xE0000000u && src_end > 0xE0000000u)) return false;
  const uint32_t dst_off = (dst >= 0xE0000000u) ? 0x1000u : 0u;
  const uint32_t src_off = (src >= 0xE0000000u) ? 0x1000u : 0u;
#else
  const uint32_t dst_off = 0u;
  const uint32_t src_off = 0u;
#endif
  std::memmove(base + dst + dst_off, base + src + src_off, len);
  return true;
}

// Replaces sub_82170000 (case-insensitive 65599 string hash, 1,518 call sites).
inline void FastGuestHashLower65599(PPCContext& ctx, uint8_t* base) noexcept {
  const uint32_t ptr = ctx.r3.u32;
  ctx.r3.u64 = 0;
  if (ptr == 0) return;
#if defined(_WIN32) || (defined(__APPLE__) && defined(__aarch64__))
  const uint32_t off = (ptr >= 0xE0000000u) ? 0x1000u : 0u;
#else
  const uint32_t off = 0u;
#endif
  const uint8_t* s = base + ptr + off;
  uint8_t c = *s;
  if (c == 0) return;
  int64_t h = 0;
  do {
    uint8_t lc = (c >= 'A' && c <= 'Z') ? static_cast<uint8_t>(c + 32) : c;
    h = static_cast<int64_t>(static_cast<int32_t>(h)) * 65599LL + static_cast<int64_t>(lc);
    c = *++s;
  } while (c != 0);
  ctx.r3.u64 = static_cast<uint64_t>(h);
}

// Replaces sub_826FB758 (Xbox 360 CRT strncpy, 132 call sites) with native Bionic strncpy.
inline bool FastGuestStrncpy(PPCContext& ctx, uint8_t* base) noexcept {
  const uint32_t dst = ctx.r3.u32;
  const uint32_t src = ctx.r4.u32;
  const uint32_t len = ctx.r5.u32;
  if (len == 0) return true;
  const uint64_t dst_end = static_cast<uint64_t>(dst) + len;
  const uint64_t src_end = static_cast<uint64_t>(src) + len;
  if (dst_end > 0x100000000ull || src_end > 0x100000000ull) return false;
  if ((dst < 0x80000000u && dst_end > 0x7F000000u) ||
      (src < 0x80000000u && src_end > 0x7F000000u)) {
    return false;
  }
  // Fall back if ranges overlap (sub_826FB758 copies forward byte-by-byte).
  if (dst < src_end && src < dst_end) return false;
#if defined(_WIN32) || (defined(__APPLE__) && defined(__aarch64__))
  if ((dst < 0xE0000000u && dst_end > 0xE0000000u) ||
      (src < 0xE0000000u && src_end > 0xE0000000u)) return false;
  const uint32_t dst_off = (dst >= 0xE0000000u) ? 0x1000u : 0u;
  const uint32_t src_off = (src >= 0xE0000000u) ? 0x1000u : 0u;
#else
  const uint32_t dst_off = 0u;
  const uint32_t src_off = 0u;
#endif
  std::strncpy(reinterpret_cast<char*>(base + dst + dst_off),
               reinterpret_cast<const char*>(base + src + src_off), len);
  return true;
}

// Replaces sub_826FBAF0 (Xbox 360 CRT _stricmp, 103 call sites) with exact non-volatile loop.
// Matches sub_826FBAF0 bit-for-bit, including returning (c1 - 0) without lowercasing c1 when *s2 == 0.
inline bool FastGuestStricmp(PPCContext& ctx, uint8_t* base) noexcept {
  const uint32_t s1_ea = ctx.r3.u32;
  const uint32_t s2_ea = ctx.r4.u32;
  if ((s1_ea >= 0x7E000000u && s1_ea < 0x80000000u) ||
      (s2_ea >= 0x7E000000u && s2_ea < 0x80000000u) ||
      s1_ea >= 0xFFFF0000u || s2_ea >= 0xFFFF0000u) {
    return false;
  }
#if defined(_WIN32) || (defined(__APPLE__) && defined(__aarch64__))
  if ((s1_ea >= 0xDFFF0000u && s1_ea < 0xE0000000u) ||
      (s2_ea >= 0xDFFF0000u && s2_ea < 0xE0000000u)) {
    return false;
  }
  const uint32_t off1 = (s1_ea >= 0xE0000000u) ? 0x1000u : 0u;
  const uint32_t off2 = (s2_ea >= 0xE0000000u) ? 0x1000u : 0u;
#else
  const uint32_t off1 = 0u;
  const uint32_t off2 = 0u;
#endif
  const uint8_t* p1 = base + s1_ea + off1;
  const uint8_t* p2 = base + s2_ea + off2;
  for (;;) {
    uint32_t c2 = *p2++;
    uint32_t c1 = *p1++;
    int64_t diff = static_cast<int64_t>(c1) - static_cast<int64_t>(c2);
    if (c2 == 0u) {
      ctx.r3.s64 = diff;
      return true;
    }
    if (diff == 0) continue;
    if (c2 >= 'A' && c2 <= 'Z') c2 |= 32u;
    if (c1 >= 'A' && c1 <= 'Z') c1 |= 32u;
    diff = static_cast<int64_t>(c1) - static_cast<int64_t>(c2);
    if (diff != 0) {
      ctx.r3.s64 = diff;
      return true;
    }
  }
}

// Replaces sub_826FCD00 (Xbox 360 CRT strchr, 35 call sites) with native Bionic strchr.
// Note: sub_826FCD00 compares lbz byte (0..255) against full 32-bit r4 without masking;
// fall back if r4 > 0xFF so out-of-range search values preserve exact guest semantics.
inline bool FastGuestStrchr(PPCContext& ctx, uint8_t* base) noexcept {
  const uint32_t s_ea = ctx.r3.u32;
  const uint32_t target = ctx.r4.u32;
  if (target > 0xFFu) return false;
  if ((s_ea >= 0x7E000000u && s_ea < 0x80000000u) || s_ea >= 0xFFFF0000u) {
    return false;
  }
#if defined(_WIN32) || (defined(__APPLE__) && defined(__aarch64__))
  if (s_ea >= 0xDFFF0000u && s_ea < 0xE0000000u) return false;
  const uint32_t off = (s_ea >= 0xE0000000u) ? 0x1000u : 0u;
#else
  const uint32_t off = 0u;
#endif
  const char* s = reinterpret_cast<const char*>(base + s_ea + off);
  const char* found = std::strchr(s, static_cast<int>(target));
  ctx.r3.u64 = found ? static_cast<uint64_t>(s_ea + static_cast<uint32_t>(found - s)) : 0ull;
  return true;
}

// Replaces sub_826FC5A8 (Xbox 360 CRT floor(double), 40 call sites) with ARM64 frintm.
inline void FastGuestFloor(PPCContext& ctx) noexcept {
  ctx.f1.f64 = std::floor(ctx.f1.f64);
}

// Replaces RwAudioCore Dac 256x6 float planar transpose in sub_826D32F8:
// Eliminates 288,000 redundant bswap + float/double conversions + FPSCR checks per second.
inline void FastAudioDeinterleave256x6(uint32_t src_addr, uint32_t dst_addr, uint8_t* base) noexcept {
#if defined(_WIN32) || (defined(__APPLE__) && defined(__aarch64__))
  const uint32_t src_off = (src_addr >= 0xE0000000u) ? 0x1000u : 0u;
  const uint32_t dst_off = (dst_addr >= 0xE0000000u) ? 0x1000u : 0u;
#else
  const uint32_t src_off = 0u;
  const uint32_t dst_off = 0u;
#endif
  const uint32_t* __restrict src = reinterpret_cast<const uint32_t*>(base + src_addr + src_off);
  uint32_t* __restrict dst = reinterpret_cast<uint32_t*>(base + dst_addr + dst_off);
#if defined(__ANDROID__)
  dantes::ObserveMixedBlock(dantes::pcm::Deinterleave(src, dst));
#else
  uint32_t* __restrict c0 = dst + 0 * 256;
  uint32_t* __restrict c1 = dst + 1 * 256;
  uint32_t* __restrict c2 = dst + 2 * 256;
  uint32_t* __restrict c3 = dst + 3 * 256;
  uint32_t* __restrict c4 = dst + 4 * 256;
  uint32_t* __restrict c5 = dst + 5 * 256;
  for (int i = 0; i < 256; ++i) {
    c0[i] = src[0];
    c1[i] = src[1];
    c2[i] = src[2];
    c3[i] = src[3];
    c4[i] = src[4];
    c5[i] = src[5];
    src += 6;
  }
#endif
  g_audio_submit_count.fetch_add(1, std::memory_order_relaxed);
}

// Replaces PPC `db16cyc` (emitted as a 0-instruction comment by ReXGlue) in short
// backoff / lock-free retry loops so Clang -O3 preserves the backoff and hints
// the ARM64 pipeline without syscalls or sleep latency.
inline void FastGuestDb16Cyc() noexcept {
#if defined(__aarch64__) || defined(_M_ARM64)
  asm volatile("yield" ::: "memory");
#else
  std::atomic_thread_fence(std::memory_order_acquire);
#endif
}

// Replaces unbounded PPC `db16cyc` / CAS cross-thread barrier spin-waits
// (Presentation sub_82674D20, Job Manager sub_823AFA10, and EARSJob barriers).
// Spins responsively with yield (1..128) -> sched_yield (129..256) before capping
// nanosleep at 20 us so short worker handoffs never suffer Android timer-slack stalls.
inline void FastGuestSpinWait(uint32_t& spin_count) noexcept {
  const uint32_t s = ++spin_count;
  if (s <= 128u) {
#if defined(__aarch64__) || defined(_M_ARM64)
    asm volatile("yield" ::: "memory");
#endif
    return;
  }
#if defined(__ANDROID__)
  if (s <= 256u) {
    sched_yield();
    return;
  }
  struct timespec ts{0, 20000L};  // 20 us max (never 150 us)
  nanosleep(&ts, nullptr);
#else
  std::this_thread::yield();
#endif
}

// Replaces GPU fence polling loop in sub_8265B4A0 (Presentation thread).
// Tracks tracker_addr + wait_state (last_gpu_read_ptr ^ start_tb) with a 50 us gap
// reset window and records t_last_ns BEFORE nanosleep so reused stack addresses and
// Android timer-slack overshoots never trap subsequent waits in a nanosleep storm.
// Spins cleanly for 250+ us (64x 4*yield + 128x sched_yield) before 25 us max sleep.
inline void FastGuestFenceSpinWait(uint32_t tracker_addr, uint32_t wait_state = 0) noexcept {
#if defined(__ANDROID__)
  static thread_local uint32_t t_last_tracker = 0;
  static thread_local uint32_t t_last_state = 0;
  static thread_local int64_t t_last_ns = 0;
  static thread_local uint32_t t_spin = 0;

  struct timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  const int64_t now_ns = static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;

  if (tracker_addr == t_last_tracker && wait_state == t_last_state &&
      t_last_ns != 0 && (now_ns - t_last_ns) < 50000LL) {
    if (t_spin < 10000u) ++t_spin;
  } else {
    t_last_tracker = tracker_addr;
    t_last_state = wait_state;
    t_spin = 1u;
  }

  // Record BEFORE any sleep (never after) so any timer-slack overshoot >= 50 us resets t_spin.
  t_last_ns = now_ns;

  if (t_spin <= 64u) {
#if defined(__aarch64__) || defined(_M_ARM64)
    asm volatile("yield; yield; yield; yield" ::: "memory");
#endif
    return;
  }
  if (t_spin <= 192u) {
    sched_yield();
    return;
  }
  struct timespec req{0, 25000L};  // 25 us max (never 150 us)
  nanosleep(&req, nullptr);
#else
  (void)tracker_addr;
  (void)wait_state;
  std::this_thread::yield();
#endif
}

// Native GPU-side 30.00 FPS via Dante's own D3D9 PresentationInterval (dev+13804):
// 2 = D3DPRESENT_INTERVAL_TWO (2 VBlanks on 60 Hz VBlank -> locked 30.00 FPS, ZERO CPU sleep);
// 0 = D3DPRESENT_INTERVAL_DEFAULT (1 VBlank -> 60.00 FPS).
inline int64_t GetGuestPresentationInterval() noexcept {
  return (g_target_fps_limit.load(std::memory_order_relaxed) == 30) ? 2 : 0;
}

inline void OnGuestVdSwap() {
  const int fps_cap = g_target_fps_limit.load(std::memory_order_relaxed);
  if (fps_cap != g_last_pacing_fps_cap) {
    g_last_pacing_fps_cap = fps_cap;
    g_next_frame_deadline = std::chrono::steady_clock::time_point{};
  }
  // Skip software sleep_until completely for:
  // - fps_cap <= 0 or >= 60: paced natively by 60 Hz VBlank / hardware VSync
  // - fps_cap == 30: paced natively on GPU VBlank via GetGuestPresentationInterval() == 2
  // Only software-pace non-divisor caps (e.g. 40 / 45 FPS).
  if (fps_cap > 0 && fps_cap < 60 && fps_cap != 30) {
    const auto frame_dur = std::chrono::nanoseconds(1000000000LL / fps_cap);
    const auto pre_now = std::chrono::steady_clock::now();
    if (fps_cap == 40) {
      const int64_t previous = g_last_swap_ns.load(std::memory_order_relaxed);
      const int64_t work_ns =
          std::chrono::duration_cast<std::chrono::nanoseconds>(pre_now.time_since_epoch()).count() - previous;
      if (previous > 0 && work_ns > 0 && work_ns <= 16666667LL) {
        g_fast_guest_frames.fetch_add(1, std::memory_order_relaxed);
      }
    }
    if (g_next_frame_deadline.time_since_epoch().count() > 0 && pre_now < g_next_frame_deadline) {
      std::this_thread::sleep_until(g_next_frame_deadline);
    }
    const auto after_sleep = std::chrono::steady_clock::now();
#if defined(__ANDROID__)
    using Ns = std::chrono::nanoseconds;
    const auto due = std::chrono::duration_cast<Ns>(g_next_frame_deadline.time_since_epoch()).count();
    const auto actual = std::chrono::duration_cast<Ns>(after_sleep.time_since_epoch()).count();
    g_next_frame_deadline = std::chrono::steady_clock::time_point(
        Ns(dantes::timing::NextDeadlineNs(due, actual, frame_dur.count())));
#else
    g_next_frame_deadline = g_next_frame_deadline.time_since_epoch().count() == 0 ||
        after_sleep > g_next_frame_deadline + frame_dur * 3
        ? after_sleep + frame_dur : std::max(g_next_frame_deadline + frame_dur, after_sleep);
#endif
  }

  const auto now = std::chrono::steady_clock::now();
  const int64_t now_ns =
      std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
  g_guest_frame_count.fetch_add(1, std::memory_order_relaxed);

  const int64_t prev_ns = g_last_swap_ns.load(std::memory_order_relaxed);
  if (prev_ns > 0) {
#if defined(__ANDROID__)
    if (now_ns > prev_ns) {
      const uint32_t us = static_cast<uint32_t>(std::min<int64_t>((now_ns - prev_ns) / 1000, UINT32_MAX));
      if (us >= 50000) g_long_guest_frames.fetch_add(1, std::memory_order_relaxed);
      auto peak = g_peak_guest_us.load(std::memory_order_relaxed);
      while (us > peak && !g_peak_guest_us.compare_exchange_weak(peak, us, std::memory_order_relaxed)) {}
    }
#endif
    const double delta_ms = static_cast<double>(now_ns - prev_ns) * 1e-6;
    if (delta_ms > 0.0) {
      const double instant_fps = 1000.0 / delta_ms;
      if (g_smoothed_guest_fps <= 0.0) {
        g_smoothed_guest_fps = instant_fps;
        g_smoothed_guest_ft = delta_ms;
      } else {
        // Fast response with smooth stabilization
        g_smoothed_guest_fps = g_smoothed_guest_fps * 0.80 + instant_fps * 0.20;
        g_smoothed_guest_ft = g_smoothed_guest_ft * 0.80 + delta_ms * 0.20;
      }
      g_guest_fps.store(static_cast<float>(g_smoothed_guest_fps), std::memory_order_relaxed);
      g_guest_frametime_ms.store(static_cast<float>(g_smoothed_guest_ft), std::memory_order_relaxed);
    }
  }
  g_last_swap_ns.store(now_ns, std::memory_order_relaxed);
}

// =============================================================================
// Nested, Key-Matched Guest setjmp / longjmp Stack (sub_82701240 / sub_82700CE0)
// All 4 callers (sub_8267ACC8, sub_82690348, sub_823EBCA8, sub_8267BA38) keep
// their stack frame alive while longjmp is reachable and unwind on return.
// =============================================================================
struct FiberJmpEntry {
  uint32_t ctx_addr = 0;
  jmp_buf env{};
  uint32_t saved_r1 = 0;
  uint32_t saved_r31 = 0;
};

inline constexpr size_t kMaxFiberJmpDepth = 32;
inline thread_local FiberJmpEntry g_fiber_jmp_stack[kMaxFiberJmpDepth];
inline thread_local size_t g_fiber_jmp_depth = 0;
inline thread_local uint32_t g_longjmp_target_ctx = 0;
inline thread_local uint64_t g_longjmp_return_value = 0;

inline jmp_buf* FiberPushJmpBuf(uint32_t ctx_addr, const PPCContext& ctx) noexcept {
  if (g_fiber_jmp_depth >= kMaxFiberJmpDepth) {
    REXLOG_ERROR("FIBER: jmp_buf stack overflow (depth={}), overwriting top slot for ctx=0x{:08X}",
                 g_fiber_jmp_depth, ctx_addr);
    FiberJmpEntry& top = g_fiber_jmp_stack[kMaxFiberJmpDepth - 1];
    top.ctx_addr = ctx_addr;
    top.saved_r1 = ctx.r1.u32;
    top.saved_r31 = ctx.r31.u32;
    return &top.env;
  }
  FiberJmpEntry& entry = g_fiber_jmp_stack[g_fiber_jmp_depth++];
  entry.ctx_addr = ctx_addr;
  entry.saved_r1 = ctx.r1.u32;
  entry.saved_r31 = ctx.r31.u32;
  return &entry.env;
}

inline void FiberPopJmpBuf(uint32_t ctx_addr) noexcept {
  for (size_t i = g_fiber_jmp_depth; i > 0; --i) {
    if (g_fiber_jmp_stack[i - 1].ctx_addr == ctx_addr) {
      g_fiber_jmp_depth = i - 1;
      return;
    }
  }
}

// Function-scoped RAII guard for callers of sub_82701240.
// Fields are volatile so longjmp back into the owning frame can never clobber them.
struct FiberJmpGuard {
  volatile size_t saved_depth = 0;
  volatile bool armed = false;

  FiberJmpGuard() noexcept = default;

  jmp_buf* arm(uint32_t ctx_addr, const PPCContext& ctx) noexcept {
    if (armed) {
      const size_t idx = saved_depth;
      if (idx < kMaxFiberJmpDepth) {
        g_fiber_jmp_depth = idx + 1;
        FiberJmpEntry& entry = g_fiber_jmp_stack[idx];
        entry.ctx_addr = ctx_addr;
        entry.saved_r1 = ctx.r1.u32;
        entry.saved_r31 = ctx.r31.u32;
        return &entry.env;
      }
    }
    saved_depth = g_fiber_jmp_depth;
    armed = true;
    return FiberPushJmpBuf(ctx_addr, ctx);
  }

  ~FiberJmpGuard() noexcept {
    if (armed) {
      const size_t target = saved_depth;
      if (g_fiber_jmp_depth > target) {
        g_fiber_jmp_depth = target;
      }
    }
  }
};

[[noreturn]] inline void FiberLongjmp(uint32_t ctx_addr, uint64_t return_value) {
  if (g_fiber_jmp_depth == 0) {
    REXLOG_ERROR("FIBER: longjmp(ctx=0x{:08X}, ret={}) with empty jmp_buf stack!",
                 ctx_addr, static_cast<int64_t>(return_value));
    std::abort();
  }
  size_t match_idx = g_fiber_jmp_depth - 1;
  bool matched = false;
  for (size_t i = g_fiber_jmp_depth; i > 0; --i) {
    if (g_fiber_jmp_stack[i - 1].ctx_addr == ctx_addr) {
      match_idx = i - 1;
      matched = true;
      break;
    }
  }
  if (!matched) {
    REXLOG_WARN("FIBER: longjmp ctx=0x{:08X} not found in stack (depth={}), falling back to top ctx=0x{:08X}",
                ctx_addr, g_fiber_jmp_depth, g_fiber_jmp_stack[match_idx].ctx_addr);
  }
  // Pop all inner frames above match_idx; keep match_idx live until its owning frame exits.
  g_fiber_jmp_depth = match_idx + 1;
  g_longjmp_target_ctx = g_fiber_jmp_stack[match_idx].ctx_addr;
  g_longjmp_return_value = return_value;
  REXLOG_INFO("FIBER: longjmp ctx=0x{:08X} -> slot={} (depth={}), ret={}",
              ctx_addr, match_idx, g_fiber_jmp_depth, static_cast<int64_t>(return_value));
  longjmp(g_fiber_jmp_stack[match_idx].env, 1);
}

inline void FiberRestoreContext(PPCContext& ctx, uint8_t* base) noexcept {
  const uint32_t addr = g_longjmp_target_ctx;
  if (addr == 0) return;
#if defined(_WIN32) || (defined(__APPLE__) && defined(__aarch64__))
  const uint32_t phys_offset = (addr >= 0xE0000000u) ? 0x1000u : 0u;
#else
  const uint32_t phys_offset = 0u;
#endif
  const uint8_t* ptr = base + addr + phys_offset;
  auto load_be64 = [ptr](size_t off) noexcept -> uint64_t {
    uint64_t raw = 0;
    std::memcpy(&raw, ptr + off, sizeof(raw));
    return __builtin_bswap64(raw);
  };
  auto load_be32 = [ptr](size_t off) noexcept -> uint32_t {
    uint32_t raw = 0;
    std::memcpy(&raw, ptr + off, sizeof(raw));
    return __builtin_bswap32(raw);
  };

  // Match exact guest jmp_buf layout written by sub_82701240 and read by sub_82700CE0:
  //   [0..136]   f14..f31 (u64 each)
  //   [144]      r1       (u64)
  //   [152..296] r13..r31 (u64 each)
  //   [304]      cr       (u32)
  //   [308]      lr       (u32)
  //   [320..1328] v64..v127 (already restored into ctx by sub_82700CE0 before longjmp)
  ctx.f14.u64 = load_be64(0);
  ctx.f15.u64 = load_be64(8);
  ctx.f16.u64 = load_be64(16);
  ctx.f17.u64 = load_be64(24);
  ctx.f18.u64 = load_be64(32);
  ctx.f19.u64 = load_be64(40);
  ctx.f20.u64 = load_be64(48);
  ctx.f21.u64 = load_be64(56);
  ctx.f22.u64 = load_be64(64);
  ctx.f23.u64 = load_be64(72);
  ctx.f24.u64 = load_be64(80);
  ctx.f25.u64 = load_be64(88);
  ctx.f26.u64 = load_be64(96);
  ctx.f27.u64 = load_be64(104);
  ctx.f28.u64 = load_be64(112);
  ctx.f29.u64 = load_be64(120);
  ctx.f30.u64 = load_be64(128);
  ctx.f31.u64 = load_be64(136);

  ctx.r1.u64  = load_be64(144);
  ctx.r13.u64 = load_be64(152);
  ctx.r14.u64 = load_be64(160);
  ctx.r15.u64 = load_be64(168);
  ctx.r16.u64 = load_be64(176);
  ctx.r17.u64 = load_be64(184);
  ctx.r18.u64 = load_be64(192);
  ctx.r19.u64 = load_be64(200);
  ctx.r20.u64 = load_be64(208);
  ctx.r21.u64 = load_be64(216);
  ctx.r22.u64 = load_be64(224);
  ctx.r23.u64 = load_be64(232);
  ctx.r24.u64 = load_be64(240);
  ctx.r25.u64 = load_be64(248);
  ctx.r26.u64 = load_be64(256);
  ctx.r27.u64 = load_be64(264);
  ctx.r28.u64 = load_be64(272);
  ctx.r29.u64 = load_be64(280);
  ctx.r30.u64 = load_be64(288);
  ctx.r31.u64 = load_be64(296);

  const uint32_t cr = load_be32(304);
  ctx.cr0.lt = (cr & 0x80000000u) != 0; ctx.cr0.gt = (cr & 0x40000000u) != 0;
  ctx.cr0.eq = (cr & 0x20000000u) != 0; ctx.cr0.so = (cr & 0x10000000u) != 0;
  ctx.cr1.lt = (cr & 0x08000000u) != 0; ctx.cr1.gt = (cr & 0x04000000u) != 0;
  ctx.cr1.eq = (cr & 0x02000000u) != 0; ctx.cr1.so = (cr & 0x01000000u) != 0;
  ctx.cr2.lt = (cr & 0x00800000u) != 0; ctx.cr2.gt = (cr & 0x00400000u) != 0;
  ctx.cr2.eq = (cr & 0x00200000u) != 0; ctx.cr2.so = (cr & 0x00100000u) != 0;
  ctx.cr3.lt = (cr & 0x00080000u) != 0; ctx.cr3.gt = (cr & 0x00040000u) != 0;
  ctx.cr3.eq = (cr & 0x00020000u) != 0; ctx.cr3.so = (cr & 0x00010000u) != 0;
  ctx.cr4.lt = (cr & 0x00008000u) != 0; ctx.cr4.gt = (cr & 0x00004000u) != 0;
  ctx.cr4.eq = (cr & 0x00002000u) != 0; ctx.cr4.so = (cr & 0x00001000u) != 0;
  ctx.cr5.lt = (cr & 0x00000800u) != 0; ctx.cr5.gt = (cr & 0x00000400u) != 0;
  ctx.cr5.eq = (cr & 0x00000200u) != 0; ctx.cr5.so = (cr & 0x00000100u) != 0;
  ctx.cr6.lt = (cr & 0x00000080u) != 0; ctx.cr6.gt = (cr & 0x00000040u) != 0;
  ctx.cr6.eq = (cr & 0x00000020u) != 0; ctx.cr6.so = (cr & 0x00000010u) != 0;
  ctx.cr7.lt = (cr & 0x00000008u) != 0; ctx.cr7.gt = (cr & 0x00000004u) != 0;
  ctx.cr7.eq = (cr & 0x00000002u) != 0; ctx.cr7.so = (cr & 0x00000001u) != 0;

  ctx.lr = load_be32(308);
  ctx.r3.u64 = g_longjmp_return_value;
  REXLOG_INFO("FIBER: restored ctx=0x{:08X} r1=0x{:08X} r31=0x{:08X} lr=0x{:08X} r3={}",
              addr, ctx.r1.u32, ctx.r31.u32, static_cast<uint32_t>(ctx.lr), ctx.r3.s32);
}

inline float g_ultrawide_target_aspect = 0.0f;
inline uint32_t g_ultrawide_hook_call_count = 0;
inline uint32_t g_ultrawide_xscale_hook_call_count = 0;

constexpr double kNativeAspect = 1.7777778;

// Fix (upstream d6187367): use f64 consistently — reading the lower 32 bits of
// a double register as float produced denormal values, causing the hook guard
// (f29.f32 > 0.1f) to always fail. The aspect ratio lives in the full 64-bit
// slot, so we must read/write f64.
inline void UltrawideAspectHook(rex::ppc::Register& f29) {
  if (g_ultrawide_target_aspect > 0.0f &&
      f29.f64 > 0.1 && f29.f64 < 1000.0) {
    uint32_t count = ++g_ultrawide_hook_call_count;
    if (count == 1 || (count % 300) == 0) {
      REXLOG_INFO("ULTRAWIDE: y-scale hook #{}, keeping aspect at {:.4f} (was {:.4f})",
                  count, kNativeAspect, f29.f64);
    }
    f29.f64 = kNativeAspect;
  }
}

// Horizontal scale hook: scales the X column of the projection matrix so that
// geometry fills the wider viewport instead of being stretched.
inline void UltrawideXScaleHook(rex::ppc::Register& f12) {
  if (g_ultrawide_target_aspect > 0.0f) {
    double scale = kNativeAspect / static_cast<double>(g_ultrawide_target_aspect);
    uint32_t count = ++g_ultrawide_xscale_hook_call_count;
    if (count == 1 || (count % 300) == 0) {
      REXLOG_INFO("ULTRAWIDE: x-scale hook #{}, scaling m[0] by {:.4f} (f12={:.4f} -> {:.4f})",
                  count, scale, f12.f64, f12.f64 * scale);
    }
    f12.f64 = f12.f64 * scale;
  }
}

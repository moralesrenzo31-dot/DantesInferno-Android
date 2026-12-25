// Android TU0 D3D-layer hooks for renderer=dante (DiligentCore / Vulkan).
// All 12 addresses below are verified directly against TU0 default.xex
// (generated/default/dantes_inferno_recomp.*.cpp) using exact XDK D3D device
// struct offsets (+10908/+10928/+11992/+12612/+12616/+12632/+12868/+12872/+13652)
// and VdSwap / DrawIndexedVertices call graphs.
//
// When renderer=xenos (default), every hook simply forwards to __imp__sub_XXXX
// with zero overhead and zero behavioral change.

#include "guest_gpu_state.h"
#include "renderdoc_capture.h"
#include "renderer.h"
#include "state_verifier.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging/macros.h>
#include <rex/ppc/context.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#if defined(__ANDROID__)
#include <android/log.h>
#endif

REXCVAR_DEFINE_INT32(d3d_trace_frames, 0, "Diagnostics",
                     "Log hooked D3D API calls for the next N frames")
    .range(0, 1000);

namespace {

std::atomic<bool> g_native_active{false};
thread_local int g_draw_depth = 0;

inline bool NativeActive() noexcept {
  return g_native_active.load(std::memory_order_relaxed);
}

inline uint32_t ArgReg(const PPCContext& ctx, int reg) noexcept {
  switch (reg) {
    case 3: return ctx.r3.u32;
    case 4: return ctx.r4.u32;
    case 5: return ctx.r5.u32;
    case 6: return ctx.r6.u32;
    case 7: return ctx.r7.u32;
    case 8: return ctx.r8.u32;
    case 9: return ctx.r9.u32;
    case 10: return ctx.r10.u32;
    default: return 0;
  }
}

inline renderer::CallArgs CaptureArgs(const PPCContext& ctx) noexcept {
  renderer::CallArgs args{};
  for (int i = 0; i < 8; ++i) args.r[i] = ArgReg(ctx, 3 + i);
  args.f1 = ctx.f1.f64;
  return args;
}

void FrameHeartbeat() {
  using Clock = std::chrono::steady_clock;
  static Clock::time_point window_start = Clock::now();
  static uint32_t frames = 0;
  ++frames;
  const double seconds = std::chrono::duration<double>(Clock::now() - window_start).count();
  if (seconds < 5.0) return;
  REXLOG_INFO("DANTE-FRAME-HB fps={:.1f} host_rendering={}", frames / seconds,
              rex::cvar::Query<bool>("gpu_host_rendering"));
#if defined(__ANDROID__)
  __android_log_print(ANDROID_LOG_INFO, "DantesNative",
                      "DANTE-FRAME-HB fps=%.1f (frames=%u in %.2fs)",
                      frames / seconds, frames, seconds);
#endif
  frames = 0;
  window_start = Clock::now();
}

}  // namespace

namespace renderer {
void SetNativeHooksActive(bool active) noexcept {
  g_native_active.store(active, std::memory_order_release);
}
}  // namespace renderer

#define TU0_DRAW_HOOK_AFTER(addr, kind, after)                                        \
  REX_EXTERN(__imp__sub_##addr);                                                      \
  REX_HOOK_RAW(sub_##addr) {                                                          \
    if (!NativeActive()) {                                                            \
      __imp__sub_##addr(ctx, base);                                                   \
      return;                                                                         \
    }                                                                                 \
    renderer::TrackDrawFlush(ctx.r3.u32, base);                                       \
    if (g_draw_depth == 0) renderer::BeforeDraw(ctx.r3.u32, base);                    \
    renderer::CallArgs draw_args = CaptureArgs(ctx);                                  \
    if constexpr (renderer::DrawKind::kind == renderer::DrawKind::kIndexed) {         \
      if (g_draw_depth == 0 && draw_args.r[4] > 65535u) {                             \
        draw_args.write_ptr_before = renderer::CommandBufferWritePtr(ctx.r3.u32, base); \
        draw_args.segment_switches_before = renderer::SegmentSwitchCount();           \
      }                                                                               \
    }                                                                                 \
    ++g_draw_depth;                                                                   \
    __imp__sub_##addr(ctx, base);                                                     \
    --g_draw_depth;                                                                   \
    if (g_draw_depth == 0) {                                                          \
      renderer::AfterDraw(draw_args, renderer::DrawKind::kind, base);                 \
    }                                                                                 \
    after;                                                                            \
  }

#define TU0_DRAW_HOOK(addr, kind) TU0_DRAW_HOOK_AFTER(addr, kind, (void)0)

// --- Draw & inline vertex paths (TU2 0x8291xxxx - 0x197318) ---
TU0_DRAW_HOOK(82786010, kIndexed)   // D3DDevice_DrawIndexedVertices (TU2 0x8291D328)
TU0_DRAW_HOOK(82785C20, kAuto)      // D3DDevice_DrawVertices        (TU2 0x8291CF38)
TU0_DRAW_HOOK(82785BD8, kInlineUP)  // D3DDevice_DrawVerticesUP      (TU2 0x8291CEF0)

TU0_DRAW_HOOK_AFTER(82785740, kInline,
                    renderer::AfterBeginVertices(draw_args, ctx.r3.u32))  // BeginVertices (TU2 0x8291CA58)

REX_EXTERN(__imp__sub_82785730);  // D3DDevice_EndVertices (TU2 0x8291CA48)
REX_HOOK_RAW(sub_82785730) {
  __imp__sub_82785730(ctx, base);
  if (NativeActive()) {
    renderer::AfterEndVertices(base);
  }
}

REX_EXTERN(__imp__sub_82786460);  // LoadShaderConstantsFromBuffer (TU2 0x8291D778)
REX_HOOK_RAW(sub_82786460) {
  if (NativeActive()) {
    renderer::TrackConstantBufferLoad(ctx, base);
  }
  __imp__sub_82786460(ctx, base);
}

// --- Clear & Resolve ---
// TU0 0x826769A0 = D3DDevice_Clear (TU2 0x827EDC18, delta 0x177278).
// Note: 0x82676878 is the internal D3DDevice_ClearF(dev, flags, pRect, float4* pColor, Z, stencil)
// called by 0x826769A0; hooking ClearF instead of Clear passed stack pointer (r1+80) as flags!
REX_EXTERN(__imp__sub_826769A0);  // D3DDevice_Clear (TU2 0x827EDC18)
REX_HOOK_RAW(sub_826769A0) {
  if (!NativeActive()) {
    __imp__sub_826769A0(ctx, base);
    return;
  }
  renderer::CallArgs args = CaptureArgs(ctx);
  args.write_ptr_before = renderer::CommandBufferWritePtr(ctx.r3.u32, base);
  args.segment_switches_before = renderer::SegmentSwitchCount();
  __imp__sub_826769A0(ctx, base);
  renderer::AfterClear(args, base);
}

REX_EXTERN(__imp__sub_82670B18);  // D3DDevice_Resolve (TU0 0x82670B18 / TU2 0x827E5B18)
REX_HOOK_RAW(sub_82670B18) {
  if (!NativeActive()) {
    __imp__sub_82670B18(ctx, base);
    return;
  }
  renderer::CallArgs args = CaptureArgs(ctx);
  args.write_ptr_before = renderer::CommandBufferWritePtr(ctx.r3.u32, base);
  args.segment_switches_before = renderer::SegmentSwitchCount();
  // TU0 Resolve reads the stencil word from 460(r1) after its 368-byte
  // prologue. The caller's slot is +92, not the Clear() integer register.
  const uint8_t clear_stencil = (args.r[1] & 0x200u)
      ? uint8_t(guest::Load32(base, ctx.r1.u32 + 92u)) : 0;
  __imp__sub_82670B18(ctx, base);
  renderer::AfterResolve(args, base, clear_stencil);
}

// --- Program flush (TU2 0x827EA4A0 -> TU0 0x82673228) ---
REX_EXTERN(__imp__sub_82673228);
REX_HOOK_RAW(sub_82673228) {
  if (!NativeActive()) {
    __imp__sub_82673228(ctx, base);
    return;
  }
  const uint32_t dev = ctx.r3.u32;
  renderer::BeforeProgramFlush(dev, base);
  __imp__sub_82673228(ctx, base);
  renderer::AfterProgramFlush(dev, base);
}

// --- Command buffer reservation (TU2 0x827D3F10 / 0x827D4148 - 0x17A7E0) ---
REX_EXTERN(__imp__sub_82659730);
REX_HOOK_RAW(sub_82659730) {
  if (!NativeActive()) {
    __imp__sub_82659730(ctx, base);
    return;
  }
  const uint32_t old_ptr = renderer::CommandBufferWritePtr(ctx.r3.u32, base);
  __imp__sub_82659730(ctx, base);
  renderer::RecordSegmentSwitch(old_ptr, ctx.r3.u32);
  renderer::AfterCommandBufferReserve(ctx.r3.u32);
}

REX_EXTERN(__imp__sub_82659968);
REX_HOOK_RAW(sub_82659968) {
  __imp__sub_82659968(ctx, base);
  if (NativeActive() && ctx.r3.u32) {
    renderer::AfterCommandBufferReserve(ctx.r3.u32);
  }
}

// --- Swap (unique VdSwap caller: TU0 0x8265F9B0, TU2 0x827D4EE0) ---
REX_EXTERN(__imp__sub_8265F9B0);
REX_HOOK_RAW(sub_8265F9B0) {
  if (!NativeActive()) {
    __imp__sub_8265F9B0(ctx, base);
    return;
  }
  renderer::CallArgs args = CaptureArgs(ctx);
  __imp__sub_8265F9B0(ctx, base);
  renderer::AfterSwap(args, base, false);
  FrameHeartbeat();
}

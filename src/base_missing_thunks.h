#pragma once

// Base 1.0 (TU0, 0xBA0000) safe bounded live-PPC thunk recovery for indirect
// targets absent from generated/default/dantes_inferno_register.cpp.
//
// Strictly validates live PPC32 instructions in Base 1.0's code range
// (0x82170000..0x827E0000) before dispatching ONLY standard compiler-emitted
// thunks (`blr`, `li r3, imm; blr`, `b rel`, `addi r3, r3, imm; b rel`,
// `mr r3, r4; b rel`, direct/outer vtable forwards, and optional member
// callback forwards). Never guesses arbitrary functions and restores modified
// registers on any rejected/unregistered target.
//
// Pure header-only logic (with injectable memory/dispatch callbacks) so both
// libdantes_inferno.so and offline host C++ unit tests exercise identical code.

#include "guest_memory.h"

#include <rex/ppc/context.h>

#include <cstdint>

namespace dantes::base_thunks {

inline constexpr uint32_t kBaseCodeStart = 0x82170000u;
inline constexpr uint32_t kBaseCodeEnd = 0x827E0000u;

inline bool IsBaseCodeAddress(uint32_t addr) noexcept {
  return (addr & 3u) == 0u && addr >= kBaseCodeStart && addr < kBaseCodeEnd;
}

inline int32_t SignExtend26(uint32_t insn) noexcept {
  uint32_t li = insn & 0x03FFFFFCu;
  if (li & 0x02000000u) li |= 0xFC000000u;
  return static_cast<int32_t>(li);
}

inline bool DecodeUnconditionalBranch(uint32_t pc, uint32_t insn, uint32_t& out_target) noexcept {
  // PPC `b target` (AA=0, LK=0): opcode 18 -> (insn & 0xFC000003) == 0x48000000
  if ((insn & 0xFC000003u) != 0x48000000u) return false;
  out_target = static_cast<uint32_t>(pc + static_cast<uint32_t>(SignExtend26(insn)));
  return true;
}

inline int16_t SignExtend16(uint32_t insn) noexcept {
  return static_cast<int16_t>(insn & 0xFFFFu);
}

enum class ThunkMatchKind : uint8_t {
  kNone = 0,
  kBlr,
  kReturnImm,
  kTailBranch,
  kThisAdjustTailBranch,
  kMoveR4ToR3TailBranch,
  kDirectVtableForward,
  kOuterVtableForward,
  kOptionalCallbackForward,
};

template <typename ReadableFn, typename DispatchFn>
inline ThunkMatchKind TryExecuteUnresolvedThunk(uint32_t target, PPCContext& ctx, uint8_t* base,
                                                ReadableFn&& readable,
                                                DispatchFn&& dispatch_registered,
                                                int depth = 0) noexcept {
  if (!base || depth >= 8 || !IsBaseCodeAddress(target) || !readable(target, 4u)) {
    return ThunkMatchKind::kNone;
  }

  const uint32_t w0 = guest::Load32(base, target);

  // 1. `blr`
  if (w0 == 0x4E800020u) {
    return ThunkMatchKind::kBlr;
  }

  // 2. Direct unconditional tail branch: `b rel`
  uint32_t branch_target = 0;
  if (DecodeUnconditionalBranch(target, w0, branch_target)) {
    if (branch_target == target) return ThunkMatchKind::kNone;
    if (dispatch_registered(branch_target, ctx, base)) {
      return ThunkMatchKind::kTailBranch;
    }
    if (TryExecuteUnresolvedThunk(branch_target, ctx, base, readable, dispatch_registered,
                                  depth + 1) != ThunkMatchKind::kNone) {
      return ThunkMatchKind::kTailBranch;
    }
    return ThunkMatchKind::kNone;
  }

  if (!readable(target, 8u)) return ThunkMatchKind::kNone;
  const uint32_t w1 = guest::Load32(base, target + 4u);

  // 3. `li r3, simm16; blr`
  if ((w0 & 0xFFFF0000u) == 0x38600000u && w1 == 0x4E800020u) {
    ctx.r3.s64 = static_cast<int64_t>(SignExtend16(w0));
    return ThunkMatchKind::kReturnImm;
  }

  // 4. Multiple-inheritance `this` adjuster thunk: `addi r3, r3, simm16; b rel`
  if ((w0 & 0xFFFF0000u) == 0x38630000u &&
      DecodeUnconditionalBranch(target + 4u, w1, branch_target)) {
    if (branch_target == target) return ThunkMatchKind::kNone;
    const uint64_t saved_r3 = ctx.r3.u64;
    const uint32_t adjusted = static_cast<uint32_t>(
        ctx.r3.u32 + static_cast<uint32_t>(static_cast<int32_t>(SignExtend16(w0))));
    ctx.r3.u64 = adjusted;
    if (dispatch_registered(branch_target, ctx, base)) {
      return ThunkMatchKind::kThisAdjustTailBranch;
    }
    if (TryExecuteUnresolvedThunk(branch_target, ctx, base, readable, dispatch_registered,
                                  depth + 1) != ThunkMatchKind::kNone) {
      return ThunkMatchKind::kThisAdjustTailBranch;
    }
    ctx.r3.u64 = saved_r3;
    return ThunkMatchKind::kNone;
  }

  // 5. `mr r3, r4; b rel`
  if (w0 == 0x7C832378u && DecodeUnconditionalBranch(target + 4u, w1, branch_target)) {
    if (branch_target == target) return ThunkMatchKind::kNone;
    const uint64_t saved_r3 = ctx.r3.u64;
    ctx.r3.u64 = ctx.r4.u64;
    if (dispatch_registered(branch_target, ctx, base)) {
      return ThunkMatchKind::kMoveR4ToR3TailBranch;
    }
    if (TryExecuteUnresolvedThunk(branch_target, ctx, base, readable, dispatch_registered,
                                  depth + 1) != ThunkMatchKind::kNone) {
      return ThunkMatchKind::kMoveR4ToR3TailBranch;
    }
    ctx.r3.u64 = saved_r3;
    return ThunkMatchKind::kNone;
  }

  // 6. 4-instruction direct vtable forwarding thunk:
  //    lwz r11, 0(r3); lwz r11, d(r11); mtctr r11; bctr
  if (readable(target, 16u)) {
    const uint32_t w2 = guest::Load32(base, target + 8u);
    const uint32_t w3 = guest::Load32(base, target + 12u);
    if (w0 == 0x81630000u && (w1 & 0xFFFF0000u) == 0x816B0000u &&
        w2 == 0x7D6903A6u && w3 == 0x4E800420u) {
      const uint32_t obj = ctx.r3.u32;
      if (!readable(obj, 4u)) return ThunkMatchKind::kNone;
      const uint32_t vtable = guest::Load32(base, obj);
      const uint32_t slot_addr = static_cast<uint32_t>(
          vtable + static_cast<uint32_t>(static_cast<int32_t>(SignExtend16(w1))));
      if (!readable(slot_addr, 4u)) return ThunkMatchKind::kNone;
      const uint32_t dest = guest::Load32(base, slot_addr);
      if (dest == target || !IsBaseCodeAddress(dest)) return ThunkMatchKind::kNone;
      const uint64_t saved_r11 = ctx.r11.u64;
      const uint64_t saved_ctr = ctx.ctr.u64;
      ctx.r11.u64 = dest;
      ctx.ctr.u64 = dest;
      if (dispatch_registered(dest, ctx, base)) {
        return ThunkMatchKind::kDirectVtableForward;
      }
      if (TryExecuteUnresolvedThunk(dest, ctx, base, readable, dispatch_registered,
                                    depth + 1) != ThunkMatchKind::kNone) {
        return ThunkMatchKind::kDirectVtableForward;
      }
      ctx.r11.u64 = saved_r11;
      ctx.ctr.u64 = saved_ctr;
      return ThunkMatchKind::kNone;
    }
  }

  // 7. 5-instruction optional member callback forward (same pattern as
  //    Base 1.0 prologue/boss `unresolved_target_82452448`):
  //    lwz r11, d(r3); cmplwi cr6, r11, 0; beqlr cr6; mtctr r11; bctr
  if (readable(target, 20u)) {
    const uint32_t w2 = guest::Load32(base, target + 8u);
    const uint32_t w3 = guest::Load32(base, target + 12u);
    const uint32_t w4 = guest::Load32(base, target + 16u);
    if ((w0 & 0xFFFF0000u) == 0x81630000u && w1 == 0x2B0B0000u &&
        w2 == 0x4D9A0020u && w3 == 0x7D6903A6u && w4 == 0x4E800420u) {
      const uint32_t fn_addr = static_cast<uint32_t>(
          ctx.r3.u32 + static_cast<uint32_t>(static_cast<int32_t>(SignExtend16(w0))));
      if (!readable(fn_addr, 4u)) return ThunkMatchKind::kNone;
      const uint32_t fn = guest::Load32(base, fn_addr);
      if (fn == 0u) {
        ctx.r11.u64 = 0u;
        return ThunkMatchKind::kOptionalCallbackForward;
      }
      if (fn == target || !IsBaseCodeAddress(fn)) return ThunkMatchKind::kNone;
      const uint64_t saved_r11 = ctx.r11.u64;
      const uint64_t saved_ctr = ctx.ctr.u64;
      ctx.r11.u64 = fn;
      ctx.ctr.u64 = fn;
      if (dispatch_registered(fn, ctx, base)) {
        return ThunkMatchKind::kOptionalCallbackForward;
      }
      if (TryExecuteUnresolvedThunk(fn, ctx, base, readable, dispatch_registered,
                                    depth + 1) != ThunkMatchKind::kNone) {
        return ThunkMatchKind::kOptionalCallbackForward;
      }
      ctx.r11.u64 = saved_r11;
      ctx.ctr.u64 = saved_ctr;
      return ThunkMatchKind::kNone;
    }
  }

  // 8. 6-instruction outer-object vtable forwarding thunk:
  //    lwz r11, d0(r3); lwz r3, d1(r11); lwz r11, 0(r3); lwz r11, d2(r11); mtctr r11; bctr
  if (readable(target, 24u)) {
    const uint32_t w2 = guest::Load32(base, target + 8u);
    const uint32_t w3 = guest::Load32(base, target + 12u);
    const uint32_t w4 = guest::Load32(base, target + 16u);
    const uint32_t w5 = guest::Load32(base, target + 20u);
    if ((w0 & 0xFFFF0000u) == 0x81630000u && (w1 & 0xFFFF0000u) == 0x806B0000u &&
        w2 == 0x81630000u && (w3 & 0xFFFF0000u) == 0x816B0000u &&
        w4 == 0x7D6903A6u && w5 == 0x4E800420u) {
      const uint32_t outer_ptr_addr = static_cast<uint32_t>(
          ctx.r3.u32 + static_cast<uint32_t>(static_cast<int32_t>(SignExtend16(w0))));
      if (!readable(outer_ptr_addr, 4u)) return ThunkMatchKind::kNone;
      const uint32_t outer = guest::Load32(base, outer_ptr_addr);
      const uint32_t inner_ptr_addr = static_cast<uint32_t>(
          outer + static_cast<uint32_t>(static_cast<int32_t>(SignExtend16(w1))));
      if (!readable(inner_ptr_addr, 4u)) return ThunkMatchKind::kNone;
      const uint32_t inner = guest::Load32(base, inner_ptr_addr);
      if (!readable(inner, 4u)) return ThunkMatchKind::kNone;
      const uint32_t vtable = guest::Load32(base, inner);
      const uint32_t slot_addr = static_cast<uint32_t>(
          vtable + static_cast<uint32_t>(static_cast<int32_t>(SignExtend16(w3))));
      if (!readable(slot_addr, 4u)) return ThunkMatchKind::kNone;
      const uint32_t dest = guest::Load32(base, slot_addr);
      if (dest == target || !IsBaseCodeAddress(dest)) return ThunkMatchKind::kNone;
      const uint64_t saved_r3 = ctx.r3.u64;
      const uint64_t saved_r11 = ctx.r11.u64;
      const uint64_t saved_ctr = ctx.ctr.u64;
      ctx.r3.u64 = inner;
      ctx.r11.u64 = dest;
      ctx.ctr.u64 = dest;
      if (dispatch_registered(dest, ctx, base)) {
        return ThunkMatchKind::kOuterVtableForward;
      }
      if (TryExecuteUnresolvedThunk(dest, ctx, base, readable, dispatch_registered,
                                    depth + 1) != ThunkMatchKind::kNone) {
        return ThunkMatchKind::kOuterVtableForward;
      }
      ctx.r3.u64 = saved_r3;
      ctx.r11.u64 = saved_r11;
      ctx.ctr.u64 = saved_ctr;
      return ThunkMatchKind::kNone;
    }
  }

  return ThunkMatchKind::kNone;
}

}  // namespace dantes::base_thunks

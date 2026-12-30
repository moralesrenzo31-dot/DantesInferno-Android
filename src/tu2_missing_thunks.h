#pragma once

// Title Update 2 (TU2, 0xD70000) missing function registration & safe live-PPC
// thunk recovery.
//
// Root cause of TU2 startup crash (#11, #19, #4):
//   - Base 1.0's manifest recovered 0x82430FF0 (PhysicalAllocator::Alloc, 80 B),
//     0x82430FD8 (blr), and 0x8247D8E0..928 (4 outer-vtable forwarding thunks).
//   - generated/tu2 omitted their exact TU2 counterparts:
//       0x82531488 (PhysicalAllocator::Alloc -> tail-call sub_8281CB98 XPhysicalAlloc)
//       0x82531470 (blr)
//       0x825B4998, 0x825B49B0, 0x825B49C8, 0x825B49E0 (6-insn forwarding thunks)
//   - Calling unregistered 0x82531488 via SafeUnresolvedGuestFunctionTrap left
//     r3 = 0x82B64998 (the allocator object itself), causing sub_827D4290 to
//     overwrite *(0x82B64998) with 0x00000D02 and crash on the next alloc.
//
// Pure header-only logic (with injectable memory/dispatch callbacks) so both
// libdantes_inferno_tu2.so and offline host C++ unit tests exercise identical code.

#include "guest_memory.h"

#include <rex/ppc/context.h>

#include <cstdint>

namespace dantes::tu2 {

inline constexpr uint32_t kTu2CodeStart = 0x821B0000u;
inline constexpr uint32_t kTu2CodeEnd = 0x82970000u;
inline constexpr uint32_t kTu2PhysicalAllocSingleton = 0x82B64998u;
inline constexpr uint32_t kTu2PhysicalAllocFn = 0x82531488u;
inline constexpr uint32_t kTu2PhysicalAllocBlr = 0x82531470u;
inline constexpr uint32_t kTu2XPhysicalAllocFn = 0x8281CB98u;
inline constexpr uint32_t kTu2SubobjectFn = 0x8270A800u;

// The TU2 vtable entry returns the member at +136, not the owning object.
// Verify both instructions before installing a handler for this TU2 build.
template <typename ReadableFn>
inline bool MatchesSubobjectGetter(const uint8_t* base, ReadableFn&& readable) noexcept {
  return base && readable(kTu2SubobjectFn, 8u) &&
         guest::Load32(base, kTu2SubobjectFn) == 0x38630088u &&
         guest::Load32(base, kTu2SubobjectFn + 4u) == 0x4E800020u;
}

inline void GetTu2Subobject(PPCContext& ctx, uint8_t*) noexcept {
  ctx.r3.u64 += 136u;
}

inline constexpr uint32_t kTu2ForwardThunkAddrs[4] = {
    0x825B4998u,
    0x825B49B0u,
    0x825B49C8u,
    0x825B49E0u,
};
inline constexpr int16_t kTu2ForwardThunkOffsets[4] = {28, 32, 80, 84};

inline bool IsTu2CodeAddress(uint32_t addr) noexcept {
  return (addr & 3u) == 0u && addr >= kTu2CodeStart && addr < kTu2CodeEnd;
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

// TU2 startup runs a table of indirect initializers. The generated mapping
// jumps from 82948730 to 82948C28. Only accept the 51 aligned descriptor
// constructors and the final zero-initializer from this gap. Decode the live
// instructions, validate the data ranges, then call the existing guest body.
template <typename AccessFn, typename StoreFn, typename ClearFn>
inline bool TryStartupInitializer(uint32_t pc, PPCContext& ctx, uint8_t* base,
                                  AccessFn&& access, StoreFn&& store, ClearFn&& clear) noexcept {
  constexpr uint32_t first = 0x82948748u, last = 0x82948C10u;
  if (!base || pc < first || pc > last || (pc - first) % 24u != 0 ||
      !access(pc, pc == last ? 20u : 24u, false)) return false;
  const auto word = [&](uint32_t i) { return guest::Load32(base, pc + i * 4u); };
  uint32_t dest = 0;
  if (pc == last) {
    if (word(0) != 0x3D6082B8u || word(1) != 0x38A0002Cu ||
        word(2) != 0x386B6F88u || word(3) != 0x38800000u ||
        !DecodeUnconditionalBranch(pc + 16u, word(4), dest) || dest != 0x828773D0u ||
        !access(0x82B86F88u, 44u, true)) return false;
    ctx.r11.s64 = static_cast<int32_t>(0x82B80000u);
    ctx.r3.s64 = ctx.r11.s64 + 28552;
    ctx.r4.s64 = 0;
    ctx.r5.s64 = 44;
    clear(ctx, base);
    return true;
  }
  const uint32_t hi = word(0), src = word(2), dst = word(3), count = word(4);
  if (hi < 0x3D608200u || hi > 0x3D608202u || word(1) != 0x3D4082B8u ||
      (src >> 16) != 0x388Bu || (dst >> 16) != 0x386Au ||
      count < 0x38A00001u || count > 0x38A00014u ||
      !DecodeUnconditionalBranch(pc + 20u, word(5), dest) || dest != 0x826B89A0u) return false;
  const int64_t r11 = static_cast<int32_t>(hi << 16);
  const int64_t r10 = static_cast<int32_t>(0x82B80000u);
  const uint32_t source = static_cast<uint32_t>(r11 + SignExtend16(src));
  const uint32_t slot = static_cast<uint32_t>(r10 + SignExtend16(dst));
  if (source < 0x82000000u || source >= 0x82020000u || (source & 3u) ||
      slot < 0x82B86D80u || slot > 0x82B86F78u || (slot & 7u) ||
      !access(source, 4u, false) || !access(slot, 8u, true)) return false;
  ctx.r11.s64 = r11;
  ctx.r10.s64 = r10;
  ctx.r4.s64 = r11 + SignExtend16(src);
  ctx.r3.s64 = r10 + SignExtend16(dst);
  ctx.r5.s64 = SignExtend16(count);
  store(ctx, base);
  return true;
}

// Verifies the exact 20-instruction PPC32 body of PhysicalAllocator::Alloc
// (Base 1.0 0x82430FF0 == TU2 0x82531488) ending with `b 0x8281CB98`.
template <typename ReadableFn>
inline bool MatchesPhysicalAllocatorAlloc(const uint8_t* base, uint32_t addr,
                                          ReadableFn&& readable) noexcept {
  if (!base || !IsTu2CodeAddress(addr) || !readable(addr, 80u)) return false;
  const uint32_t w0 = guest::Load32(base, addr + 0x00u);   // mr r11, r5
  const uint32_t w1 = guest::Load32(base, addr + 0x04u);   // mr r3, r4
  const uint32_t w2 = guest::Load32(base, addr + 0x08u);   // li r6, 4
  const uint32_t w3 = guest::Load32(base, addr + 0x0Cu);   // li r5, 16
  const uint32_t w4 = guest::Load32(base, addr + 0x10u);   // b +0x30
  const uint32_t w18 = guest::Load32(base, addr + 0x48u);  // li r4, -1
  const uint32_t w19 = guest::Load32(base, addr + 0x4Cu);  // b 0x8281CB98
  if (w0 != 0x7CAB2B78u || w1 != 0x7C832378u || w2 != 0x38C00004u ||
      w3 != 0x38A00010u || w4 != 0x48000030u || w18 != 0x3880FFFFu) {
    return false;
  }
  uint32_t tail_target = 0;
  return DecodeUnconditionalBranch(addr + 0x4Cu, w19, tail_target) &&
         tail_target == kTu2XPhysicalAllocFn;
}

// Verifies the 6-instruction outer-object vtable forwarding thunk:
//   lwz r11, d0(r3)
//   lwz r3,  d1(r11)
//   lwz r11, 0(r3)
//   lwz r11, d2(r11)
//   mtctr r11
//   bctr
template <typename ReadableFn>
inline bool MatchesOuterVtableForwardThunk(const uint8_t* base, uint32_t addr,
                                           ReadableFn&& readable,
                                           int16_t& out_d0, int16_t& out_d1,
                                           int16_t& out_d2) noexcept {
  if (!base || !IsTu2CodeAddress(addr) || !readable(addr, 24u)) return false;
  const uint32_t w0 = guest::Load32(base, addr + 0u);
  const uint32_t w1 = guest::Load32(base, addr + 4u);
  const uint32_t w2 = guest::Load32(base, addr + 8u);
  const uint32_t w3 = guest::Load32(base, addr + 12u);
  const uint32_t w4 = guest::Load32(base, addr + 16u);
  const uint32_t w5 = guest::Load32(base, addr + 20u);
  if ((w0 & 0xFFFF0000u) != 0x81630000u) return false;  // lwz r11, d0(r3)
  if ((w1 & 0xFFFF0000u) != 0x806B0000u) return false;  // lwz r3, d1(r11)
  if (w2 != 0x81630000u) return false;                  // lwz r11, 0(r3)
  if ((w3 & 0xFFFF0000u) != 0x816B0000u) return false;  // lwz r11, d2(r11)
  if (w4 != 0x7D6903A6u || w5 != 0x4E800420u) return false;
  out_d0 = SignExtend16(w0);
  out_d1 = SignExtend16(w1);
  out_d2 = SignExtend16(w3);
  return true;
}

// Exact twin of Base 1.0 unresolved_target_82430FF0 (PhysicalAllocator::Alloc).
// Walks optional param nodes {tag, val, next}:
//   tag == 2       -> alignment (r5, default 16)
//   tag == 0x10002 -> protect   (r6, default 4 = PAGE_READWRITE)
// Sets r3 = size (incoming r4), r4 = -1, and tail-calls XPhysicalAlloc (0x8281CB98).
template <typename ReadableFn, typename AllocFn>
inline void ExecutePhysicalAllocatorAlloc(PPCContext& ctx, uint8_t* base,
                                          ReadableFn&& readable,
                                          AllocFn&& x_physical_alloc) noexcept {
  uint32_t node = ctx.r5.u32;
  ctx.r3.u64 = ctx.r4.u64;
  ctx.r6.s64 = 4;
  ctx.r5.s64 = 16;
  for (uint32_t steps = 0; node != 0u && steps < 64u; ++steps) {
    if (!readable(node, 12u)) break;
    const uint32_t tag = guest::Load32(base, node);
    if (tag == 2u) {
      ctx.r5.u64 = guest::Load32(base, node + 4u);
    } else if (tag == 0x10002u) {
      ctx.r6.u64 = guest::Load32(base, node + 4u);
    }
    node = guest::Load32(base, node + 8u);
  }
  ctx.r11.u64 = node;
  ctx.r4.s64 = -1;
  x_physical_alloc(ctx, base);
}

enum class ThunkMatchKind : uint8_t {
  kNone = 0,
  kPhysicalAllocatorAlloc,
  kBlr,
  kReturnImm,
  kTailBranch,
  kThisAdjustTailBranch,
  kMoveR4ToR3TailBranch,
  kDirectVtableForward,
  kOuterVtableForward,
  kSubobjectGetter,
};

// Safe bounded live-PPC thunk executor for TU2-only unregistered vtable/adjuster
// stubs. Handles standard compiler-emitted thunks without guessing arbitrary code.
template <typename ReadableFn, typename DispatchFn, typename AllocFn>
inline ThunkMatchKind TryExecuteUnresolvedThunk(uint32_t target, PPCContext& ctx, uint8_t* base,
                                                ReadableFn&& readable,
                                                DispatchFn&& dispatch_registered,
                                                AllocFn&& x_physical_alloc,
                                                int depth = 0) noexcept {
  if (!base || depth >= 8 || !IsTu2CodeAddress(target) || !readable(target, 4u)) {
    return ThunkMatchKind::kNone;
  }

  if (target == kTu2SubobjectFn && MatchesSubobjectGetter(base, readable)) {
    GetTu2Subobject(ctx, base);
    return ThunkMatchKind::kSubobjectGetter;
  }
  if (MatchesPhysicalAllocatorAlloc(base, target, readable)) {
    ExecutePhysicalAllocatorAlloc(ctx, base, readable, x_physical_alloc);
    return ThunkMatchKind::kPhysicalAllocatorAlloc;
  }

  const uint32_t w0 = guest::Load32(base, target);

  // 1. `blr`
  if (w0 == 0x4E800020u) {
    return ThunkMatchKind::kBlr;
  }

  // 2. Direct unconditional tail branch: `b rel`
  uint32_t branch_target = 0;
  if (DecodeUnconditionalBranch(target, w0, branch_target)) {
    if (dispatch_registered(branch_target, ctx, base)) {
      return ThunkMatchKind::kTailBranch;
    }
    if (TryExecuteUnresolvedThunk(branch_target, ctx, base, readable, dispatch_registered,
                                  x_physical_alloc, depth + 1) != ThunkMatchKind::kNone) {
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
    const uint64_t saved_r3 = ctx.r3.u64;
    const uint32_t adjusted = static_cast<uint32_t>(
        ctx.r3.u32 + static_cast<uint32_t>(static_cast<int32_t>(SignExtend16(w0))));
    ctx.r3.u64 = adjusted;
    if (dispatch_registered(branch_target, ctx, base)) {
      return ThunkMatchKind::kThisAdjustTailBranch;
    }
    if (TryExecuteUnresolvedThunk(branch_target, ctx, base, readable, dispatch_registered,
                                  x_physical_alloc, depth + 1) != ThunkMatchKind::kNone) {
      return ThunkMatchKind::kThisAdjustTailBranch;
    }
    ctx.r3.u64 = saved_r3;
    return ThunkMatchKind::kNone;
  }

  // 5. `mr r3, r4; b rel`
  if (w0 == 0x7C832378u && DecodeUnconditionalBranch(target + 4u, w1, branch_target)) {
    const uint64_t saved_r3 = ctx.r3.u64;
    ctx.r3.u64 = ctx.r4.u64;
    if (dispatch_registered(branch_target, ctx, base)) {
      return ThunkMatchKind::kMoveR4ToR3TailBranch;
    }
    if (TryExecuteUnresolvedThunk(branch_target, ctx, base, readable, dispatch_registered,
                                  x_physical_alloc, depth + 1) != ThunkMatchKind::kNone) {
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
      ctx.r11.u64 = dest;
      ctx.ctr.u64 = dest;
      if (dispatch_registered(dest, ctx, base)) {
        return ThunkMatchKind::kDirectVtableForward;
      }
      if (TryExecuteUnresolvedThunk(dest, ctx, base, readable, dispatch_registered,
                                    x_physical_alloc, depth + 1) != ThunkMatchKind::kNone) {
        return ThunkMatchKind::kDirectVtableForward;
      }
      return ThunkMatchKind::kNone;
    }
  }

  // 7. 6-instruction outer-object vtable forwarding thunk (0x825B4998..E0)
  int16_t d0 = 0, d1 = 0, d2 = 0;
  if (MatchesOuterVtableForwardThunk(base, target, readable, d0, d1, d2)) {
    const uint32_t outer_ptr_addr = static_cast<uint32_t>(
        ctx.r3.u32 + static_cast<uint32_t>(static_cast<int32_t>(d0)));
    if (!readable(outer_ptr_addr, 4u)) return ThunkMatchKind::kNone;
    const uint32_t outer = guest::Load32(base, outer_ptr_addr);
    const uint32_t inner_ptr_addr = static_cast<uint32_t>(
        outer + static_cast<uint32_t>(static_cast<int32_t>(d1)));
    if (!readable(inner_ptr_addr, 4u)) return ThunkMatchKind::kNone;
    const uint32_t inner = guest::Load32(base, inner_ptr_addr);
    if (!readable(inner, 4u)) return ThunkMatchKind::kNone;
    const uint32_t vtable = guest::Load32(base, inner);
    const uint32_t slot_addr = static_cast<uint32_t>(
        vtable + static_cast<uint32_t>(static_cast<int32_t>(d2)));
    if (!readable(slot_addr, 4u)) return ThunkMatchKind::kNone;
    const uint32_t dest = guest::Load32(base, slot_addr);
    ctx.r3.u64 = inner;
    ctx.r11.u64 = dest;
    ctx.ctr.u64 = dest;
    if (dispatch_registered(dest, ctx, base)) {
      return ThunkMatchKind::kOuterVtableForward;
    }
    if (TryExecuteUnresolvedThunk(dest, ctx, base, readable, dispatch_registered,
                                  x_physical_alloc, depth + 1) != ThunkMatchKind::kNone) {
      return ThunkMatchKind::kOuterVtableForward;
    }
    return ThunkMatchKind::kNone;
  }

  return ThunkMatchKind::kNone;
}

}  // namespace dantes::tu2

// Runtime stability & performance hooks for Title Update 2 (TU2, 0xD70000):
//   - Audio voice null-guard recovery (prevents crash on corrupt/modified streams)
//   - Asset package lookup guard (upstream asset_hooks.cpp - modified/translated .viv safety)
//   - Movie torn-down object guard (upstream movie_hooks.cpp)
//   - Animation blend-graph readability guard (upstream animation_hooks.cpp, Android-safe)
//   - GPU fence spin pause (prevents CPU core burn & thermal throttling on Android)
//   - Aligned 128-byte fast memmove

#include "guest_memory.h"
#include "dantes_iso_installer.h"
#include "tu2_missing_thunks.h"

#include <rex/hook.h>
#include <rex/logging/macros.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/runtime.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>

namespace {

inline bool InOneRegion(uint32_t address, uint32_t size) noexcept {
  const uint64_t end = uint64_t(address) + size;
  return end <= 0x100000000ull && (address >= 0xE0000000u) == (end - 1 >= 0xE0000000u);
}

inline bool GuestRangeReadable(uint32_t address, uint32_t size, bool write = false) noexcept {
  if (!address || !size || size - 1u > UINT32_MAX - address) return false;
  auto* mem = rex::system::kernel_memory();
  if (!mem) return false;
  auto* heap = mem->LookupHeap(address);
  if (!heap) return false;
  auto access = heap->QueryRangeAccess(address, address + size - 1u);
  if (write) return access == rex::memory::PageAccess::kReadWrite ||
                    access == rex::memory::PageAccess::kExecuteReadWrite;
  return (static_cast<uint32_t>(access) &
          static_cast<uint32_t>(rex::memory::PageAccess::kReadOnly)) != 0;
}

void LogAssetSkipped(const char* what, uint32_t address, uint32_t lr) {
  static std::atomic<uint32_t> count{0};
  const uint32_t n = ++count;
  if (n <= 20) {
    REXLOG_WARN("ASSET(TU2): skipped package with unreadable {} {:08X} (lr {:08X}, {} so far)",
                what, address, lr, n);
  }
#if defined(__ANDROID__)
  if (n == 1u) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "ASSET(TU2): first skipped %s addr=0x%08X lr=0x%08X",
                  what ? what : "?", address, lr);
    dantes::WriteBootDiagnosticLine(buf);
  }
#endif
}

constexpr uint32_t kAnimLayerAnimation = 20;
constexpr uint32_t kAnimLayerRoot = 96;
constexpr uint32_t kAnimNodeData = 4;
constexpr uint32_t kAnimNodeChildren = 12;
constexpr uint32_t kAnimNodeTypeCount = 37;
constexpr uint32_t kAnimBlendNodeType = 35;
constexpr uint32_t kAnimBlendDataSize = 28;
constexpr int kAnimMaxDepth = 64;
constexpr int kAnimMaxNodes = 4096;

bool WalkAnimNodeSafe(const uint8_t* base, uint32_t node, int depth, int& visited,
                      uint32_t& failed_node, bool& unreadable) noexcept {
  failed_node = node;
  if (depth > kAnimMaxDepth) return false;
  if (++visited > kAnimMaxNodes) return true;
  if (!GuestRangeReadable(node, kAnimNodeChildren)) {
    unreadable = true;
    return false;
  }
  const uint32_t type = *guest::Ptr(base, node);
  const uint32_t count = *guest::Ptr(base, node + 1u);
  if (type >= kAnimNodeTypeCount) return false;
  if (type == kAnimBlendNodeType) {
    const uint32_t data = guest::Load32(base, node + kAnimNodeData);
    if (!GuestRangeReadable(data, kAnimBlendDataSize)) {
      unreadable = true;
      return false;
    }
  }
  if (count && node > UINT32_MAX - kAnimNodeChildren) return false;
  if (count && !GuestRangeReadable(node + kAnimNodeChildren, count * 4u)) {
    unreadable = true;
    return false;
  }
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t child = guest::Load32(base, node + kAnimNodeChildren + i * 4u);
    if (!WalkAnimNodeSafe(base, child, depth + 1, visited, failed_node, unreadable)) {
      return false;
    }
    failed_node = node;
  }
  return true;
}

void CheckAnimLayerSafe(uint8_t* base, uint32_t layer, const char* where) noexcept {
  if (!GuestRangeReadable(layer, kAnimLayerRoot + 4u)) return;
  const uint32_t root = guest::Load32(base, layer + kAnimLayerRoot);
  if (!root) return;
  int visited = 0;
  uint32_t failed_node = root;
  bool unreadable = false;
  if (WalkAnimNodeSafe(base, root, 0, visited, failed_node, unreadable)) return;
  if (!GuestRangeReadable(layer + kAnimLayerRoot, 4u, true)) return;
  guest::Store32(base, layer + kAnimLayerRoot, 0);
  static std::atomic<int> warnings{0};
  if (warnings.fetch_add(1, std::memory_order_relaxed) < 32) {
    REXLOG_WARN("ANIM(TU2): layer {:08X} anim {:08X} root {:08X} detached: {} node {:08X} ({})",
                layer, guest::Load32(base, layer + kAnimLayerAnimation), root,
                unreadable ? "unreadable" : "invalid type in", failed_node, where);
  }
}

void PauseFenceSpin(bool waiting) noexcept {
  thread_local uint32_t streak = 0;
#if defined(__ANDROID__)
  thread_local std::chrono::steady_clock::time_point started;
#endif
  if (!waiting) {
    streak = 0;
    return;
  }
#if defined(__ANDROID__)
  if (streak++ == 0) started = std::chrono::steady_clock::now();
  if (std::chrono::steady_clock::now() - started < std::chrono::milliseconds(1)) {
    std::this_thread::yield();
    return;
  }
  std::this_thread::sleep_for(std::chrono::microseconds(200));
#else
  if (++streak < 32) {
    std::this_thread::yield();
    return;
  }
  std::this_thread::sleep_for(std::chrono::microseconds(250));
#endif
}

}  // namespace

// Audio stream corruption guards (upstream hells-gate-recomp audio_hooks.cpp)
REX_EXTERN(__imp__sub_824364F0);
REX_HOOK_RAW(sub_824364F0) {
  if (ctx.r3.u32 != 0) {
    __imp__sub_824364F0(ctx, base);
    return;
  }
  static std::atomic<uint32_t> count{0};
  const uint32_t n = ++count;
  if (n <= 20) {
    REXLOG_WARN("AUDIO(TU2): voice requested with no decoder (lr {:08X}), skipped ({})",
                uint32_t(ctx.lr), n);
  }
  ctx.r3.u64 = 0;
}

REX_EXTERN(__imp__sub_8243FF98);
REX_HOOK_RAW(sub_8243FF98) {
  if (ctx.r3.u32 != 0) {
    __imp__sub_8243FF98(ctx, base);
    return;
  }
  static std::atomic<uint32_t> count{0};
  const uint32_t n = ++count;
  if (n <= 20) {
    REXLOG_WARN("AUDIO(TU2): voice started with no sound entry (lr {:08X}), skipped ({})",
                uint32_t(ctx.lr), n);
  }
  ctx.r3.u64 = 0;
}

// Damaged audio stream block guard (upstream hells-gate-recomp v0.8.9-beta audio_hooks.cpp)
REX_EXTERN(__imp__sub_82460DB0);
REX_HOOK_RAW(sub_82460DB0) {
  const uint32_t channel = ctx.r3.u32;
  const uint32_t block = ctx.r6.u32;
  if (GuestRangeReadable(block, 8u)) {
    const uint32_t size = guest::Load32(base, block) >> 2;
    if (size >= 4u && GuestRangeReadable(block, size)) {
      __imp__sub_82460DB0(ctx, base);
      return;
    }
  }
  static std::atomic<uint32_t> count{0};
  const uint32_t n = ++count;
  if (n <= 20) {
    REXLOG_WARN("AUDIO(TU2): stream block {:08X} is damaged (channel {} of {:08X}), skipped ({})",
                block, ctx.r4.u32, ctx.r5.u32, n);
  }
#if defined(__ANDROID__)
  if (n == 1u) {
    char buf[160];
    std::snprintf(buf, sizeof(buf),
                  "AUDIO(TU2): skipped damaged stream block=0x%08X ch=%u owner=0x%08X",
                  block, ctx.r4.u32, ctx.r5.u32);
    dantes::WriteBootDiagnosticLine(buf);
  }
#endif
  if (GuestRangeReadable(channel, 24u, true)) {
    guest::Store32(base, channel + 4u, block);
    guest::Store32(base, channel + 8u, 0u);
    guest::Store32(base, channel + 20u, 0u);
  }
  ctx.r3.u64 = 0;
}

// Menu null-selection guard (upstream hells-gate-recomp v0.8.9-beta menu_hooks.cpp)
REX_EXTERN(__imp__sub_822FC898);
REX_HOOK_RAW(sub_822FC898) {
  if (ctx.r3.u32 != 0 && GuestRangeReadable(ctx.r3.u32 + 16u, 4u) &&
      guest::Load32(base, ctx.r3.u32 + 16u) != 0) {
    __imp__sub_822FC898(ctx, base);
    return;
  }
  static std::atomic<uint32_t> count{0};
  const uint32_t n = ++count;
  if (n <= 20) {
    REXLOG_WARN("MENU(TU2): no entry selected (lr {:08X}), default value used ({} so far)",
                uint32_t(ctx.lr), n);
  }
#if defined(__ANDROID__)
  if (n == 1u) {
    char buf[144];
    std::snprintf(buf, sizeof(buf), "MENU(TU2): guarded null entry selection lr=0x%08X",
                  uint32_t(ctx.lr));
    dantes::WriteBootDiagnosticLine(buf);
  }
#endif
  ctx.r3.u64 = 4;
}

// Asset lookup readability guard (upstream hells-gate-recomp asset_hooks.cpp)
REX_HOOK_RAW(sub_825BA100) {
  const uint32_t manager = ctx.r3.u32;
  const uint32_t key = ctx.r4.u32;
  const uint32_t lr = uint32_t(ctx.lr);
  ctx.r3.u64 = 0;
  if (!GuestRangeReadable(manager, 20u) || guest::Load16(base, manager + 18u) == 0) return;

  // Brent cycle detection without a second guest-memory traversal or a heap
  // allocation. A broken list in a repacked resource must not hang the guest.
  uint32_t checkpoint = 0, span = 1, distance = 0;
  for (uint32_t node = guest::Load32(base, manager + 8u); node;) {
    if (node == checkpoint || span > 65536u) {
      LogAssetSkipped("cyclic or oversized list", node, lr);
      return;
    }
    if (++distance == span) {
      checkpoint = node;
      span *= 2;
      distance = 0;
    }
    if (!GuestRangeReadable(node, 16u)) {
      LogAssetSkipped("list node", node, lr);
      return;
    }
    const uint32_t package = guest::Load32(base, node + 12u);
    if (package) {
      if (!GuestRangeReadable(package, 52u)) {
        LogAssetSkipped("package", package, lr);
      } else {
        const uint32_t count = guest::Load32(base, package + 48u);
        uint32_t entry = guest::Load32(base, package + 40u);
        if (count && (count > 0x100000u || !GuestRangeReadable(entry, count * 24u))) {
          LogAssetSkipped("entry table", entry, lr);
        } else {
          for (uint32_t i = 0; i < count; ++i, entry += 24u) {
            if (guest::Load32(base, entry + 20u) != key) continue;
            const uint32_t index = guest::Load32(base, entry + 4u);
            const uint64_t location = uint64_t(package) + (uint64_t(index) + 20u) * 4u;
            if (location > UINT32_MAX || !GuestRangeReadable(uint32_t(location), 4u)) {
              LogAssetSkipped("invalid slot", package, lr);
              break;
            }
            if (!GuestRangeReadable(ctx.r7.u32, 4u, true) ||
                !GuestRangeReadable(ctx.r6.u32, 4u, true) ||
                !GuestRangeReadable(ctx.r5.u32, 1u, true)) {
              LogAssetSkipped("invalid result destination", node, lr);
              return;
            }
            const uint32_t slot = uint32_t(location);
            guest::Store32(base, ctx.r7.u32, node);
            guest::Store32(base, ctx.r6.u32, index);
            guest::Store8(base, ctx.r5.u32, uint8_t(guest::Load32(base, package + 4u)));
            const uint32_t result = guest::Load32(base, slot);
            ctx.r3.u64 = result;
            if (result) return;
            break;
          }
        }
      }
    }
    node = guest::Load32(base, node + 4u);
  }
}

// Movie torn-down vtable guard (upstream hells-gate-recomp movie_hooks.cpp)
REX_EXTERN(__imp__sub_82836AD0);
REX_HOOK_RAW(sub_82836AD0) {
  if (!ctx.r3.u32 || ctx.r3.u32 > UINT32_MAX - 68u ||
      !GuestRangeReadable(ctx.r3.u32 + 68u, 4u)) return;
  const uint32_t object = guest::Load32(base, ctx.r3.u32 + 68u);
  if (object == 0 || (GuestRangeReadable(object, 4u) && guest::Load32(base, object) != 0)) {
    __imp__sub_82836AD0(ctx, base);
    return;
  }
  static std::atomic<uint32_t> count{0};
  const uint32_t n = ++count;
  if (n <= 20) {
    REXLOG_WARN("MOVIE(TU2): call on torn-down object {:08X} (owner {:08X}, lr {:08X}) skipped ({})",
                object, ctx.r3.u32, uint32_t(ctx.lr), n);
  }
}

// Animation blend-graph readability guards (upstream hells-gate-recomp animation_hooks.cpp)
REX_EXTERN(__imp__sub_824EF168);
REX_HOOK_RAW(sub_824EF168) {
  CheckAnimLayerSafe(base, ctx.r3.u32, "layer update");
  __imp__sub_824EF168(ctx, base);
}

REX_EXTERN(__imp__sub_824EEC78);
REX_HOOK_RAW(sub_824EEC78) {
  CheckAnimLayerSafe(base, ctx.r3.u32, "set animation");
  __imp__sub_824EEC78(ctx, base);
}

// TU2 0xD70000. Verified by regenerating the missing 0x8282E978 entry in
// isolation. E980 subtracts 8 from r3 and E978 adds 8 back, then tail-calls
// 8282D2E8. The adjustments cancel modulo 2^64. Preserve r3 and LR exactly.
REX_EXTERN(sub_8282D2E8);
REX_HOOK_RAW(sub_8282E980) {
  sub_8282D2E8(ctx, base);
}

// TU2 0xD70000 missing function handlers & safe live-PPC thunk recovery.
// Replaces the broken r3 sub_8295BDB8 replay (which was actually the atexit
// destructor installing the abstract ICoreAllocator _purecall vtable).
REX_EXTERN(sub_8281CB98);
REX_EXTERN(sub_822C3818);
REX_EXTERN(sub_826B89A0);
REX_EXTERN(sub_828773D0);

namespace {

inline bool DispatchTu2Registered(uint32_t addr, PPCContext& ctx, uint8_t* base) noexcept {
  auto* rt = rex::Runtime::instance();
  auto* disp = rt ? rt->function_dispatcher() : nullptr;
  if (!disp) return false;
  PPCFunc* fn = disp->GetFunction(addr);
  if (!fn) return false;
  ctx.ctr.u64 = addr;
  fn(ctx, base);
  return true;
}

void Tu2PhysicalAllocatorAlloc(PPCContext& ctx, uint8_t* base) {
  dantes::tu2::ExecutePhysicalAllocatorAlloc(
      ctx, base,
      [](uint32_t addr, uint32_t sz) noexcept { return GuestRangeReadable(addr, sz); },
      [](PPCContext& c, uint8_t* b) noexcept { sub_8281CB98(c, b); });
}

void Tu2NoopBlr(PPCContext& /*ctx*/, uint8_t* /*base*/) {}

template <int16_t kSlotOffset>
void Tu2OuterVtableForwardThunk(PPCContext& ctx, uint8_t* base) {
  const uint32_t outer_ptr = ctx.r3.u32 - 8u;
  if (!GuestRangeReadable(outer_ptr, 4u)) return;
  const uint32_t outer = guest::Load32(base, outer_ptr);
  if (!GuestRangeReadable(outer + 8u, 4u)) return;
  const uint32_t inner = guest::Load32(base, outer + 8u);
  if (!GuestRangeReadable(inner, 4u)) return;
  const uint32_t vtable = guest::Load32(base, inner);
  const uint32_t slot_addr =
      static_cast<uint32_t>(vtable + static_cast<uint32_t>(static_cast<int32_t>(kSlotOffset)));
  if (!GuestRangeReadable(slot_addr, 4u)) return;
  const uint32_t dest = guest::Load32(base, slot_addr);
  ctx.r3.u64 = inner;
  ctx.r11.u64 = dest;
  ctx.ctr.u64 = dest;
  if (!DispatchTu2Registered(dest, ctx, base)) {
    dantes::tu2::TryExecuteUnresolvedThunk(
        dest, ctx, base,
        [](uint32_t a, uint32_t s) noexcept { return GuestRangeReadable(a, s); },
        DispatchTu2Registered,
        [](PPCContext& c, uint8_t* b) noexcept { sub_8281CB98(c, b); });
  }
}

void LogUnknownTu2Target(uint32_t target, uint32_t lr, const uint8_t* base) noexcept {
  static std::mutex log_mu;
  static std::array<uint32_t, 16> seen{};
  static size_t seen_count = 0;
  std::lock_guard<std::mutex> lock(log_mu);
  for (size_t i = 0; i < seen_count; ++i) {
    if (seen[i] == target) return;
  }
  if (seen_count >= seen.size()) return;
  seen[seen_count++] = target;
  uint32_t w0 = 0, w1 = 0, w2 = 0, w3 = 0;
  if (base && GuestRangeReadable(target, 16u)) {
    w0 = guest::Load32(base, target + 0u);
    w1 = guest::Load32(base, target + 4u);
    w2 = guest::Load32(base, target + 8u);
    w3 = guest::Load32(base, target + 12u);
  }
  if (target == 0x822256A0u && base && GuestRangeReadable(target, 24u)) {
    char tail[104];
    std::snprintf(tail, sizeof(tail), "TU2 callback 822256A0 skipped tail=%08X %08X",
                  guest::Load32(base, target + 16u), guest::Load32(base, target + 20u));
    dantes::WriteBootDiagnosticLine(tail);
  }
  char buf[220];
  std::snprintf(buf, sizeof(buf),
                "TU2 unresolved #%zu: target=0x%08X lr=0x%08X ppc=%08X %08X %08X %08X",
                seen_count, target, lr, w0, w1, w2, w3);
  dantes::WriteBootDiagnosticLine(buf);
}

}  // namespace

namespace dantes {

bool TryExecuteTu2UnresolvedThunk(uint32_t target, PPCContext& ctx, uint8_t* base) noexcept;

static void Tu2LoadListener(PPCContext& ctx, uint8_t* base) {
  TryExecuteTu2UnresolvedThunk(tu2::kLoadListener, ctx, base);
}

void RegisterTu2MissingFunctions(rex::runtime::FunctionDispatcher* dispatcher,
                                 uint8_t* base) noexcept {
  if (!dispatcher || !base) return;
  auto readable = [](uint32_t addr, uint32_t sz) noexcept {
    return GuestRangeReadable(addr, sz);
  };

  int registered = 0;
  // A direct dispatcher lookup does not pass through the indirect-call
  // fallback. Keep this TU2 listener available across successive loads.
  uint32_t tail = 0;
  if (!dispatcher->GetFunction(tu2::kLoadListener) &&
      tu2::LoadListenerTail(base, GuestRangeReadable, tail) &&
      dispatcher->GetFunction(tail) &&
      dispatcher->SetFunction(tu2::kLoadListener, &Tu2LoadListener)) {
    ++registered;
    WriteBootDiagnosticLine("TU2 load listener registered");
  }
  if (!dispatcher->GetFunction(tu2::kTu2SubobjectFn) &&
      tu2::MatchesSubobjectGetter(base, readable) &&
      dispatcher->SetFunction(tu2::kTu2SubobjectFn, &tu2::GetTu2Subobject)) {
    ++registered;
    WriteBootDiagnosticLine("TU2 missing fn registered: 0x8270A800 -> member +136");
  }
  if (!dispatcher->GetFunction(dantes::tu2::kTu2PhysicalAllocFn) &&
      dantes::tu2::MatchesPhysicalAllocatorAlloc(base, dantes::tu2::kTu2PhysicalAllocFn,
                                                 readable)) {
    if (dispatcher->SetFunction(dantes::tu2::kTu2PhysicalAllocFn, &Tu2PhysicalAllocatorAlloc)) {
      ++registered;
      WriteBootDiagnosticLine(
          "TU2 missing fn registered: 0x82531488 -> Tu2PhysicalAllocatorAlloc");
    }
  }

  if (!dispatcher->GetFunction(dantes::tu2::kTu2PhysicalAllocBlr) &&
      readable(dantes::tu2::kTu2PhysicalAllocBlr, 4u) &&
      guest::Load32(base, dantes::tu2::kTu2PhysicalAllocBlr) == 0x4E800020u) {
    if (dispatcher->SetFunction(dantes::tu2::kTu2PhysicalAllocBlr, &Tu2NoopBlr)) {
      ++registered;
    }
  }

  static constexpr PPCFunc* kForwardHandlers[4] = {
      &Tu2OuterVtableForwardThunk<28>,
      &Tu2OuterVtableForwardThunk<32>,
      &Tu2OuterVtableForwardThunk<80>,
      &Tu2OuterVtableForwardThunk<84>,
  };
  for (size_t i = 0; i < 4; ++i) {
    const uint32_t addr = dantes::tu2::kTu2ForwardThunkAddrs[i];
    int16_t d0 = 0, d1 = 0, d2 = 0;
    if (!dispatcher->GetFunction(addr) &&
        dantes::tu2::MatchesOuterVtableForwardThunk(base, addr, readable, d0, d1, d2) &&
        d0 == -8 && d1 == 8 && d2 == dantes::tu2::kTu2ForwardThunkOffsets[i]) {
      if (dispatcher->SetFunction(addr, kForwardHandlers[i])) {
        ++registered;
      }
    }
  }

  uint32_t vtable = 0, slot0 = 0;
  if (readable(dantes::tu2::kTu2PhysicalAllocSingleton, 4u)) {
    vtable = guest::Load32(base, dantes::tu2::kTu2PhysicalAllocSingleton);
    if (vtable && readable(vtable, 4u)) {
      slot0 = guest::Load32(base, vtable);
      if (slot0 && !dispatcher->GetFunction(slot0) &&
          dantes::tu2::MatchesPhysicalAllocatorAlloc(base, slot0, readable)) {
        if (dispatcher->SetFunction(slot0, &Tu2PhysicalAllocatorAlloc)) {
          ++registered;
        }
      }
    }
  }

  char buf[200];
  std::snprintf(buf, sizeof(buf),
                "TU2 missing fns: registered=%d preboot_obj_vt=0x%08X slot0=0x%08X",
                registered, vtable, slot0);
  WriteBootDiagnosticLine(buf);
}

bool TryExecuteTu2UnresolvedThunk(uint32_t target, PPCContext& ctx, uint8_t* base) noexcept {
  if (tu2::TryLoadCallback(target, ctx, base, GuestRangeReadable, DispatchTu2Registered,
                           sub_826B89A0, sub_822C3818)) {
    if (target == tu2::kLoadListener) {
      static std::atomic<unsigned> calls{0};
      const unsigned call = calls.fetch_add(1, std::memory_order_relaxed) + 1u;
      if (call <= 8u) {
        char line[96];
        std::snprintf(line, sizeof(line), "TU2 callback 822256A0 dispatched #%u", call);
        WriteBootDiagnosticLine(line);
      }
    }
    return true;
  }
  if (tu2::TryStartupInitializer(target, ctx, base, GuestRangeReadable,
                                  sub_826B89A0, sub_828773D0)) {
    if (target == 0x82948C10u)
      WriteBootDiagnosticLine("TU2 startup: reached final descriptor initializer");
    return true;
  }
  auto readable = [](uint32_t addr, uint32_t sz) noexcept {
    return GuestRangeReadable(addr, sz);
  };
  const auto kind = dantes::tu2::TryExecuteUnresolvedThunk(
      target, ctx, base, readable, DispatchTu2Registered,
      [](PPCContext& c, uint8_t* b) noexcept { sub_8281CB98(c, b); });
  if (kind == dantes::tu2::ThunkMatchKind::kPhysicalAllocatorAlloc) {
    if (auto* rt = rex::Runtime::instance(); rt && rt->function_dispatcher()) {
      rt->function_dispatcher()->SetFunction(target, &Tu2PhysicalAllocatorAlloc);
    }
    return true;
  }
  if (kind != dantes::tu2::ThunkMatchKind::kNone) {
    return true;
  }
  LogUnknownTu2Target(target, static_cast<uint32_t>(ctx.lr), base);
  return false;
}

}  // namespace dantes

// First-call diagnostic and defensive slot verification for TU2 allocator wrapper.
// Never replays sub_8295BDB8 (which is an atexit destructor installing _purecall).
REX_EXTERN(__imp__sub_82412530);
REX_HOOK_RAW(sub_82412530) {
  static std::atomic<bool> verified{false};
  if (!verified.load(std::memory_order_acquire)) {
    static std::mutex check_mu;
    std::lock_guard<std::mutex> lock(check_mu);
    if (!verified.load(std::memory_order_relaxed)) {
      auto readable = [](uint32_t addr, uint32_t sz) noexcept {
        return GuestRangeReadable(addr, sz);
      };
      uint32_t vtable = 0, slot0 = 0;
      bool slot_reg = false;
      if (readable(dantes::tu2::kTu2PhysicalAllocSingleton, 4u)) {
        vtable = guest::Load32(base, dantes::tu2::kTu2PhysicalAllocSingleton);
        if (vtable && readable(vtable, 4u)) {
          slot0 = guest::Load32(base, vtable);
          auto* rt = rex::Runtime::instance();
          auto* disp = rt ? rt->function_dispatcher() : nullptr;
          if (disp && slot0) {
            if (!disp->GetFunction(slot0) &&
                dantes::tu2::MatchesPhysicalAllocatorAlloc(base, slot0, readable)) {
              disp->SetFunction(slot0, &Tu2PhysicalAllocatorAlloc);
            }
            slot_reg = (disp->GetFunction(slot0) != nullptr);
          }
        }
      }
      char buf[180];
      std::snprintf(buf, sizeof(buf),
                    "TU2 alloc first call: vtable=0x%08X slot0=0x%08X registered=%d",
                    vtable, slot0, slot_reg ? 1 : 0);
      dantes::WriteBootDiagnosticLine(buf);
      verified.store(true, std::memory_order_release);
    }
  }
  __imp__sub_82412530(ctx, base);
}

// GPU fence polling spin helper (TU2 0x827D5650)
REX_EXTERN(__imp__sub_827D5650);
REX_HOOK_RAW(sub_827D5650) {
  __imp__sub_827D5650(ctx, base);
  PauseFenceSpin(ctx.r3.u32 != 0);
}

// Aligned bulk copy fast path (TU2 0x82820E50)
REX_EXTERN(__imp__sub_82820E50);
REX_HOOK_RAW(sub_82820E50) {
  const uint32_t dst = ctx.r3.u32;
  const uint32_t src = ctx.r4.u32;
  const uint32_t size = ctx.r5.u32;
  if (!size || (size & 127u) || (dst & 127u) || (src & 15u) ||
      !InOneRegion(dst, size) || !InOneRegion(src, size)) {
    __imp__sub_82820E50(ctx, base);
    return;
  }
  std::memmove(guest::Ptr(base, dst), guest::Ptr(base, src), size);
  ctx.r3.u64 = dst + size;
  ctx.r4.u64 = src + size;
  ctx.r5.u64 = 0;
  ctx.r6.u64 = 16;
  ctx.r7.u64 = 32;
  ctx.r8.u64 = 48;
  ctx.r9.u64 = 64;
  ctx.r10.u64 = 80;
  ctx.r11.u64 = 96;
  ctx.r12.u64 = 112;
}

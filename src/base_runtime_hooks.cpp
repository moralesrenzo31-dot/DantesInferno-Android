// Runtime stability parity & unresolved-thunk recovery hooks for Base 1.0 (TU0, 0xBA0000).
// Mirrors the verified upstream hells-gate-recomp crash guards already active in
// src/tu2_runtime_hooks.cpp (TU2), matched 1:1 against generated/default:
//   - sub_823756A8 (TU2 0x824364F0): Audio voice with no decoder null-guard
//   - sub_8241D428 (TU2 0x825BA100): Asset lookup readability + Brent cycle guard
//   - sub_826BF1D8 (TU2 0x82836AD0): Movie torn-down object vtable guard (post-cutscene crash)
//   - sub_824D6F68 (TU2 0x824EEC78) & sub_824D7458 (TU2 0x824EF168):
//       Animation blend-graph readability guard (boss-start / cutscene crash)
//   - dantes::TryExecuteBaseUnresolvedThunk:
//       Safe live-PPC thunk execution + boot-log diagnostics for Base 1.0 indirect misses
//
// Compiled ONLY into libdantes_inferno.so (Base 1.0). Never touches TU2.

#include "base_missing_thunks.h"
#include "dantes_iso_installer.h"
#include "guest_memory.h"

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
#include <cstdint>
#include <cstdio>
#include <mutex>

namespace {

inline bool GuestRangeReadable(uint32_t address, uint32_t size, bool write = false) noexcept {
  if (!address || !size || size - 1u > UINT32_MAX - address) return false;
  auto* mem = rex::system::kernel_memory();
  if (!mem) return false;
  auto* heap = mem->LookupHeap(address);
  if (!heap) return false;
  auto access = heap->QueryRangeAccess(address, address + size - 1u);
  if (write) {
    return access == rex::memory::PageAccess::kReadWrite ||
           access == rex::memory::PageAccess::kExecuteReadWrite;
  }
  return (static_cast<uint32_t>(access) &
          static_cast<uint32_t>(rex::memory::PageAccess::kReadOnly)) != 0;
}

void LogBaseAssetSkipped(const char* what, uint32_t address, uint32_t lr) {
  static std::atomic<uint32_t> count{0};
  const uint32_t n = ++count;
  if (n <= 20) {
    REXLOG_WARN("ASSET(BASE): skipped package with unreadable {} {:08X} (lr {:08X}, {} so far)",
                what, address, lr, n);
  }
#if defined(__ANDROID__)
  if (n == 1u) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "ASSET(BASE): first skipped %s addr=0x%08X lr=0x%08X",
                  what ? what : "?", address, lr);
    dantes::WriteBootDiagnosticLine(buf);
  }
#endif
}

// Verified 1:1 against generated/default sub_824D6F68, sub_824D7458, sub_824D6A00.
constexpr uint32_t kAnimLayerAnimation = 20;
constexpr uint32_t kAnimLayerRoot = 96;
constexpr uint32_t kAnimNodeData = 4;
constexpr uint32_t kAnimNodeChildren = 12;
constexpr uint32_t kAnimNodeTypeCount = 37;
constexpr uint32_t kAnimBlendNodeType = 35;
constexpr uint32_t kAnimBlendDataSize = 28;
constexpr int kAnimMaxDepth = 64;
constexpr int kAnimMaxNodes = 4096;

bool WalkBaseAnimNodeSafe(const uint8_t* base, uint32_t node, int depth, int& visited,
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
    if (!WalkBaseAnimNodeSafe(base, child, depth + 1, visited, failed_node, unreadable)) {
      return false;
    }
    failed_node = node;
  }
  return true;
}

void CheckBaseAnimLayerSafe(uint8_t* base, uint32_t layer, const char* where) noexcept {
  if (!GuestRangeReadable(layer, kAnimLayerRoot + 4u)) return;
  const uint32_t root = guest::Load32(base, layer + kAnimLayerRoot);
  if (!root) return;
  int visited = 0;
  uint32_t failed_node = root;
  bool unreadable = false;
  if (WalkBaseAnimNodeSafe(base, root, 0, visited, failed_node, unreadable)) return;
  if (!GuestRangeReadable(layer + kAnimLayerRoot, 4u, true)) return;
  guest::Store32(base, layer + kAnimLayerRoot, 0);
  static std::atomic<int> warnings{0};
  const int n = warnings.fetch_add(1, std::memory_order_relaxed);
  if (n < 32) {
    REXLOG_WARN("ANIM(BASE): layer {:08X} anim {:08X} root {:08X} detached: {} node {:08X} ({})",
                layer, guest::Load32(base, layer + kAnimLayerAnimation), root,
                unreadable ? "unreadable" : "invalid type in", failed_node, where);
  }
#if defined(__ANDROID__)
  if (n == 0) {
    char buf[180];
    std::snprintf(buf, sizeof(buf),
                  "ANIM(BASE): detached bad layer=0x%08X root=0x%08X node=0x%08X (%s)",
                  layer, root, failed_node, where ? where : "?");
    dantes::WriteBootDiagnosticLine(buf);
  }
#endif
}

inline bool DispatchBaseRegistered(uint32_t addr, PPCContext& ctx, uint8_t* base) noexcept {
  auto* rt = rex::Runtime::instance();
  auto* disp = rt ? rt->function_dispatcher() : nullptr;
  if (!disp) return false;
  PPCFunc* fn = disp->GetFunction(addr);
  if (!fn) return false;
  ctx.ctr.u64 = addr;
  fn(ctx, base);
  return true;
}

void LogRecoveredBaseThunk(uint32_t target, dantes::base_thunks::ThunkMatchKind kind) noexcept {
#if defined(__ANDROID__)
  static std::mutex log_mu;
  static std::array<uint32_t, 8> seen{};
  static size_t seen_count = 0;
  std::lock_guard<std::mutex> lock(log_mu);
  for (size_t i = 0; i < seen_count; ++i) {
    if (seen[i] == target) return;
  }
  if (seen_count >= seen.size()) return;
  seen[seen_count++] = target;
  char buf[144];
  std::snprintf(buf, sizeof(buf), "BASE thunk recovered #%zu: target=0x%08X kind=%u",
                seen_count, target, static_cast<unsigned>(kind));
  dantes::WriteBootDiagnosticLine(buf);
#else
  (void)target;
  (void)kind;
#endif
}

void LogUnknownBaseTarget(uint32_t target, uint32_t lr, const uint8_t* base) noexcept {
#if defined(__ANDROID__)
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
  char buf[220];
  std::snprintf(buf, sizeof(buf),
                "BASE unresolved #%zu: target=0x%08X lr=0x%08X ppc=%08X %08X %08X %08X",
                seen_count, target, lr, w0, w1, w2, w3);
  dantes::WriteBootDiagnosticLine(buf);
#else
  (void)target;
  (void)lr;
  (void)base;
#endif
}

}  // namespace

// Audio voice requested with no decoder (Base 1.0 twin of TU2 0x824364F0)
REX_EXTERN(__imp__sub_823756A8);
REX_HOOK_RAW(sub_823756A8) {
  if (ctx.r3.u32 != 0) {
    __imp__sub_823756A8(ctx, base);
    return;
  }
  static std::atomic<uint32_t> count{0};
  const uint32_t n = ++count;
  if (n <= 20) {
    REXLOG_WARN("AUDIO(BASE): voice requested with no decoder (lr {:08X}), skipped ({})",
                uint32_t(ctx.lr), n);
  }
  ctx.r3.u64 = 0;
}

// Damaged audio stream block guard (Base 1.0 twin of TU2 0x82460DB0, upstream v0.8.9-beta)
REX_EXTERN(__imp__sub_8239F950);
REX_HOOK_RAW(sub_8239F950) {
  const uint32_t channel = ctx.r3.u32;
  const uint32_t block = ctx.r6.u32;
  if (GuestRangeReadable(block, 8u)) {
    const uint32_t size = guest::Load32(base, block) >> 2;
    if (size >= 4u && GuestRangeReadable(block, size)) {
      __imp__sub_8239F950(ctx, base);
      return;
    }
  }
  static std::atomic<uint32_t> count{0};
  const uint32_t n = ++count;
  if (n <= 20) {
    REXLOG_WARN("AUDIO(BASE): stream block {:08X} is damaged (channel {} of {:08X}), skipped ({})",
                block, ctx.r4.u32, ctx.r5.u32, n);
  }
#if defined(__ANDROID__)
  if (n == 1u) {
    char buf[160];
    std::snprintf(buf, sizeof(buf),
                  "AUDIO(BASE): skipped damaged stream block=0x%08X ch=%u owner=0x%08X",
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

// Asset lookup readability + Brent cycle guard (Base 1.0 twin of TU2 0x825BA100)
REX_HOOK_RAW(sub_8241D428) {
  const uint32_t manager = ctx.r3.u32;
  const uint32_t key = ctx.r4.u32;
  const uint32_t lr = uint32_t(ctx.lr);
  ctx.r3.u64 = 0;
  if (!GuestRangeReadable(manager, 20u) || guest::Load16(base, manager + 18u) == 0) return;

  uint32_t checkpoint = 0, span = 1, distance = 0;
  for (uint32_t node = guest::Load32(base, manager + 8u); node;) {
    if (node == checkpoint || span > 65536u) {
      LogBaseAssetSkipped("cyclic or oversized list", node, lr);
      return;
    }
    if (++distance == span) {
      checkpoint = node;
      span *= 2;
      distance = 0;
    }
    if (!GuestRangeReadable(node, 16u)) {
      LogBaseAssetSkipped("list node", node, lr);
      return;
    }
    const uint32_t package = guest::Load32(base, node + 12u);
    if (package) {
      if (!GuestRangeReadable(package, 52u)) {
        LogBaseAssetSkipped("package", package, lr);
      } else {
        const uint32_t count = guest::Load32(base, package + 48u);
        uint32_t entry = guest::Load32(base, package + 40u);
        if (count && (count > 0x100000u || !GuestRangeReadable(entry, count * 24u))) {
          LogBaseAssetSkipped("entry table", entry, lr);
        } else {
          for (uint32_t i = 0; i < count; ++i, entry += 24u) {
            if (guest::Load32(base, entry + 20u) != key) continue;
            const uint32_t index = guest::Load32(base, entry + 4u);
            const uint64_t location = uint64_t(package) + (uint64_t(index) + 20u) * 4u;
            if (location > UINT32_MAX || !GuestRangeReadable(uint32_t(location), 4u)) {
              LogBaseAssetSkipped("invalid slot", package, lr);
              break;
            }
            if (!GuestRangeReadable(ctx.r7.u32, 4u, true) ||
                !GuestRangeReadable(ctx.r6.u32, 4u, true) ||
                !GuestRangeReadable(ctx.r5.u32, 1u, true)) {
              LogBaseAssetSkipped("invalid result destination", node, lr);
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

// Movie torn-down object vtable guard (Base 1.0 twin of TU2 0x82836AD0)
REX_EXTERN(__imp__sub_826BF1D8);
REX_HOOK_RAW(sub_826BF1D8) {
  if (!ctx.r3.u32 || ctx.r3.u32 > UINT32_MAX - 68u ||
      !GuestRangeReadable(ctx.r3.u32 + 68u, 4u)) {
    return;
  }
  const uint32_t object = guest::Load32(base, ctx.r3.u32 + 68u);
  if (object == 0 || (GuestRangeReadable(object, 4u) && guest::Load32(base, object) != 0)) {
    __imp__sub_826BF1D8(ctx, base);
    return;
  }
  static std::atomic<uint32_t> count{0};
  const uint32_t n = ++count;
  if (n <= 20) {
    REXLOG_WARN("MOVIE(BASE): call on torn-down object {:08X} (owner {:08X}, lr {:08X}) skipped ({})",
                object, ctx.r3.u32, uint32_t(ctx.lr), n);
  }
#if defined(__ANDROID__)
  if (n == 1u) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "MOVIE(BASE): skipped torn-down object=0x%08X owner=0x%08X lr=0x%08X",
                  object, ctx.r3.u32, uint32_t(ctx.lr));
    dantes::WriteBootDiagnosticLine(buf);
  }
#endif
}

// Animation blend-graph readability guards (Base 1.0 twins of TU2 0x824EF168 / 0x824EEC78)
REX_EXTERN(__imp__sub_824D7458);
REX_HOOK_RAW(sub_824D7458) {
  CheckBaseAnimLayerSafe(base, ctx.r3.u32, "layer update");
  __imp__sub_824D7458(ctx, base);
}

REX_EXTERN(__imp__sub_824D6F68);
REX_HOOK_RAW(sub_824D6F68) {
  CheckBaseAnimLayerSafe(base, ctx.r3.u32, "set animation");
  __imp__sub_824D6F68(ctx, base);
}

namespace dantes {

bool TryExecuteBaseUnresolvedThunk(uint32_t target, PPCContext& ctx, uint8_t* base) noexcept {
  auto readable = [](uint32_t addr, uint32_t sz) noexcept {
    return GuestRangeReadable(addr, sz);
  };
  const auto kind = dantes::base_thunks::TryExecuteUnresolvedThunk(
      target, ctx, base, readable, DispatchBaseRegistered);
  if (kind != dantes::base_thunks::ThunkMatchKind::kNone) {
    LogRecoveredBaseThunk(target, kind);
    return true;
  }
  LogUnknownBaseTarget(target, static_cast<uint32_t>(ctx.lr), base);
  return false;
}

}  // namespace dantes

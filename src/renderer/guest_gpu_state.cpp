#include "guest_gpu_state.h"

#include <rex/ppc/context.h>

#include <cstring>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace renderer {

using namespace guest;

namespace {

// Per vec4 (0-511): buffer address loaded by 0x8291D778, 0 = shadow.
std::array<uint32_t, 512> g_constant_source{};
std::array<uint64_t, 8> g_source_mask{};

// Literal constants written to the GPU by earlier program flushes. D3D loads
// them without updating its shadow, so they stay in the GPU registers (and
// later shaders may read them) until a dirty-group flush or buffer load
// overwrites that vec4.
struct StaleLiteral {
  bool valid = false;
  uint32_t value[4] = {};
};
std::array<StaleLiteral, 512> g_stale_literals{};
std::array<uint64_t, 8> g_stale_mask{};

inline void CopySwap32(uint32_t* __restrict dst, const uint8_t* __restrict src, uint32_t count) {
  uint32_t i = 0;
#if defined(__aarch64__)
  for (; i + 4 <= count; i += 4) {
    uint8x16_t v = vld1q_u8(src + i * 4);
    v = vrev32q_u8(v);
    vst1q_u8(reinterpret_cast<uint8_t*>(dst + i), v);
  }
#endif
  for (; i < count; ++i) {
    uint32_t v;
    std::memcpy(&v, src + i * 4, 4);
    dst[i] = __builtin_bswap32(v);
  }
}

// Literal constants loaded by the program flush (0x827EA218): records
// {u16 vec4, u16 dwords, u32 offset} at blk + [blk+20] + 20, data at base + offset.
template <bool Direct>
uint32_t ApplyShaderLiterals(const uint8_t* base, uint32_t blk, uint32_t ucode_base,
                             uint32_t* state) {
  if (!IsPlausibleAddress(blk) || !IsPlausibleAddress(ucode_base)) return 0;
  uint32_t table_offset = Load32(base, blk + 20);
  if (!table_offset) return 0;
  uint32_t table = blk + table_offset;
  uint32_t rec = table + 20;
  uint32_t end = rec + Load32(base, table + 16);
  uint32_t applied = 0;
  for (uint32_t n = 0; rec < end && n < 256; ++n) {
    uint32_t vec4_index = Load16(base, rec);
    uint32_t dword_count = Load16(base, rec + 2);
    if (!dword_count || dword_count > 1024) break;
    uint32_t data = ucode_base + Load32(base, rec + 4);
    rec += 8;
    if (!IsPlausibleAddress(data)) break;
    for (uint32_t d = 0; d < dword_count; ++d) {
      uint32_t value = Load32(base, data + d * 4);
      uint32_t vec4 = vec4_index + d / 4;
      if (vec4 < 512) {
        g_stale_literals[vec4].valid = true;
        g_stale_literals[vec4].value[d & 3] = value;
        g_stale_mask[vec4 >> 6] |= uint64_t(1) << (vec4 & 63);
      }
      int index = FloatConstantIndex(vec4_index * 4 + d);
      if (index < 0) continue;
      state[Direct ? (0x4000u + vec4_index * 4 + d) : uint32_t(index)] = value;
      ++applied;
    }
  }
  return applied;
}

}  // namespace

void TrackDrawFlush(uint32_t device, const uint8_t* base) {
  for (uint32_t type = 0; type < 2; ++type) {
    uint32_t mask_addr = device + type * 8;
    uint64_t dirty = (uint64_t(Load32(base, mask_addr)) << 32) | Load32(base, mask_addr + 4);
    if (!dirty) continue;
    while (dirty) {
      const uint32_t bit = uint32_t(__builtin_ctzll(dirty));
      dirty &= dirty - 1;
      const uint32_t group = 63 - bit;
      const uint32_t base_v4 = type * 256 + group * 4;
      const uint64_t clear_bits = uint64_t(0xF) << (base_v4 & 63);
      g_source_mask[base_v4 >> 6] &= ~clear_bits;
      g_stale_mask[base_v4 >> 6] &= ~clear_bits;
      for (uint32_t i = 0; i < 4; ++i) {
        g_constant_source[base_v4 + i] = 0;
        g_stale_literals[base_v4 + i].valid = false;
      }
    }
  }
}

void TrackConstantBufferLoad(const PPCContext& ctx, const uint8_t* base) {
  uint32_t start = (ctx.r4.u32 << 8) + ctx.r5.u32;
  uint32_t count = ctx.r6.u32;
  uint32_t buffer = ctx.r7.u32;
  if (!IsPlausibleAddress(buffer)) return;
  uint32_t source = Load32(base, buffer + 0x18) + ctx.r8.u32 * 16;
  for (uint32_t i = 0; i < count && start + i < 512; ++i) {
    const uint32_t idx = start + i;
    const uint32_t addr = source + i * 16;
    g_constant_source[idx] = addr;
    g_stale_literals[idx].valid = false;
    const uint64_t bit = uint64_t(1) << (idx & 63);
    g_stale_mask[idx >> 6] &= ~bit;
    if (addr) {
      g_source_mask[idx >> 6] |= bit;
    } else {
      g_source_mask[idx >> 6] &= ~bit;
    }
  }
}

template <bool Direct>
static DrawStateStats CaptureImpl(uint32_t device, const uint8_t* base, uint32_t* out) {
  constexpr uint32_t float_base = Direct ? 0x4000u : kFloatConstantIndex;
  DrawStateStats stats;
  uint32_t index = 0;
  for (const auto& range : kShadowRanges) {
    CopySwap32(&out[Direct ? range.reg : index], Ptr(base, device + range.offset), range.count);
    index += range.count;
  }
  for (uint32_t w = 0; w < 8; ++w) {
    uint64_t mask = g_stale_mask[w];
    while (mask) {
      const uint32_t b = uint32_t(__builtin_ctzll(mask));
      mask &= mask - 1;
      const uint32_t vec4 = (w << 6) | b;
      std::memcpy(&out[float_base + vec4 * 4], g_stale_literals[vec4].value, 16);
    }
  }
  for (uint32_t w = 0; w < 8; ++w) {
    uint64_t mask = g_source_mask[w];
    while (mask) {
      const uint32_t b = uint32_t(__builtin_ctzll(mask));
      mask &= mask - 1;
      const uint32_t vec4 = (w << 6) | b;
      const uint32_t source = g_constant_source[vec4];
      CopySwap32(&out[float_base + vec4 * 4], Ptr(base, source), 4);
      stats.buffer_constant_dwords += 4;
    }
  }
  uint32_t vs = Load32(base, device + kDevVertexShader);
  uint32_t ps = Load32(base, device + kDevPixelShader);
  if (IsPlausibleAddress(vs)) {
    stats.literal_dwords += ApplyShaderLiterals<Direct>(base, vs + 872, Load32(base, vs + 0x20), out);
  }
  if (IsPlausibleAddress(ps)) {
    stats.literal_dwords += ApplyShaderLiterals<Direct>(base, ps + 40, Load32(base, ps + 0x18), out);
  }
  return stats;
}

DrawStateStats CaptureDrawState(uint32_t device, const uint8_t* base, GuestRegisters& out) {
  return CaptureImpl<false>(device, base, out.data());
}

void CaptureDrawRegisters(uint32_t device, const uint8_t* base, uint32_t* values) {
  CaptureImpl<true>(device, base, values);
}

}  // namespace renderer

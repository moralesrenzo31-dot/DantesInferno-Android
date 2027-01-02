#include "draw_renderer.h"
#include "../menu_transition.h"
#if defined(__ANDROID__)
#include "menu_video.h"
#include "../android_vertical_aspect.h"
#endif

#include "guest_gpu_state.h"
#include "guest_memory.h"
#include "pipeline_storage.h"
#include "render_stats.h"
#include "renderer.h"
#include "texture_cache.h"

#include "Common/interface/RefCntAutoPtr.hpp"
#include "Graphics/GraphicsEngine/interface/Buffer.h"
#include "Graphics/GraphicsEngine/interface/BufferView.h"
#include "Graphics/GraphicsEngine/interface/DeviceContext.h"
#include "Graphics/GraphicsEngine/interface/PipelineState.h"
#include "Graphics/GraphicsEngine/interface/PipelineStateCache.h"
#include "Graphics/GraphicsEngine/interface/RenderDevice.h"
#include "Graphics/GraphicsEngine/interface/Sampler.h"
#include "Graphics/GraphicsEngine/interface/ShaderResourceBinding.h"
#include "Graphics/GraphicsEngine/interface/Texture.h"
#include "Graphics/GraphicsEngine/interface/TextureView.h"
#include "Graphics/GraphicsTools/interface/MapHelper.hpp"

#include <rex/cvar.h>
#include <rex/graphics/pipeline/shader/spirv.h>
#include <rex/graphics/pipeline/shader/spirv_translator.h>
#include <rex/graphics/pipeline/texture/info.h>
#include <rex/graphics/pipeline/texture/util.h>
#include <rex/graphics/register_file.h>
#include <rex/graphics/registers.h>
#include <rex/graphics/util/draw.h>
#include <rex/graphics/xenos.h>
#include <rex/logging/macros.h>

// Must come AFTER <rex/...> so rex/ui/vulkan/api.h sets VK_ENABLE_BETA_EXTENSIONS before vulkan.h.
#include "ThirdParty/volk/volk.h"
#include "Graphics/GraphicsEngineVulkan/interface/RenderDeviceVk.h"

#include <fmt/format.h>
#include <xxhash.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#if defined(__ANDROID__)
#include <android/log.h>
#endif
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

REXCVAR_DEFINE_BOOL(dante_ui_16_9, true, "Graphics",
                    "renderer=dante: draw menus and the HUD in a centred 16:9 area on non-16:9 "
                    "screens instead of stretching them");

REXCVAR_DEFINE_BOOL(dante_compact_particles, false, "Graphics",
                    "540p: thin dense particle bursts only when reduced effects are enabled");
REXCVAR_DEFINE_BOOL(dante_low_end_effects, false, "Graphics",
                    "renderer=dante: reduce heavy translucent particle overdraw, clamp large "
                    "SW-decoded BC textures to mip 1 on Mali, and use full-rate bilinear mips");

namespace renderer {
namespace {

namespace dl = Diligent;
namespace rg = rex::graphics;
namespace reg = rex::graphics::reg;
namespace xenos = rex::graphics::xenos;
using Translator = rg::SpirvShaderTranslator;

constexpr uint32_t kIndexRingSize = 32u * 1024 * 1024;
constexpr uint32_t kDynamicVtxRingSize = 32u * 1024 * 1024;
constexpr uint32_t kDynamicVtxGuardBytes = 4096u;
constexpr uint32_t kDynamicVtxMaxSingle = 2u * 1024 * 1024;
constexpr uint32_t kDynamicVtxPromoteMax = 512u * 1024;
constexpr uint32_t kDynamicVtxReuseSafeSpan = kDynamicVtxRingSize - 4u * 1024 * 1024;
constexpr size_t kMaxMaterialSrbs = 4096;

// Matches upstream hells-gate-recomp FormatInfo::fixed table (info_formats.cpp):
// fixed-point integer texture formats whose unsigned normalized fetches round to
// 16 fractional bits on Xenos hardware filtering.
bool IsFixedPointTextureFormat(xenos::TextureFormat fmt) noexcept {
  switch (fmt) {
    case xenos::TextureFormat::k_8:
    case xenos::TextureFormat::k_1_5_5_5:
    case xenos::TextureFormat::k_5_6_5:
    case xenos::TextureFormat::k_6_5_5:
    case xenos::TextureFormat::k_8_8_8_8:
    case xenos::TextureFormat::k_2_10_10_10:
    case xenos::TextureFormat::k_8_A:
    case xenos::TextureFormat::k_8_B:
    case xenos::TextureFormat::k_8_8:
    case xenos::TextureFormat::k_16_16_EDRAM:
    case xenos::TextureFormat::k_8_8_8_8_A:
    case xenos::TextureFormat::k_4_4_4_4:
    case xenos::TextureFormat::k_10_11_11:
    case xenos::TextureFormat::k_11_11_10:
    case xenos::TextureFormat::k_16_16_16_16_EDRAM:
    case xenos::TextureFormat::k_16:
    case xenos::TextureFormat::k_16_16:
    case xenos::TextureFormat::k_16_16_16_16:
    case xenos::TextureFormat::k_8_INTERLACED:
    case xenos::TextureFormat::k_16_INTERLACED:
    case xenos::TextureFormat::k_8_8_8_8_AS_16_16_16_16:
    case xenos::TextureFormat::k_2_10_10_10_AS_16_16_16_16:
    case xenos::TextureFormat::k_10_11_11_AS_16_16_16_16:
    case xenos::TextureFormat::k_11_11_10_AS_16_16_16_16:
      return true;
    default:
      return false;
  }
}

// Single-pass read from cached guest RAM -> sequential write-only to mapped GPU index ring.
// CRITICAL on ARM64: NEVER read back from `out` (write-combining uncached device memory
// stalls ~100 cycles per 2-byte load!).
void ConvertIndices16(const uint8_t* __restrict src, uint32_t count, bool swap, bool reset_enabled,
                      uint16_t reset, uint16_t* __restrict out) {
  if (!swap && !reset_enabled) {
    std::memcpy(out, src, size_t(count) * 2);
    return;
  }
  const auto* __restrict s = reinterpret_cast<const uint16_t*>(src);
  uint32_t i = 0;
  if (swap && !reset_enabled) {
#if defined(__aarch64__)
    for (; i + 8 <= count; i += 8) {
      uint8x16_t v = vld1q_u8(reinterpret_cast<const uint8_t*>(s + i));
      v = vrev16q_u8(v);
      vst1q_u8(reinterpret_cast<uint8_t*>(out + i), v);
    }
#endif
    for (; i < count; ++i) {
      out[i] = __builtin_bswap16(s[i]);
    }
  } else if (!swap) {
#if defined(__aarch64__)
    const uint16x8_t vreset = vdupq_n_u16(reset);
    for (; i + 8 <= count; i += 8) {
      uint16x8_t v = vld1q_u16(s + i);
      uint16x8_t eq = vceqq_u16(v, vreset);
      vst1q_u16(out + i, vorrq_u16(v, eq));
    }
#endif
    for (; i < count; ++i) {
      uint16_t v = s[i];
      out[i] = (v == reset) ? uint16_t(0xFFFF) : v;
    }
  } else {
#if defined(__aarch64__)
    const uint16x8_t vreset = vdupq_n_u16(reset);
    for (; i + 8 <= count; i += 8) {
      uint8x16_t vb = vld1q_u8(reinterpret_cast<const uint8_t*>(s + i));
      uint16x8_t v = vreinterpretq_u16_u8(vrev16q_u8(vb));
      uint16x8_t eq = vceqq_u16(v, vreset);
      vst1q_u16(out + i, vorrq_u16(v, eq));
    }
#endif
    for (; i < count; ++i) {
      uint16_t v = __builtin_bswap16(s[i]);
      out[i] = (v == reset) ? uint16_t(0xFFFF) : v;
    }
  }
}

void ConvertIndices32(const uint8_t* __restrict src, uint32_t count, xenos::Endian endian,
                      bool reset_enabled, uint32_t reset, uint32_t* __restrict out) {
  if (endian == xenos::Endian::kNone && !reset_enabled) {
    std::memcpy(out, src, size_t(count) * 4);
    return;
  }
  const auto* __restrict s = reinterpret_cast<const uint32_t*>(src);
  auto swap_word = [endian](uint32_t v) -> uint32_t {
    switch (endian) {
      case xenos::Endian::k8in16:
        return ((v << 8) & 0xFF00FF00u) | ((v >> 8) & 0x00FF00FFu);
      case xenos::Endian::k8in32:
        return __builtin_bswap32(v);
      case xenos::Endian::k16in32:
        return (v >> 16) | (v << 16);
      default:
        return v;
    }
  };
  if (!reset_enabled) {
    for (uint32_t i = 0; i < count; ++i) out[i] = swap_word(s[i]);
  } else {
    for (uint32_t i = 0; i < count; ++i) {
      uint32_t v = swap_word(s[i]);
      out[i] = ((v & 0xFFFFFFu) == reset) ? 0xFFFFFFFFu : v;
    }
  }
}

static_assert([] {
  uint32_t count = 0;
  for (uint32_t i = 0; i < kStoredContextRanges; ++i) {
    if (kShadowRanges[i].reg >= 0x4000) return false;
    count += kShadowRanges[i].count;
  }
  return count == kStoredContextRegisters && kShadowRanges[kStoredContextRanges].reg >= 0x4000;
}(), "GuestDrawState must hold exactly the context ranges of kShadowRanges");

struct PipelineKeyHash {
  size_t operator()(const PipelineKey& k) const { return XXH3_64bits(&k, sizeof(k)); }
};

// Only canonicalize the host lookup. Keep the guest state in the recording
// and in the particle/UI tests. Old and new recordings use exactly the same
// on-disk format. Inactive state can't change the pixels of this draw.
PipelineKey HostPipelineKey(PipelineKey key) {
#if defined(__ANDROID__)
  if (!key.depth_enable) {
    key.depth_write = 0;
    key.depth_func = dl::COMPARISON_FUNC_ALWAYS;
  }
  for (uint32_t i = 0; i < 4; ++i) {
    if (i >= key.color_count) {
      key.color_mask &= ~(0xFu << (4u * i));
      key.color_format[i] = 0;
    }
    if (!(key.color_mask & (0xFu << (4u * i)))) key.blend[i] = 0;
  }
  // CreatePso copies the front stencil ops to the back when bit 7 is off.
  // Discard ignored bits in both warmup and live keys, never in guest state.
  if (!(key.stencil_control & 0x80u)) key.stencil_control &= 0x000FFFFFu;
  if (!key.stencil_control) key.stencil_masks = 0;
  if (key.depth_bias_slope == 0x80000000u) key.depth_bias_slope = 0; // -0.0f
#endif
  return key;
}

dl::BLEND_FACTOR BlendFactor(xenos::BlendFactor f, bool alpha) {
  switch (f) {
    case xenos::BlendFactor::kZero: return dl::BLEND_FACTOR_ZERO;
    case xenos::BlendFactor::kOne: return dl::BLEND_FACTOR_ONE;
    case xenos::BlendFactor::kSrcColor:
      return alpha ? dl::BLEND_FACTOR_SRC_ALPHA : dl::BLEND_FACTOR_SRC_COLOR;
    case xenos::BlendFactor::kOneMinusSrcColor:
      return alpha ? dl::BLEND_FACTOR_INV_SRC_ALPHA : dl::BLEND_FACTOR_INV_SRC_COLOR;
    case xenos::BlendFactor::kSrcAlpha: return dl::BLEND_FACTOR_SRC_ALPHA;
    case xenos::BlendFactor::kOneMinusSrcAlpha: return dl::BLEND_FACTOR_INV_SRC_ALPHA;
    case xenos::BlendFactor::kDstColor:
      return alpha ? dl::BLEND_FACTOR_DEST_ALPHA : dl::BLEND_FACTOR_DEST_COLOR;
    case xenos::BlendFactor::kOneMinusDstColor:
      return alpha ? dl::BLEND_FACTOR_INV_DEST_ALPHA : dl::BLEND_FACTOR_INV_DEST_COLOR;
    case xenos::BlendFactor::kDstAlpha: return dl::BLEND_FACTOR_DEST_ALPHA;
    case xenos::BlendFactor::kOneMinusDstAlpha: return dl::BLEND_FACTOR_INV_DEST_ALPHA;
    case xenos::BlendFactor::kConstantColor:
    case xenos::BlendFactor::kConstantAlpha: return dl::BLEND_FACTOR_BLEND_FACTOR;
    case xenos::BlendFactor::kOneMinusConstantColor:
    case xenos::BlendFactor::kOneMinusConstantAlpha: return dl::BLEND_FACTOR_INV_BLEND_FACTOR;
    case xenos::BlendFactor::kSrcAlphaSaturate:
      return alpha ? dl::BLEND_FACTOR_ONE : dl::BLEND_FACTOR_SRC_ALPHA_SAT;
    default: return dl::BLEND_FACTOR_ONE;
  }
}

dl::BLEND_OPERATION BlendOp(xenos::BlendOp op) {
  switch (op) {
    case xenos::BlendOp::kSubtract: return dl::BLEND_OPERATION_SUBTRACT;
    case xenos::BlendOp::kMin: return dl::BLEND_OPERATION_MIN;
    case xenos::BlendOp::kMax: return dl::BLEND_OPERATION_MAX;
    case xenos::BlendOp::kRevSubtract: return dl::BLEND_OPERATION_REV_SUBTRACT;
    default: return dl::BLEND_OPERATION_ADD;
  }
}

dl::STENCIL_OP StencilOp(xenos::StencilOp op) {
  switch (op) {
    case xenos::StencilOp::kZero: return dl::STENCIL_OP_ZERO;
    case xenos::StencilOp::kReplace: return dl::STENCIL_OP_REPLACE;
    case xenos::StencilOp::kIncrementClamp: return dl::STENCIL_OP_INCR_SAT;
    case xenos::StencilOp::kDecrementClamp: return dl::STENCIL_OP_DECR_SAT;
    case xenos::StencilOp::kInvert: return dl::STENCIL_OP_INVERT;
    case xenos::StencilOp::kIncrementWrap: return dl::STENCIL_OP_INCR_WRAP;
    case xenos::StencilOp::kDecrementWrap: return dl::STENCIL_OP_DECR_WRAP;
    default: return dl::STENCIL_OP_KEEP;
  }
}

// xenos::CompareFunction (never..always = 0..7) -> COMPARISON_FUNCTION (1..8).
dl::COMPARISON_FUNCTION Compare(xenos::CompareFunction f) {
  return dl::COMPARISON_FUNCTION(uint32_t(f) + 1);
}

// Texture / sampler variables of a pipeline, parsed from the translator's
// names: xe_texture{fc}_{2d|3d|cube}_{s|u}, xe_sampler{fc}_{mag}{min}{mip}[_a{N}].
struct TextureSlotDesc {
  std::string name;
  dl::SHADER_TYPE stage;
  uint32_t fetch_constant;
  char dimension;  // '2' (2D array), '3' (3D), 'c' (cube)
  bool is_signed;  // translator binding for signed components (_s)
};
struct SamplerSlotDesc {
  std::string name;
  dl::SHADER_TYPE stage;
  uint32_t fetch_constant;
  uint32_t mag, min, mip, aniso;
};

struct MaterialKey {
  static constexpr uint32_t kMaxObjs = 96;
  uint32_t count = 0;
  uint64_t hash = 0;
  const void* objs[kMaxObjs] = {};
  bool operator==(const MaterialKey& o) const {
    return hash == o.hash && count == o.count &&
           std::memcmp(objs, o.objs, count * sizeof(void*)) == 0;
  }
};
struct MaterialKeyHash {
  size_t operator()(const MaterialKey& k) const { return size_t(k.hash); }
};

// Packing order is fixed by the translated shader. Build a compact copy plan once.
// Byte offsets refer to the 256 vec4s of one shader stage, never to mapped memory.
struct FloatCopySpan {
  uint16_t offset, bytes;
};

static void PlanFloatCopies(const rg::SpirvShader& shader, std::vector<FloatCopySpan>& plan) {
  const auto& mask = shader.constant_register_map().float_bitmap;
  plan.clear();
  for (uint32_t word = 0; word < 4; ++word) {
    uint64_t bits = mask[word];
    while (bits) {
      const uint16_t offset = uint16_t((word * 64 + __builtin_ctzll(bits)) * 16);
      bits &= bits - 1;
      if (!plan.empty() && plan.back().offset + plan.back().bytes == offset)
        plan.back().bytes += 16;
      else
        plan.push_back({offset, 16});
    }
  }
}

struct Pipeline {
  dl::RefCntAutoPtr<dl::IPipelineState> pso;
  dl::RefCntAutoPtr<dl::IShaderResourceBinding> default_srb;
  std::vector<TextureSlotDesc> textures;
  std::vector<SamplerSlotDesc> samplers;
  std::unordered_map<MaterialKey, dl::RefCntAutoPtr<dl::IShaderResourceBinding>, MaterialKeyHash>
      material_srbs;
  bool has_pixel_stage = false;
  bool uses_system_constants = false;
  bool uses_float_vs = false;
  bool uses_float_ps = false;
  bool uses_bool_loop = false;
  bool uses_fetch = false;
  uint32_t used_fetch_mask = 0;
  uint32_t translated_fetch_mask = 0;
  std::vector<FloatCopySpan> float_vs, float_ps;
};

bool ParseSamplerName(std::string_view name, SamplerSlotDesc& out) {
  size_t pos = name.find("xe_sampler");
  if (pos == std::string_view::npos) return false;
  pos += 10;
  uint32_t fc = 0;
  while (pos < name.size() && name[pos] >= '0' && name[pos] <= '9')
    fc = fc * 10 + (name[pos++] - '0');
  if (pos + 4 > name.size() || name[pos] != '_') return false;
  auto filter = [](char c) -> uint32_t { return c == 'p' ? 0 : c == 'l' ? 1 : c == 'b' ? 2 : 3; };
  out.fetch_constant = fc;
  out.mag = filter(name[pos + 1]);
  out.min = filter(name[pos + 2]);
  out.mip = filter(name[pos + 3]);
  out.aniso = 7;  // kUseFetchConst
  pos += 4;
  if (pos + 2 <= name.size() && name.substr(pos, 2) == "_a") {
    uint32_t n = 0;
    for (pos += 2; pos < name.size() && name[pos] >= '0' && name[pos] <= '9'; ++pos) {
      n = n * 10 + (name[pos] - '0');
    }
    out.aniso = n ? uint32_t(__builtin_ctz(n)) + 1 : 0;
  }
  return true;
}

}  // namespace

struct DrawRenderer::Impl {
  dl::IRenderDevice* device;
  dl::IDeviceContext* context;
  TextureCache* textures;
  uint32_t max_storage_buffer_range = UINT32_MAX;
  uint32_t shared_binding_count = 1;
  uint32_t shared_chunk_size = guest::kPhysicalMemorySize;
  bool enable_dynamic_vtx_slot = false;
  uint64_t frame = 0;

  struct MappedVkBuffer {
    VkDevice vk_device = VK_NULL_HANDLE;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    uint8_t* mapped = nullptr;
    uint64_t size = 0;
    bool device_local = false;
  };
  static void DestroyMappedVkBuffer(MappedVkBuffer& mb) {
    if (mb.vk_device != VK_NULL_HANDLE) {
      if (mb.mapped && mb.memory != VK_NULL_HANDLE && vkUnmapMemory) {
        vkUnmapMemory(mb.vk_device, mb.memory);
      }
      if (mb.buffer != VK_NULL_HANDLE && vkDestroyBuffer) {
        vkDestroyBuffer(mb.vk_device, mb.buffer, nullptr);
      }
      if (mb.memory != VK_NULL_HANDLE && vkFreeMemory) {
        vkFreeMemory(mb.vk_device, mb.memory, nullptr);
      }
    }
    mb = {};
  }
  bool CreateMappedVkBuffer(const dl::BufferDesc& desc, VkBufferUsageFlags vk_usage,
                            dl::RefCntAutoPtr<dl::IBuffer>& out_buf, MappedVkBuffer& out_vk);

  std::vector<dl::RefCntAutoPtr<dl::IBuffer>> shared_chunks;
  // Append-only 32 MB persistently-mapped dynamic vertex ring (bound to extra SSBO slot
  // `shared_binding_count` via guest bit 29 = 0x20000000) — zero RenderPass breaks and zero
  // CPU-overwriting-in-flight-GPU hazards.
  dl::RefCntAutoPtr<dl::IBuffer> dynamic_vtx_ring;
  MappedVkBuffer dynamic_vtx_vk;
  uint32_t dynamic_vtx_offset = kDynamicVtxGuardBytes;
  uint64_t dynamic_vtx_total_written = 0;

  // Uploaded ranges (start -> end, content hash), non-overlapping: an upload
  // drops every range it overlaps, whose GPU copy it partly overwrote.
  struct UploadedRange {
    uint32_t end;
    uint64_t hash;
    uint64_t checked_frame;
    uint64_t changed_frame;  // last frame the contents differed
    uint32_t change_count = 1;
    bool is_dynamic = false;
    uint32_t dyn_patched_addr = 0;
    uint64_t dyn_written_at = 0;
  };
  // Ranges unchanged for this many frames are static: hashed once per frame.
  // Others (dynamic buffers rewritten during the frame) are hashed per draw.
  static constexpr uint64_t kStaticFrames = 60;
  std::map<uint32_t, UploadedRange> uploaded;
  dl::RefCntAutoPtr<dl::IBuffer> index_ring;
  MappedVkBuffer index_vk;
  uint32_t index_ring_offset = 0;
  std::vector<uint8_t> index_scratch;
  std::vector<uint32_t> index_gen_scratch;
  bool cached_ui_16_9 = false;
#if defined(__ANDROID__)
  float flat_content_scale = 1.0f;
  dantes::vertical::FlatMaskState flat_mask{};
#endif
  bool cached_present_letterbox = false;
  bool cached_low_end_effects = false;
  bool compact_particles = false;
  uint64_t frame_depth_post_ps_hash = 0;
  uint64_t particles_thinned_draws = 0;

  dl::RefCntAutoPtr<dl::IBuffer> system_constants;
  dl::RefCntAutoPtr<dl::IBuffer> float_vertex;
  dl::RefCntAutoPtr<dl::IBuffer> float_pixel;
  dl::RefCntAutoPtr<dl::IBuffer> bool_loop;
  dl::RefCntAutoPtr<dl::IBuffer> fetch;

  dl::RefCntAutoPtr<dl::ITexture> dummy_2d, dummy_3d, dummy_cube;
  // Fetch constants (dwords 1-2) already reported as having no texture.
  std::set<uint64_t> missing_textures;
  dl::RefCntAutoPtr<dl::ISampler> dummy_sampler;

  std::unordered_map<PipelineKey, Pipeline, PipelineKeyHash> pipelines;
  PipelineStorage* storage = nullptr;
  dl::IPipelineStateCache* pso_cache = nullptr;
  size_t total_material_srbs = 0;
  uint64_t cached_tex_gen = 0;

  // Dynamic state is reusable only within an unchanged target binding. A bind
  // resets the depth range, even when the attachment dimensions are unchanged.
  bool raster_valid = false;
  dl::Viewport last_viewport{};
  dl::Rect last_scissor{};
  uint32_t last_width = 0, last_height = 0;
  uint64_t viewport_reuses = 0, scissor_reuses = 0;
  bool bound_rt_valid = false;
  uint32_t bound_color_count = 0;
  dl::ITextureView* bound_rtvs[4] = {};
  dl::ITextureView* bound_dsv = nullptr;
  dl::IPipelineState* bound_pso = nullptr;
  bool bound_blend_valid = false;
  float bound_blend[4] = {};
  bool bound_stencil_valid = false;
  uint32_t bound_stencil_ref = 0;
  bool bound_index_ring = false;
  std::vector<dl::ITextureView*> overflow_views;
  std::vector<dl::ISampler*> overflow_samplers;

  uint32_t draws = 0, skipped_other = 0, pipeline_failures = 0, draw_failures = 0;
  uint32_t skipped_targets = 0, skipped_viewport = 0, skipped_scissor = 0, skipped_pipeline = 0;
  bool frame_video_drawn = false;
  dantes::menu::SmokeGuard menu_smoke;
  uint64_t uploaded_bytes = 0;
  uint64_t upload_calls = 0;
  uint64_t dynamic_vtx_calls = 0;
  uint64_t dynamic_vtx_bytes = 0;
  uint64_t mat_srb_hits = 0;
  uint64_t mat_srb_misses = 0;
  uint64_t stage_upload_ns = 0;
  uint64_t stage_index_ns = 0;
  uint64_t stage_texture_ns = 0;
  uint64_t stage_vk_draw_ns = 0;
  uint32_t frame_pso_created = 0;
  uint64_t frame_pso_us = 0;

  ~Impl() {
    // Wait for GPU before destroying raw external VkBuffer / VkDeviceMemory allocations.
    if (context &&
        (index_vk.buffer != VK_NULL_HANDLE || dynamic_vtx_vk.buffer != VK_NULL_HANDLE)) {
      context->Flush();
      context->WaitForIdle();
    }
    pipelines.clear();
    shared_chunks.clear();
    dynamic_vtx_ring.Release();
    DestroyMappedVkBuffer(dynamic_vtx_vk);
    index_ring.Release();
    DestroyMappedVkBuffer(index_vk);
  }

  void InvalidateBoundState() {
    raster_valid = false;
    bound_rt_valid = false;
    bound_color_count = 0;
    for (auto& rtv : bound_rtvs) rtv = nullptr;
    bound_dsv = nullptr;
    bound_pso = nullptr;
    bound_blend_valid = false;
    bound_stencil_valid = false;
    bound_index_ring = false;
  }

  void ClearMaterialSrbs() {
    for (auto& [k, p] : pipelines) {
      p.material_srbs.clear();
    }
    total_material_srbs = 0;
  }

  uint32_t AllocDynamicVtx(const uint8_t* src, uint32_t bytes, uint64_t* out_written_at = nullptr) {
    if (!dynamic_vtx_vk.mapped || !bytes || bytes > kDynamicVtxMaxSingle) return 0;
    const uint32_t aligned = (bytes + 15u) & ~15u;
    if (dynamic_vtx_offset + aligned > kDynamicVtxRingSize) {
      dynamic_vtx_total_written +=
          uint64_t(kDynamicVtxRingSize - dynamic_vtx_offset) + kDynamicVtxGuardBytes;
      dynamic_vtx_offset = kDynamicVtxGuardBytes;
    }
    const uint32_t off = dynamic_vtx_offset;
    const uint64_t written_at = dynamic_vtx_total_written;
    std::memcpy(dynamic_vtx_vk.mapped + off, src, bytes);
    dynamic_vtx_offset = off + aligned;
    dynamic_vtx_total_written += aligned;
    ++dynamic_vtx_calls;
    dynamic_vtx_bytes += bytes;
    if (out_written_at) *out_written_at = written_at;
    return 0x20000000u | off;
  }

  bool Initialize();
  dl::IBuffer* CreateUniform(const char* name, uint32_t size);
  // always_check: data rewritten within a frame (inline vertices in the ring).
  void Upload(const uint8_t* base, uint32_t address, uint32_t size, bool always_check = false);
  // Returns true + patched guest addr (0x20000000 | ring_off) if streamed to dynamic_vtx_ring;
  // returns false if present/uploaded in GPU-ordered shared_chunks.
  bool UploadOrStream(const uint8_t* base, uint32_t address, uint32_t size, bool always_check,
                      bool allow_dynamic_ring, uint32_t& out_patched_addr);
  // record: the draw's pipeline as stored, written when the pipeline is new.
  Pipeline* CreatePipeline(const PipelineKey& key, const TranslatedShaders& shaders,
                        const StoredDraw* record = nullptr);
  // Any thread.
  dl::RefCntAutoPtr<dl::IPipelineState> CreatePso(const PipelineKey& key,
                                                  const TranslatedShaders& shaders);
  // Render thread: resource bindings of a created pipeline.
  void FinishPipeline(Pipeline& p, const TranslatedShaders& shaders);
  void BindCommonBuffers(dl::IShaderResourceBinding* srb, dl::SHADER_TYPE stage,
                         Pipeline* inspect_slots);
};

dl::IBuffer* DrawRenderer::Impl::CreateUniform(const char* name, uint32_t size) {
  dl::BufferDesc desc;
  desc.Name = name;
  desc.Size = size;
  desc.BindFlags = dl::BIND_UNIFORM_BUFFER;
  desc.Usage = dl::USAGE_DYNAMIC;
  desc.CPUAccessFlags = dl::CPU_ACCESS_WRITE;
  dl::IBuffer* buffer = nullptr;
  device->CreateBuffer(desc, nullptr, &buffer);
  return buffer;
}

bool DrawRenderer::Impl::CreateMappedVkBuffer(const dl::BufferDesc& desc,
                                              VkBufferUsageFlags vk_usage,
                                              dl::RefCntAutoPtr<dl::IBuffer>& out_buf,
                                              MappedVkBuffer& out_vk) {
  out_buf.Release();
  DestroyMappedVkBuffer(out_vk);
  dl::RefCntAutoPtr<dl::IRenderDeviceVk> dev_vk(device, dl::IID_RenderDeviceVk);
  if (!dev_vk || !vkCreateBuffer || !vkGetBufferMemoryRequirements ||
      !vkGetPhysicalDeviceMemoryProperties || !vkAllocateMemory || !vkBindBufferMemory ||
      !vkMapMemory) {
    return false;
  }
  VkDevice vk_dev = dev_vk->GetVkDevice();
  VkPhysicalDevice vk_phys = dev_vk->GetVkPhysicalDevice();
  if (vk_dev == VK_NULL_HANDLE || vk_phys == VK_NULL_HANDLE) return false;

  VkBufferCreateInfo bci{};
  bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bci.size = desc.Size;
  bci.usage = vk_usage;
  bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  VkBuffer vk_buf = VK_NULL_HANDLE;
  if (vkCreateBuffer(vk_dev, &bci, nullptr, &vk_buf) != VK_SUCCESS || vk_buf == VK_NULL_HANDLE) {
    return false;
  }

  VkMemoryRequirements mem_reqs{};
  vkGetBufferMemoryRequirements(vk_dev, vk_buf, &mem_reqs);

  VkPhysicalDeviceMemoryProperties mem_props{};
  vkGetPhysicalDeviceMemoryProperties(vk_phys, &mem_props);

  auto find_mem_type = [&](VkMemoryPropertyFlags required) -> uint32_t {
    for (uint32_t i = 0; i < mem_props.memoryTypeCount; ++i) {
      if ((mem_reqs.memoryTypeBits & (1u << i)) != 0 &&
          (mem_props.memoryTypes[i].propertyFlags & required) == required) {
        return i;
      }
    }
    return UINT32_MAX;
  };

  // Prefer DEVICE_LOCAL | HOST_VISIBLE | HOST_COHERENT | HOST_CACHED (Snapdragon/Mali
  // I/O-coherent cached unified RAM: full L1/L2 CPU speed + zero GPU flush!), then
  // DEVICE_LOCAL | HOST_VISIBLE | HOST_COHERENT, then HOST_VISIBLE | HOST_COHERENT.
  bool device_local = true;
  uint32_t mem_type = find_mem_type(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                    VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
  if (mem_type == UINT32_MAX) {
    mem_type = find_mem_type(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  }
  if (mem_type == UINT32_MAX) {
    device_local = false;
    mem_type = find_mem_type(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  }
  if (mem_type == UINT32_MAX) {
    vkDestroyBuffer(vk_dev, vk_buf, nullptr);
    return false;
  }

  VkMemoryAllocateInfo mai{};
  mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  mai.allocationSize = mem_reqs.size;
  mai.memoryTypeIndex = mem_type;
  VkDeviceMemory vk_mem = VK_NULL_HANDLE;
  if (vkAllocateMemory(vk_dev, &mai, nullptr, &vk_mem) != VK_SUCCESS || vk_mem == VK_NULL_HANDLE) {
    vkDestroyBuffer(vk_dev, vk_buf, nullptr);
    return false;
  }
  if (vkBindBufferMemory(vk_dev, vk_buf, vk_mem, 0) != VK_SUCCESS) {
    vkDestroyBuffer(vk_dev, vk_buf, nullptr);
    vkFreeMemory(vk_dev, vk_mem, nullptr);
    return false;
  }
  void* mapped = nullptr;
  if (vkMapMemory(vk_dev, vk_mem, 0, desc.Size, 0, &mapped) != VK_SUCCESS || !mapped) {
    vkDestroyBuffer(vk_dev, vk_buf, nullptr);
    vkFreeMemory(vk_dev, vk_mem, nullptr);
    return false;
  }
  // Zero-initialize guest memory mirror / index ring cleanly.
  std::memset(mapped, 0, size_t(desc.Size));

  // Wrap with RESOURCE_STATE_UNKNOWN so DiligentCore skips per-draw TransitionBufferState()
  // (which otherwise breaks active VkRenderPasses with UAV/index barriers ~450x/frame on TBDR).
  // Vulkan §7.4 guarantees host writes to HOST_COHERENT memory prior to vkQueueSubmit are
  // automatically visible to all shader/index reads in that submission without pipeline barriers.
  dev_vk->CreateBufferFromVulkanResource(vk_buf, desc, dl::RESOURCE_STATE_UNKNOWN, &out_buf);
  if (!out_buf) {
    vkUnmapMemory(vk_dev, vk_mem);
    vkDestroyBuffer(vk_dev, vk_buf, nullptr);
    vkFreeMemory(vk_dev, vk_mem, nullptr);
    return false;
  }
  out_vk.vk_device = vk_dev;
  out_vk.buffer = vk_buf;
  out_vk.memory = vk_mem;
  out_vk.mapped = static_cast<uint8_t*>(mapped);
  out_vk.size = desc.Size;
  out_vk.device_local = device_local;
  return true;
}

bool DrawRenderer::Impl::Initialize() {
  const uint32_t count_log2 =
      rg::SpirvShaderTranslator::GetSharedMemoryStorageBufferCountLog2(max_storage_buffer_range);
  shared_binding_count = 1u << count_log2;
  shared_chunk_size = guest::kPhysicalMemorySize / shared_binding_count;
  shared_chunks.clear();
  shared_chunks.resize(shared_binding_count);

  // Keep shared_chunks as standard GPU-ordered USAGE_DEFAULT buffers so UpdateBuffer()
  // preserves exact GPU command-stream ordering for dynamic/inline vertex buffers (zero
  // CPU-overwriting-in-flight-GPU visual corruption).
  bool shared_ok = true;
  bool shared_has_uav = true;
  for (uint32_t i = 0; i < shared_binding_count; ++i) {
    std::string chunk_name =
        shared_binding_count > 1 ? fmt::format("XenosSharedMemory{}", i) : "XenosSharedMemory";
    dl::BufferDesc shared;
    shared.Name = chunk_name.c_str();
    shared.Size = shared_chunk_size;
    shared.BindFlags = dl::BIND_SHADER_RESOURCE | dl::BIND_UNORDERED_ACCESS;
    shared.Usage = dl::USAGE_DEFAULT;
    shared.Mode = dl::BUFFER_MODE_RAW;
    shared.ElementByteStride = 4;
    device->CreateBuffer(shared, nullptr, &shared_chunks[i]);
    if (!shared_chunks[i]) {
      shared_has_uav = false;
      shared.BindFlags = dl::BIND_SHADER_RESOURCE;
      device->CreateBuffer(shared, nullptr, &shared_chunks[i]);
    }
    if (!shared_chunks[i]) {
      shared_ok = false;
      break;
    }
  }
  if (!shared_ok) {
    shared_chunks.clear();
  }

  // Append-only 32 MB persistently-mapped dynamic vertex ring (bound to extra SSBO slot
  // `shared_binding_count`): streams volatile/dynamic vertices with zero RenderPass breaks.
  if (enable_dynamic_vtx_slot) {
    dl::BufferDesc dyn_vtx;
    dyn_vtx.Name = "XenosDynamicVtxRing";
    dyn_vtx.Size = kDynamicVtxRingSize;
    dyn_vtx.BindFlags = dl::BIND_SHADER_RESOURCE;
    dyn_vtx.Usage = dl::USAGE_DEFAULT;
    dyn_vtx.Mode = dl::BUFFER_MODE_RAW;
    dyn_vtx.ElementByteStride = 4;
    if (!CreateMappedVkBuffer(dyn_vtx,
                              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                              dynamic_vtx_ring, dynamic_vtx_vk)) {
      enable_dynamic_vtx_slot = false;
    }
  }

  // index_ring is an append-only 32 MB ring buffer (~100 frames of capacity): direct coherent
  // writes never overwrite in-flight GPU indices while eliminating ~400 RenderPass breaks/frame.
  dl::BufferDesc index;
  index.Name = "XenosIndexRing";
  index.Size = kIndexRingSize;
  index.BindFlags = dl::BIND_INDEX_BUFFER;
  index.Usage = dl::USAGE_DEFAULT;
  if (!CreateMappedVkBuffer(index,
                            VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                            index_ring, index_vk)) {
    device->CreateBuffer(index, nullptr, &index_ring);
  }

  system_constants.Attach(
      CreateUniform("XenosSystemConstants", sizeof(Translator::SystemConstants)));
  float_vertex.Attach(CreateUniform("XenosFloatVS", 256 * 16));
  float_pixel.Attach(CreateUniform("XenosFloatPS", 256 * 16));
  bool_loop.Attach(CreateUniform("XenosBoolLoop", (8 + 32) * 4));
  fetch.Attach(CreateUniform("XenosFetch", 6 * 32 * 4));

  // Missing / unsupported textures read zero, like the SDK's null images.
  const uint32_t zero[6] = {};
  auto make_dummy = [&](dl::RESOURCE_DIMENSION dim, uint32_t layers,
                        dl::RefCntAutoPtr<dl::ITexture>& out) {
    dl::TextureDesc desc;
    desc.Name = "XenosDummyTexture";
    desc.Type = dim;
    desc.Width = 1;
    desc.Height = 1;
    if (dim == dl::RESOURCE_DIM_TEX_3D) {
      desc.Depth = 1;
    } else {
      desc.ArraySize = layers;
    }
    desc.Format = dl::TEX_FORMAT_RGBA8_UNORM;
    desc.BindFlags = dl::BIND_SHADER_RESOURCE;
    desc.Usage = dl::USAGE_IMMUTABLE;
    std::vector<dl::TextureSubResData> subresources(layers, dl::TextureSubResData{zero, 4});
    dl::TextureData data{subresources.data(), layers};
    device->CreateTexture(desc, &data, &out);
  };
  make_dummy(dl::RESOURCE_DIM_TEX_2D_ARRAY, 1, dummy_2d);
  make_dummy(dl::RESOURCE_DIM_TEX_3D, 1, dummy_3d);
  make_dummy(dl::RESOURCE_DIM_TEX_CUBE, 6, dummy_cube);
  dl::SamplerDesc sampler;
  device->CreateSampler(sampler, &dummy_sampler);

  bool ok = shared_ok && !shared_chunks.empty() && index_ring && system_constants && float_vertex &&
            float_pixel && bool_loop && fetch && dummy_2d && dummy_3d && dummy_cube &&
            dummy_sampler;
  if (!ok) REXLOG_ERROR("NATIVE-DRAW: resource creation failed");
#if defined(__ANDROID__)
  __android_log_print(
      ok ? ANDROID_LOG_INFO : ANDROID_LOG_ERROR, "DantesNative",
      "DrawRenderer::Initialize ok=%d shmem=%zu(%uMB uav=%d ordered=1) "
      "dynVtx=%d(devLoc=%d) idx=%d(directMap=%d devLoc=%d) matSrb=1",
      int(ok), shared_chunks.size(), unsigned(shared_chunk_size >> 20), int(shared_has_uav),
      int(dynamic_vtx_vk.mapped != nullptr), int(dynamic_vtx_vk.device_local),
      int(index_ring != nullptr), int(index_vk.mapped != nullptr), int(index_vk.device_local));
#endif
  return ok;
}

void DrawRenderer::Impl::Upload(const uint8_t* base, uint32_t address, uint32_t size,
                                bool always_check) {
  uint32_t unused = 0;
  UploadOrStream(base, address, size, always_check, false, unused);
}

bool DrawRenderer::Impl::UploadOrStream(const uint8_t* base, uint32_t address, uint32_t size,
                                        bool always_check, bool allow_dynamic_ring,
                                        uint32_t& out_patched_addr) {
  if (!size || address >= guest::kPhysicalMemorySize || shared_chunks.empty()) return false;
  size = std::min(size, guest::kPhysicalMemorySize - address);
  const uint8_t* data = guest::PhysicalPtr(base, address);

  // Fast path 1: volatile inline vertices (BeginVertices / DrawVerticesUP) -> append-only ring.
  if (always_check && allow_dynamic_ring && dynamic_vtx_vk.mapped && size <= kDynamicVtxMaxSingle) {
    uint32_t patched = AllocDynamicVtx(data, size);
    if (patched) {
      out_patched_addr = patched;
      return true;
    }
  }

  uint32_t end = address + size;
  auto it = uploaded.find(address);
  if (!always_check && it != uploaded.end() && it->second.end == end) {
    // Fast path 2: proven static vertex buffer already checked this frame -> GPU shared_chunks.
    if (!it->second.is_dynamic && it->second.checked_frame == frame &&
        frame - it->second.changed_frame > kStaticFrames) {
      return false;
    }
  }

  uint64_t hash = XXH3_64bits(data, size);
  if (!always_check && it != uploaded.end() && it->second.end == end) {
    if (it->second.is_dynamic && allow_dynamic_ring && dynamic_vtx_vk.mapped &&
        size <= kDynamicVtxPromoteMax) {
      // Deduplicate unchanged dynamic vertex buffers within the safe append-only ring span!
      // Eliminates ~10x redundant memcpy + GPU L2 thrashing when multiple draws share a dynamic VB.
      if (it->second.dyn_patched_addr != 0 && it->second.hash == hash &&
          (dynamic_vtx_total_written - it->second.dyn_written_at) < kDynamicVtxReuseSafeSpan) {
        it->second.checked_frame = frame;
        if (frame - it->second.changed_frame <= kStaticFrames) {
          out_patched_addr = it->second.dyn_patched_addr;
          return true;
        }
        // Unchanged for >60 frames: demote back to GPU-local shared_chunks below.
      } else {
        uint64_t written_at = 0;
        uint32_t patched = AllocDynamicVtx(data, size, &written_at);
        if (patched) {
          if (it->second.hash != hash) {
            it->second.changed_frame = frame;
            ++it->second.change_count;
          }
          it->second.hash = hash;
          it->second.checked_frame = frame;
          it->second.dyn_patched_addr = patched;
          it->second.dyn_written_at = written_at;
          out_patched_addr = patched;
          return true;
        }
      }
    } else if (!it->second.is_dynamic && it->second.hash == hash) {
      it->second.checked_frame = frame;
      return false;
    }
  }

  // Content changed or never uploaded before (or demoted from dynamic -> static).
  if (!always_check && it != uploaded.end() && it->second.end == end && !it->second.is_dynamic &&
      allow_dynamic_ring && dynamic_vtx_vk.mapped && size <= kDynamicVtxPromoteMax) {
    // Buffer at this exact range changed again -> promote to dynamic ring (zero RenderPass breaks).
    ++it->second.change_count;
    it->second.changed_frame = frame;
    it->second.checked_frame = frame;
    it->second.hash = hash;
    if (it->second.change_count >= 2) {
      it->second.is_dynamic = true;
      uint64_t written_at = 0;
      uint32_t patched = AllocDynamicVtx(data, size, &written_at);
      if (patched) {
        it->second.dyn_patched_addr = patched;
        it->second.dyn_written_at = written_at;
        out_patched_addr = patched;
        return true;
      }
    }
  }

  // If this draw overlaps any recently-modified vertex range (resized particle emitter
  // or streaming guest VB ring), route straight to dynamic_vtx_ring to avoid mid-pass
  // UpdateBuffer RenderPass breaks and Mali TBDR framebuffer flushes/reloads.
  if (!always_check && allow_dynamic_ring && dynamic_vtx_vk.mapped &&
      size <= kDynamicVtxPromoteMax) {
    bool overlaps_recent = false;
    auto ov = uploaded.upper_bound(address);
    if (ov != uploaded.begin() && std::prev(ov)->second.end > address) --ov;
    for (; ov != uploaded.end() && ov->first < end; ++ov) {
      if (frame - ov->second.changed_frame <= kStaticFrames) {
        overlaps_recent = true;
        break;
      }
    }
    if (overlaps_recent) {
      uint64_t written_at = 0;
      uint32_t patched = AllocDynamicVtx(data, size, &written_at);
      if (patched) {
        auto rm = uploaded.upper_bound(address);
        if (rm != uploaded.begin() && std::prev(rm)->second.end > address) --rm;
        while (rm != uploaded.end() && rm->first < end) rm = uploaded.erase(rm);
        uploaded.emplace(address,
                         UploadedRange{end, hash, frame, frame, 2, true, patched, written_at});
        out_patched_addr = patched;
        return true;
      }
    }
  }

  uint32_t prev_changes =
      (it != uploaded.end() && it->second.end == end && !it->second.is_dynamic)
          ? it->second.change_count
          : 0;
  it = uploaded.upper_bound(address);
  if (it != uploaded.begin() && std::prev(it)->second.end > address) --it;
  while (it != uploaded.end() && it->first < end) it = uploaded.erase(it);
  uploaded.emplace(address, UploadedRange{end, hash, frame, frame, prev_changes + 1, false, 0, 0});
  uint32_t rem = size;
  uint32_t cur = address;
  const uint8_t* src = data;
  while (rem > 0) {
    uint32_t chunk = cur / shared_chunk_size;
    uint32_t off = cur % shared_chunk_size;
    uint32_t step = std::min(rem, shared_chunk_size - off);
    if (chunk < shared_chunks.size() && shared_chunks[chunk]) {
      context->UpdateBuffer(shared_chunks[chunk], off, step, src,
                            dl::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    }
    cur += step;
    src += step;
    rem -= step;
  }
  bound_rt_valid = false;
  ++upload_calls;
  uploaded_bytes += size;
  return false;
}

// Binds shared memory + dynamic-offset UBOs on `srb`. When `inspect_slots != nullptr`,
// also records texture/sampler slot metadata onto the owning Pipeline once.
void DrawRenderer::Impl::BindCommonBuffers(dl::IShaderResourceBinding* srb, dl::SHADER_TYPE stage,
                                           Pipeline* inspect_slots) {
#if defined(__ANDROID__)
  static std::atomic<uint32_t> s_logged_stages{0};
  const bool log_this =
      inspect_slots != nullptr && (s_logged_stages.fetch_add(1, std::memory_order_relaxed) < 2);
  std::string bound_summary;
#endif
  for (uint32_t i = 0, n = srb->GetVariableCount(stage); i < n; ++i) {
    dl::IShaderResourceVariable* var = srb->GetVariableByIndex(stage, i);
    dl::ShaderResourceDesc desc;
    var->GetResourceDesc(desc);
    std::string_view name = desc.Name;
#if defined(__ANDROID__)
    if (log_this) {
      if (!bound_summary.empty()) bound_summary += ",";
      bound_summary += fmt::format("{}[{}]:t{}", name, desc.ArraySize, int(desc.Type));
    }
#endif
    // Block names (DiligentCore reflects uniform/storage blocks by type name).
    if (name == "XeSharedMemory" || name == "xe_shared_memory") {
      const auto view_type = desc.Type == dl::SHADER_RESOURCE_TYPE_BUFFER_UAV
                                 ? dl::BUFFER_VIEW_UNORDERED_ACCESS
                                 : dl::BUFFER_VIEW_SHADER_RESOURCE;
      const uint32_t arr_n = std::max<uint32_t>(1u, desc.ArraySize);
      if (arr_n > 1) {
        std::vector<dl::IDeviceObject*> views(arr_n, nullptr);
        for (uint32_t j = 0; j < arr_n; ++j) {
          if (j == shared_binding_count && dynamic_vtx_ring &&
              view_type == dl::BUFFER_VIEW_SHADER_RESOURCE) {
            views[j] = dynamic_vtx_ring->GetDefaultView(dl::BUFFER_VIEW_SHADER_RESOURCE);
          } else {
            const uint32_t idx = std::min<uint32_t>(j, uint32_t(shared_chunks.size() - 1));
            views[j] = shared_chunks[idx]->GetDefaultView(view_type);
          }
        }
        var->SetArray(views.data(), 0, arr_n);
      } else if (!shared_chunks.empty()) {
        var->Set(shared_chunks[0]->GetDefaultView(view_type));
      }
    } else if (name == "XeSystemConstants") {
      var->Set(system_constants);
      if (inspect_slots) inspect_slots->uses_system_constants = true;
    } else if (name == "XeFloatConstants") {
      var->Set(float_vertex);
      if (inspect_slots) inspect_slots->uses_float_vs = true;
    } else if (name == "XeFloatConstantsPS") {
      var->Set(float_pixel);
      if (inspect_slots) inspect_slots->uses_float_ps = true;
    } else if (name == "XeBoolLoopConstants") {
      var->Set(bool_loop);
      if (inspect_slots) inspect_slots->uses_bool_loop = true;
    } else if (name == "XeFetchConstants") {
      var->Set(fetch);
      if (inspect_slots) inspect_slots->uses_fetch = true;
    } else if (name.find("xe_texture") != std::string_view::npos) {
      if (inspect_slots) {
        dl::ITexture* dummy = name.find("_3d_") != std::string_view::npos     ? dummy_3d.RawPtr()
                              : name.find("_cube_") != std::string_view::npos ? dummy_cube.RawPtr()
                                                                              : dummy_2d.RawPtr();
        var->Set(dummy->GetDefaultView(dl::TEXTURE_VIEW_SHADER_RESOURCE));
        size_t digits = name.find("xe_texture") + 10;
        uint32_t fc = 0;
        while (digits < name.size() && name[digits] >= '0' && name[digits] <= '9') {
          fc = fc * 10 + (name[digits++] - '0');
        }
        char dimension = dummy == dummy_3d.RawPtr() ? '3' : dummy == dummy_cube.RawPtr() ? 'c' : '2';
        bool is_signed = name.size() >= 2 && name.substr(name.size() - 2) == "_s";
        inspect_slots->textures.push_back({std::string(name), stage, fc, dimension, is_signed});
        inspect_slots->used_fetch_mask |= 1u << (fc & 31);
      }
    } else if (name.find("xe_sampler") != std::string_view::npos) {
      if (inspect_slots) {
        var->Set(dummy_sampler);
        SamplerSlotDesc sampler{};
        sampler.name = std::string(name);
        sampler.stage = stage;
        if (ParseSamplerName(name, sampler)) inspect_slots->samplers.push_back(std::move(sampler));
      }
    } else if (inspect_slots) {
      REXLOG_WARN("NATIVE-DRAW: unknown shader resource '{}'", name);
#if defined(__ANDROID__)
      static std::atomic<uint32_t> s_unk{0};
      if (s_unk.fetch_add(1, std::memory_order_relaxed) < 16) {
        __android_log_print(ANDROID_LOG_WARN, "DantesNative",
                            "BindStatic UNKNOWN resource '%.*s' arr=%u type=%d stage=%d",
                            int(name.size()), name.data(), desc.ArraySize, int(desc.Type),
                            int(stage));
      }
#endif
    }
  }
#if defined(__ANDROID__)
  if (log_this) {
    __android_log_print(ANDROID_LOG_INFO, "DantesNative", "FirstPSO stage=%d vars=[%s]",
                        int(stage), bound_summary.c_str());
  }
#endif
}

Pipeline* DrawRenderer::Impl::CreatePipeline(const PipelineKey& key,
                                          const TranslatedShaders& shaders,
                                          const StoredDraw* record) {
  if (storage && record) storage->AddPipeline(*record);
  Pipeline& p = pipelines[key];
  const auto pso_start = std::chrono::steady_clock::now();
  p.pso = CreatePso(key, shaders);
  const auto pso_us = std::chrono::duration_cast<std::chrono::microseconds>(
      std::chrono::steady_clock::now() - pso_start).count();
  ++frame_pso_created;
  if (pso_us > 0) frame_pso_us += uint64_t(pso_us);
#if defined(__ANDROID__)
  if (pso_us >= 8000)
    __android_log_print(ANDROID_LOG_INFO, "DantesNative",
                        "PSO slow frame=%llu us=%lld", (unsigned long long)frame, (long long)pso_us);
#endif
  ++g_render_stats.pipelines_created;
  if (!p.pso) {
    if (++pipeline_failures <= 8) {
      REXLOG_WARN("NATIVE-DRAW: pipeline failed VS {:016X} PS {:016X} topology {}", key.vertex_key,
                  key.pixel_key, key.topology);
#if defined(__ANDROID__)
      __android_log_print(ANDROID_LOG_WARN, "DantesNative",
                          "PSO failed #%u VS=%016llX PS=%016llX topo=%u rts=%u fmt0=%u dsv=%u",
                          pipeline_failures, (unsigned long long)key.vertex_key,
                          (unsigned long long)key.pixel_key, key.topology, key.color_count,
                          key.color_format[0], key.depth_format);
#endif
    }
    return nullptr;
  }
  FinishPipeline(p, shaders);
  return &p;
}

dl::RefCntAutoPtr<dl::IPipelineState> DrawRenderer::Impl::CreatePso(
    const PipelineKey& key, const TranslatedShaders& shaders) {
  dl::GraphicsPipelineStateCreateInfo ci;
  ci.pPSOCache = pso_cache;
  ci.PSODesc.Name = "XenosDraw";
  ci.PSODesc.PipelineType = dl::PIPELINE_TYPE_GRAPHICS;
  // Every resource (SSBOs, dynamic-offset UBOs, textures, samplers) uses MUTABLE so
  // per-material SRBs write their VkDescriptorSet ONCE and reuse it across frames —
  // completely eliminating ~560 vkAllocateDescriptorSets + vkUpdateDescriptorSets/frame!
  ci.PSODesc.ResourceLayout.DefaultVariableType = dl::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;
  static constexpr dl::ShaderResourceVariableDesc kResourceVars[] = {
      {dl::SHADER_TYPE_VERTEX, "XeSharedMemory", dl::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE,
       dl::SHADER_VARIABLE_FLAG_NO_DYNAMIC_BUFFERS},
      {dl::SHADER_TYPE_PIXEL, "XeSharedMemory", dl::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE,
       dl::SHADER_VARIABLE_FLAG_NO_DYNAMIC_BUFFERS},
      {dl::SHADER_TYPE_VERTEX, "xe_shared_memory", dl::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE,
       dl::SHADER_VARIABLE_FLAG_NO_DYNAMIC_BUFFERS},
      {dl::SHADER_TYPE_PIXEL, "xe_shared_memory", dl::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE,
       dl::SHADER_VARIABLE_FLAG_NO_DYNAMIC_BUFFERS},
      {dl::SHADER_TYPE_VERTEX, "XeSystemConstants", dl::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
      {dl::SHADER_TYPE_PIXEL, "XeSystemConstants", dl::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
      {dl::SHADER_TYPE_VERTEX, "XeFloatConstants", dl::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
      {dl::SHADER_TYPE_PIXEL, "XeFloatConstantsPS", dl::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
      {dl::SHADER_TYPE_VERTEX, "XeBoolLoopConstants", dl::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
      {dl::SHADER_TYPE_PIXEL, "XeBoolLoopConstants", dl::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
      {dl::SHADER_TYPE_VERTEX, "XeFetchConstants", dl::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
      {dl::SHADER_TYPE_PIXEL, "XeFetchConstants", dl::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
  };
  ci.PSODesc.ResourceLayout.Variables = kResourceVars;
  ci.PSODesc.ResourceLayout.NumVariables = uint32_t(std::size(kResourceVars));
  ci.pVS = shaders.vertex;
  ci.pPS = shaders.pixel;
  auto& gp = ci.GraphicsPipeline;
  gp.NumRenderTargets = uint8_t(key.color_count);
  gp.BlendDesc.IndependentBlendEnable = dl::True;
  for (uint32_t i = 0; i < key.color_count; ++i) {
    gp.RTVFormats[i] = dl::TEXTURE_FORMAT(key.color_format[i]);
    auto& rt = gp.BlendDesc.RenderTargets[i];
    rt.RenderTargetWriteMask = dl::COLOR_MASK((key.color_mask >> (i * 4)) & 0xF);
    if (key.blend[i]) {
      reg::RB_BLENDCONTROL b;
      b.value = key.blend[i];
      rt.BlendEnable = dl::True;
      rt.SrcBlend = BlendFactor(b.color_srcblend, false);
      rt.DestBlend = BlendFactor(b.color_destblend, false);
      rt.BlendOp = BlendOp(b.color_comb_fcn);
      rt.SrcBlendAlpha = BlendFactor(b.alpha_srcblend, true);
      rt.DestBlendAlpha = BlendFactor(b.alpha_destblend, true);
      rt.BlendOpAlpha = BlendOp(b.alpha_comb_fcn);
    }
  }
  gp.DSVFormat = dl::TEXTURE_FORMAT(key.depth_format);
  gp.PrimitiveTopology = dl::PRIMITIVE_TOPOLOGY(key.topology);
  // Framebuffer coordinates match the SDK Vulkan backend (the NDC transform
  // undoes DiligentCore's Y flip), so its winding rule applies too: the front
  // face is clockwise if PA_SU_SC_MODE_CNTL.face is set.
  gp.RasterizerDesc.CullMode = (key.cull & 1)   ? dl::CULL_MODE_FRONT
                               : (key.cull & 2) ? dl::CULL_MODE_BACK
                                                : dl::CULL_MODE_NONE;
  gp.RasterizerDesc.FrontCounterClockwise = (key.cull & 4) ? dl::False : dl::True;
  // Polygon offset (SDK Vulkan host render target path).
  gp.RasterizerDesc.DepthBias = key.depth_bias;
  std::memcpy(&gp.RasterizerDesc.SlopeScaledDepthBias, &key.depth_bias_slope, sizeof(float));
  gp.RasterizerDesc.ScissorEnable = dl::True;
  gp.DepthStencilDesc.DepthEnable = key.depth_enable ? dl::True : dl::False;
  gp.DepthStencilDesc.DepthWriteEnable = key.depth_write ? dl::True : dl::False;
  gp.DepthStencilDesc.DepthFunc = dl::COMPARISON_FUNCTION(key.depth_func);
  if (key.stencil_control) {
    reg::RB_DEPTHCONTROL dc;
    dc.value = key.stencil_control;
    auto& ds = gp.DepthStencilDesc;
    ds.StencilEnable = dl::True;
    ds.StencilReadMask = uint8_t(key.stencil_masks & 0xFF);
    ds.StencilWriteMask = uint8_t(key.stencil_masks >> 8);
    ds.FrontFace = {StencilOp(dc.stencilfail), StencilOp(dc.stencilzfail),
                    StencilOp(dc.stencilzpass), Compare(dc.stencilfunc)};
    ds.BackFace =
        dc.backface_enable
            ? dl::StencilOpDesc{StencilOp(dc.stencilfail_bf), StencilOp(dc.stencilzfail_bf),
                                StencilOp(dc.stencilzpass_bf), Compare(dc.stencilfunc_bf)}
            : ds.FrontFace;
  }
  dl::RefCntAutoPtr<dl::IPipelineState> pso;
  device->CreateGraphicsPipelineState(ci, &pso);
  return pso;
}

void DrawRenderer::Impl::FinishPipeline(Pipeline& p, const TranslatedShaders& shaders) {
  p.has_pixel_stage = (shaders.pixel != nullptr);
  p.pso->CreateShaderResourceBinding(&p.default_srb, true);
  BindCommonBuffers(p.default_srb, dl::SHADER_TYPE_VERTEX, &p);
  if (p.has_pixel_stage) BindCommonBuffers(p.default_srb, dl::SHADER_TYPE_PIXEL, &p);
  if (p.uses_float_vs && shaders.vertex_info) PlanFloatCopies(*shaders.vertex_info, p.float_vs);
  if (p.uses_float_ps && shaders.pixel_info) PlanFloatCopies(*shaders.pixel_info, p.float_ps);
  for (const auto* info : {shaders.vertex_info, shaders.pixel_info}) {
    if (!info) continue;
    for (const auto& binding : info->GetTextureBindingsAfterTranslation())
      p.translated_fetch_mask |= 1u << (binding.fetch_constant & 31);
  }
}

DrawRenderer::DrawRenderer(dl::IRenderDevice* device, dl::IDeviceContext* context,
                           TextureCache* textures, uint32_t max_storage_buffer_range,
                           bool enable_dynamic_vtx_slot)
    : impl_(std::make_unique<Impl>()) {
  impl_->device = device;
  impl_->context = context;
  impl_->textures = textures;
  impl_->max_storage_buffer_range = max_storage_buffer_range;
  impl_->enable_dynamic_vtx_slot = enable_dynamic_vtx_slot;
  impl_->cached_tex_gen = textures ? textures->Generation() : 0;
  impl_->cached_ui_16_9 = REXCVAR_GET(dante_ui_16_9);
  impl_->cached_present_letterbox = rex::cvar::Query<bool>("present_letterbox");
  impl_->cached_low_end_effects = REXCVAR_GET(dante_low_end_effects);
  impl_->compact_particles = impl_->cached_low_end_effects && REXCVAR_GET(dante_compact_particles);
  impl_->Initialize();
}

DrawRenderer::~DrawRenderer() = default;

void DrawRenderer::InvalidateBoundState() { impl_->InvalidateBoundState(); }

void DrawRenderer::SetBoundRenderTargets(uint32_t color_count, dl::ITextureView* const* rtvs,
                                         dl::ITextureView* dsv) {
  impl_->InvalidateBoundState();
  impl_->bound_rt_valid = true;
  impl_->bound_color_count = std::min<uint32_t>(color_count, 4u);
  for (uint32_t i = 0; i < 4; ++i) {
    impl_->bound_rtvs[i] = (i < impl_->bound_color_count && rtvs) ? rtvs[i] : nullptr;
  }
  impl_->bound_dsv = dsv;
}

void DrawRenderer::SetFrame(uint64_t frame) {
  impl_->frame = frame;
#if defined(__ANDROID__)
  const float next_scale = dantes::vertical::FlatContentScale();
  if (impl_->flat_content_scale != next_scale) impl_->flat_mask = {};
  impl_->flat_content_scale = next_scale;
#endif
  impl_->InvalidateBoundState();
  impl_->cached_ui_16_9 = REXCVAR_GET(dante_ui_16_9);
  impl_->cached_present_letterbox = rex::cvar::Query<bool>("present_letterbox");
  impl_->cached_low_end_effects = REXCVAR_GET(dante_low_end_effects);
  impl_->compact_particles = impl_->cached_low_end_effects && REXCVAR_GET(dante_compact_particles);
  impl_->frame_depth_post_ps_hash = 0;
  const uint64_t tex_gen = impl_->textures ? impl_->textures->Generation() : 0;
  if (tex_gen != impl_->cached_tex_gen || impl_->total_material_srbs > kMaxMaterialSrbs) {
    impl_->ClearMaterialSrbs();
    impl_->cached_tex_gen = tex_gen;
  }
}

void DrawRenderer::SetStorage(PipelineStorage* storage) { impl_->storage = storage; }

void DrawRenderer::SetPipelineCache(dl::IPipelineStateCache* cache) { impl_->pso_cache = cache; }

void DrawRenderer::Precompile(const std::vector<StoredDraw>& draws, const ShaderCache& shaders,
                              const PipelineTargets& targets, uint32_t threads,
                              const std::atomic<bool>& cancel, std::atomic<uint32_t>& done) {
  Impl& m = *impl_;
  struct Built {
    bool ready = false;  // shaders built, key derived
    PipelineKey key{};
    TranslatedShaders shaders;
    dl::RefCntAutoPtr<dl::IPipelineState> pso;
  };
  std::vector<Built> built(draws.size());
  std::mutex pending_mutex;
  std::unordered_set<PipelineKey, PipelineKeyHash> pending;
  pending.reserve(draws.size());
  RunParallel(draws.size(), threads, [&](size_t i, uint32_t) {
    const StoredPipeline& p = draws[i].pipeline;
    Built& b = built[i];
    // Records of another key derivation would need deriving again from
    // their GuestDrawState; skipped until that changes.
    bool current = p.key_version == kPipelineKeyVersion &&
                   p.modification_version == Translator::Modification::kVersion;
    if (!cancel && current &&
        shaders.Find(p.vertex_hash, p.vertex_modification, b.shaders.vertex,
                     b.shaders.vertex_info) &&
        (!p.pixel_hash || shaders.Find(p.pixel_hash, p.pixel_modification, b.shaders.pixel,
                                       b.shaders.pixel_info))) {
      // The key as Draw derives it on this device and at this resolution.
      b.ready = true;
      b.key = p.key;
      b.key.vertex_key = ShaderKey(p.vertex_hash, p.vertex_modification);
      b.key.pixel_key = p.pixel_hash ? ShaderKey(p.pixel_hash, p.pixel_modification) : 0;
      b.key.depth_format = p.key.depth_format ? targets.depth_format(p.key.depth_format - 1) : 0;
      if (p.key.depth_format) {
        float slope;
        std::memcpy(&slope, &p.key.depth_bias_slope, sizeof(float));
        float scale = (p.flags & kStoredPipelineShadowMap) ? targets.shadow_scale
                                                           : targets.frame_scale;
        slope *= xenos::kPolygonOffsetScaleSubpixelUnit * scale;
        std::memcpy(&b.key.depth_bias_slope, &slope, sizeof(float));
      }
      b.key = HostPipelineKey(b.key);
      if (!m.pipelines.count(b.key)) {
        // The global map is populated only after all workers finish. Claim
        // equivalent PSOs here, keeping driver compilation outside the lock.
        {
          std::lock_guard lock(pending_mutex);
          b.ready = pending.insert(b.key).second;
        }
        if (b.ready) b.pso = m.CreatePso(b.key, b.shaders);
      }
    }
    ++done;
  });
  uint32_t created = 0, failed = 0;
  for (Built& b : built) {
    if (!b.ready || m.pipelines.count(b.key)) continue;
    if (!b.pso) {
      ++failed;
      continue;
    }
    Pipeline& p = m.pipelines[b.key];
    p.pso = b.pso;
    m.FinishPipeline(p, b.shaders);
    ++created;
  }
#if defined(__ANDROID__)
  __android_log_print(ANDROID_LOG_INFO, "DantesNative", "PREWARM ready=%u stored=%zu failed=%u",
                      created, draws.size(), failed);
#endif
  REXLOG_INFO("NATIVE-DRAW: precompiled {} of {} stored pipelines ({} failed)", created,
              draws.size(), failed);
}

bool DrawRenderer::Draw(const rg::RegisterFile& regs, const TranslatedShaders& shaders,
                        const DrawTargets& targets, const uint8_t* base, bool log,
                        uint32_t volatile_fetch) {
  try {
    return DrawUnchecked(regs, shaders, targets, base, log, volatile_fetch);
  } catch (const std::exception& e) {
    impl_->InvalidateBoundState();
    if (++impl_->draw_failures <= 16) {
      REXLOG_WARN("NATIVE-DRAW draw failed: {} (failure {})", e.what(), impl_->draw_failures);
#if defined(__ANDROID__)
      __android_log_print(ANDROID_LOG_WARN, "DantesNative",
                          "Draw exception #%u: %s", impl_->draw_failures, e.what());
#endif
    }
  } catch (...) {
    impl_->InvalidateBoundState();
    if (++impl_->draw_failures <= 16) {
      REXLOG_WARN("NATIVE-DRAW draw failed: unknown exception (failure {})", impl_->draw_failures);
#if defined(__ANDROID__)
      __android_log_print(ANDROID_LOG_WARN, "DantesNative",
                          "Draw unknown exception #%u", impl_->draw_failures);
#endif
    }
  }
  return false;
}

bool DrawRenderer::DrawUnchecked(const rg::RegisterFile& regs, const TranslatedShaders& shaders,
                                 const DrawTargets& targets, const uint8_t* base, bool log,
                                 uint32_t volatile_fetch) {
  Impl& m = *impl_;
  if (m.shared_chunks.empty() || !shaders.vertex || !shaders.vertex_info) return false;
  if (!targets.width || !targets.height) {
    ++m.skipped_targets;
    return false;
  }

  auto initiator = regs.Get<reg::VGT_DRAW_INITIATOR>();
  uint32_t count = initiator.num_indices;
  bool indexed = initiator.source_select == xenos::SourceSelect::kDMA;
  if (!count) return false;

  // Topology; fans and quad lists become triangle lists via index rewriting.
  dl::PRIMITIVE_TOPOLOGY topology;
  bool fan = false, quads = false, points = false;
  switch (initiator.prim_type) {
    case xenos::PrimitiveType::kLineList: topology = dl::PRIMITIVE_TOPOLOGY_LINE_LIST; break;
    case xenos::PrimitiveType::kLineStrip: topology = dl::PRIMITIVE_TOPOLOGY_LINE_STRIP; break;
    case xenos::PrimitiveType::kTriangleList:
      topology = dl::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
      break;
    case xenos::PrimitiveType::kTriangleStrip:
      topology = dl::PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
      break;
    case xenos::PrimitiveType::kTriangleFan:
      topology = dl::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
      fan = true;
      break;
    case xenos::PrimitiveType::kQuadList:
      topology = dl::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
      quads = true;
      break;
    case xenos::PrimitiveType::kPointList:
      // The translated VS (kPointListAsTriangleStrip) expands each point:
      // host index = point << 2 | corner, drawn as restarted 4-vertex strips.
      topology = dl::PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
      points = true;
      break;
    default: ++m.skipped_other; return false;
  }

  // Early-outs BEFORE vertex upload, index conversion, and dynamic UBO maps:
  // 1) Both polygon faces culled -> nothing drawn.
  const bool is_polygonal = rg::draw_util::IsPrimitivePolygonal(regs);
  uint32_t cull_bits = 0;
  if (is_polygonal) {
    auto mode_cntl = regs.Get<reg::PA_SU_SC_MODE_CNTL>();
    if (mode_cntl.cull_front && mode_cntl.cull_back) {
      ++m.skipped_other;
      return false;  // both faces culled: nothing is drawn
    }
    cull_bits = (mode_cntl.cull_front ? 1u : 0u) | (mode_cntl.cull_back ? 2u : 0u) |
                (mode_cntl.face ? 4u : 0u);
  }

  // 2) Viewport & raw scissor empty checks.
  auto depth_control = rg::draw_util::GetNormalizedDepthControl(regs);
  rg::draw_util::ViewportInfo viewport;
  const float scale_x = targets.scale_x, scale_y = targets.scale_y;
  auto host_x = [&](uint32_t v) { return uint32_t(std::lround(double(v) * scale_x)); };
  auto host_y = [&](uint32_t v) { return uint32_t(std::lround(double(v) * scale_y)); };
  // Guest pixels, scaled below (the NDC transform does not depend on the scale).
  rg::draw_util::GetHostViewportInfo(regs, 1, 1, false, 16384, 16384, true, depth_control, false,
                                     true, shaders.pixel_info && shaders.pixel_info->writes_depth(),
                                     viewport);
  for (uint32_t i = 0; i < 2; ++i) {
    auto scale_axis = [&](uint32_t v) { return i ? host_y(v) : host_x(v); };
    uint32_t end = scale_axis(viewport.xy_offset[i] + viewport.xy_extent[i]);
    viewport.xy_offset[i] = scale_axis(viewport.xy_offset[i]);
    viewport.xy_extent[i] = end - viewport.xy_offset[i];
  }
  if (!viewport.xy_extent[0] || !viewport.xy_extent[1]) {
    ++m.skipped_viewport;
    return false;
  }
  rg::draw_util::Scissor scissor;
  rg::draw_util::GetScissor(regs, scissor);
  if (!scissor.extent[0] || !scissor.extent[1]) {
    ++m.skipped_scissor;
    return false;
  }

  // 3) Resolve PSO early so unused UBOs are never mapped and failed pipelines skip all uploads.
  PipelineKey key{};
  key.vertex_key = shaders.vertex_key;
  key.pixel_key = shaders.pixel_key;
  key.topology = topology;
  key.color_count = targets.color_count;
  for (uint32_t i = 0; i < targets.color_count; ++i) key.color_format[i] = targets.color_format[i];
  key.depth_format = targets.depth ? targets.depth_format : 0;
  // Only the render targets the pixel shader writes (none without one), as the SDK.
  key.color_mask = shaders.pixel_info ? rg::draw_util::GetNormalizedColorMask(
                                            regs, shaders.pixel_info->writes_color_targets())
                                      : 0;
  key.depth_enable = targets.depth && depth_control.z_enable;
  key.depth_write = targets.depth && depth_control.z_write_enable;
  key.depth_func = uint32_t(depth_control.zfunc) + 1;  // xenos -> COMPARISON_FUNCTION
  for (uint32_t i = 0; i < key.color_count; ++i) {
    static constexpr uint32_t kBlendRegs[4] = {
        rg::XE_GPU_REG_RB_BLENDCONTROL0, rg::XE_GPU_REG_RB_BLENDCONTROL1,
        rg::XE_GPU_REG_RB_BLENDCONTROL2, rg::XE_GPU_REG_RB_BLENDCONTROL3};
    uint32_t blend = regs.values[kBlendRegs[i]] & 0x1FFF1FFF;
    // 1 * src + 0 * dst for color and alpha = blending off.
    key.blend[i] = blend == 0x00010001 ? 0 : blend;
  }
  auto stencil_refmask = regs.Get<reg::RB_STENCILREFMASK>();
  if (targets.depth && depth_control.stencil_enable) {
    key.stencil_control = depth_control.value & 0xFFFFFF81u;  // stencil enable + funcs/ops
    key.stencil_masks = stencil_refmask.stencilmask | (stencil_refmask.stencilwritemask << 8);
  }
  key.cull = cull_bits;
  float unscaled_slope = 0.0f;
  if (targets.depth) {
    float slope = 0.0f, constant = 0.0f;
    rg::draw_util::GetPreferredFacePolygonOffset(regs, is_polygonal, slope, constant);
    constant *=
        regs.Get<reg::RB_DEPTH_INFO>().depth_format == xenos::DepthRenderTargetFormat::kD24S8
            ? rg::draw_util::kD3D10PolygonOffsetFactorUnorm24
            : rg::draw_util::kD3D10PolygonOffsetFactorFloat24;
    unscaled_slope = slope;
    slope *= xenos::kPolygonOffsetScaleSubpixelUnit * std::max(scale_x, scale_y);
    key.depth_bias = int32_t(std::lround(constant));
    std::memcpy(&key.depth_bias_slope, &slope, sizeof(float));
  }
  Pipeline* pipeline = nullptr;
  const PipelineKey host_key = HostPipelineKey(key);
  if (auto hit = m.pipelines.find(host_key); hit != m.pipelines.end()) {
    if (hit->second.pso) pipeline = &hit->second;
  } else {
    // The pipeline in guest terms, recorded the first time it is created.
    StoredDraw record{};
    if (m.storage) {
      StoredPipeline& p = record.pipeline;
      p.vertex_hash = shaders.vertex_hash;
      p.vertex_modification = shaders.vertex_modification;
      p.pixel_hash = shaders.pixel_info ? shaders.pixel_hash : 0;
      p.pixel_modification = shaders.pixel_info ? shaders.pixel_modification : 0;
      p.key = key;
      p.key.vertex_key = 0;
      p.key.pixel_key = 0;
      p.key.depth_format = targets.depth ? targets.guest_depth_format + 1 : 0;
      std::memcpy(&p.key.depth_bias_slope, &unscaled_slope, sizeof(float));
      p.flags = targets.shadow_map ? kStoredPipelineShadowMap : 0;
      p.key_version = kPipelineKeyVersion;
      p.modification_version = Translator::Modification::kVersion;
      GuestDrawState& g = record.state;
      uint32_t index = 0;
      for (uint32_t r = 0; r < kStoredContextRanges; ++r) {
        for (uint32_t i = 0; i < kShadowRanges[r].count; ++i) {
          g.registers[index++] = regs.values[kShadowRanges[r].reg + i];
        }
      }
      g.draw_initiator = initiator.value & 0xFFFF;
      for (uint32_t i = 0; i < targets.color_count; ++i) {
        g.color_formats[i] = targets.guest_color_format[i];
      }
      g.color_count = targets.color_count;
      g.depth_format = p.key.depth_format;
      g.flags = p.flags;
    }
    pipeline = m.CreatePipeline(host_key, shaders, m.storage ? &record : nullptr);
  }
  if (!pipeline) {
    ++m.skipped_pipeline;
    return false;
  }

  // Vertex data the shader fetches: static meshes stay in GPU-ordered shared_chunks;
  // volatile/dynamic vertices stream into the 32 MB append-only dynamic_vtx_ring (slot 4)
  // via per-draw fetch constant patching with zero RenderPass breaks and zero GPU races!
  using Clock = std::chrono::steady_clock;
  // Keep gameplay, shader compilation and frame pacing clocks untouched.
  // Sample the six per-draw diagnostic timestamps on one frame in sixteen.
  const bool measure = (m.frame & 15u) == 0;
  const auto sample_clock = [measure]() {
    return measure ? Clock::now() : Clock::time_point{};
  };
  const auto t_up0 = sample_clock();
  const bool allow_dyn_ring =
      m.dynamic_vtx_vk.mapped != nullptr && !shaders.vertex_info->memexport_eM_written();
  const uint32_t* fetch_base = &regs.values[rg::XE_GPU_REG_SHADER_CONSTANT_FETCH_00_0];
  uint32_t fetch_copy[6 * 32];
  const uint32_t* gpu_fetch = fetch_base;
  bool used_dynamic_vtx = (volatile_fetch != ~0u);
  std::string vertex_log;
  for (const auto& binding : shaders.vertex_info->vertex_bindings()) {
    uint32_t d0 = gpu_fetch[binding.fetch_constant * 2];
    uint32_t d1 = gpu_fetch[binding.fetch_constant * 2 + 1];
    uint32_t patched_addr = 0;
    if (m.UploadOrStream(base, d0 & 0xFFFFFFFCu, ((d1 >> 2) & 0xFFFFFF) * 4,
                         binding.fetch_constant == volatile_fetch, allow_dyn_ring,
                         patched_addr)) {
      used_dynamic_vtx = true;
      if (gpu_fetch == fetch_base) {
        std::memcpy(fetch_copy, fetch_base, sizeof(fetch_copy));
        gpu_fetch = fetch_copy;
      }
      fetch_copy[binding.fetch_constant * 2] = patched_addr | (d0 & 3u);
    }
    if (log) {
      vertex_log += fmt::format(" vf{}={:08X}+{}/{}", binding.fetch_constant, d0 & 0xFFFFFFFCu,
                                ((d1 >> 2) & 0xFFFFFF) * 4, binding.stride_words * 4);
    }
  }
  const auto t_ix0 = sample_clock();
  m.stage_upload_ns += uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(t_ix0 - t_up0).count());

  // Indices: guest DMA indices (byte-swapped, reset index mapped to the host
  // restart value) or generated for fans / quad lists, written to the ring.
  bool index32 = indexed && initiator.index_size == xenos::IndexFormat::kInt32;
  const uint8_t* index_src = nullptr;
  xenos::Endian index_endian = xenos::Endian::kNone;
  bool reset_enabled = false;
  uint32_t reset = 0;
  if (indexed) {
    uint32_t dma_base = regs.values[rg::XE_GPU_REG_VGT_DMA_BASE];
    index_src = guest::PhysicalPtr(base, dma_base & ~(index32 ? 3u : 1u));
    index_endian = regs.Get<reg::VGT_DMA_SIZE>().swap_mode;
    // Primitive reset only applies to strips (as in the SDK primitive processor).
    reset_enabled = regs.Get<reg::PA_SU_SC_MODE_CNTL>().multi_prim_ib_ena &&
                    (topology == dl::PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP ||
                     topology == dl::PRIMITIVE_TOPOLOGY_LINE_STRIP) &&
                    !points;
    reset = regs.Get<reg::VGT_MULTI_PRIM_IB_RESET_INDX>().reset_indx;
  }
  auto guest_index = [&](uint32_t i) -> uint32_t {
    if (index32) {
      uint32_t raw;
      std::memcpy(&raw, index_src + i * 4, 4);
      uint32_t v = xenos::GpuSwap(raw, index_endian);
      return reset_enabled && (v & 0xFFFFFF) == reset ? 0xFFFFFFFFu : v;
    }
    uint16_t raw;
    std::memcpy(&raw, index_src + i * 2, 2);
    uint32_t v = index_endian == xenos::Endian::k8in16 ? uint16_t((raw << 8) | (raw >> 8)) : raw;
    return reset_enabled && v == (reset & 0xFFFF) ? 0xFFFFu : v;
  };
  if ((points || fan || quads) &&
      uint64_t(count) * (points ? 20 : fan ? 12 : 6) > kIndexRingSize) {
    return false;
  }
  static constexpr std::array<uint64_t, 3> kUiVertexShaders = {
      0xC40DC095B70946ACull, 0x2ED7EB623067A9D5ull, 0x3BF4A4C9E3389AA3ull};
  const uint64_t vertex_ucode_hash = shaders.vertex_info->ucode_data_hash();
  const bool is_ui_vs =
      std::find(kUiVertexShaders.begin(), kUiVertexShaders.end(), vertex_ucode_hash) !=
      kUiVertexShaders.end();
  const bool ui_shader = m.cached_ui_16_9 && is_ui_vs;

  // Opt-in low-end Mali particle thinning: halves overdraw ONLY on mathematically
  // verified independent dynamic translucent billboard batches (never static 3D meshes,
  // never characters/robes/water, never UI/HUD/video).
  const bool eligible_particle_thin =
      m.cached_low_end_effects && targets.color_count == 1 && targets.depth != nullptr &&
      key.depth_enable && !key.depth_write && key.blend[0] != 0 && !is_ui_vs &&
      (used_dynamic_vtx || points || quads);

  auto is_independent_quad_array = [&]() -> bool {
    if (!indexed || fan || quads || points || topology != dl::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST ||
        count < 72u || (count % 6u) != 0u) {
      return false;
    }
    uint32_t prev_verts[4] = {};
    uint32_t prev_n = 0;
    for (uint32_t q = 0; q < 4u; ++q) {
      uint32_t uniq[6] = {};
      uint32_t n_uniq = 0;
      for (uint32_t k = 0; k < 6u; ++k) {
        const uint32_t v = guest_index(q * 6u + k);
        bool seen = false;
        for (uint32_t j = 0; j < n_uniq; ++j) {
          if (uniq[j] == v) {
            seen = true;
            break;
          }
        }
        if (!seen) uniq[n_uniq++] = v;
      }
      if (n_uniq < 3u || n_uniq > 4u) return false;
      if (q > 0u) {
        for (uint32_t a = 0; a < n_uniq; ++a) {
          for (uint32_t b = 0; b < prev_n; ++b) {
            if (uniq[a] == prev_verts[b]) return false;  // connected 3D mesh, NOT particle quads
          }
        }
      }
      prev_n = n_uniq;
      for (uint32_t a = 0; a < n_uniq; ++a) prev_verts[a] = uniq[a];
    }
    return true;
  };

  std::vector<uint32_t>& indices = m.index_gen_scratch;
  indices.clear();
  uint32_t index_count = 0;
  uint32_t point_index_load_address = 0;
  xenos::Endian point_index_endian = xenos::Endian::kNone;
  if (points) {
    const uint32_t step = (eligible_particle_thin && count >= 16u)
                              ? (m.compact_particles && count >= 128u ? 4u : 2u) : 1u;
    if (step > 1u) ++m.particles_thinned_draws;
    indices.reserve(size_t((count + step - 1u) / step) * 5);
    bool first = true;
    for (uint32_t i = 0; i < count; i += step) {
      if (!first) indices.push_back(0xFFFFFFFFu);
      first = false;
      indices.insert(indices.end(), {i << 2, (i << 2) | 1, (i << 2) | 2, (i << 2) | 3});
    }
    if (indexed) {
      uint32_t dma_base = regs.values[rg::XE_GPU_REG_VGT_DMA_BASE];
      uint32_t index_bytes = index32 ? 4 : 2;
      point_index_load_address = dma_base & ~(index_bytes - 1);
      point_index_endian = index_endian;
      if (!index32 && point_index_endian != xenos::Endian::kNone &&
          point_index_endian != xenos::Endian::k8in16) {
        point_index_endian = point_index_endian == xenos::Endian::k8in32 ? xenos::Endian::k8in16
                                                                         : xenos::Endian::kNone;
      }
      uint32_t patched_pt = 0;
      if (m.UploadOrStream(base, point_index_load_address, count * index_bytes, true,
                           allow_dyn_ring, patched_pt)) {
        point_index_load_address = patched_pt;
      }
    }
    index32 = true;
  } else if (fan || quads) {
    auto vertex = [&](uint32_t i) { return indexed ? guest_index(i) : i; };
    if (fan) {
      for (uint32_t i = 2; i < count; ++i) {
        indices.insert(indices.end(), {vertex(0), vertex(i - 1), vertex(i)});
      }
    } else {
      const uint32_t q_step = (eligible_particle_thin && count >= 32u)
                                  ? (m.compact_particles && count >= 512u ? 16u : 8u) : 4u;
      if (q_step > 4u) ++m.particles_thinned_draws;
      for (uint32_t q = 0; q + 3 < count; q += q_step) {
        indices.insert(indices.end(), {vertex(q), vertex(q + 1), vertex(q + 2), vertex(q),
                                       vertex(q + 2), vertex(q + 3)});
      }
    }
    index32 = true;
  } else if (eligible_particle_thin && is_independent_quad_array()) {
    const uint32_t stride = m.compact_particles && count >= 768u ? 24u : 12u;
    indices.reserve((count / stride + 1u) * 6u);
    for (uint32_t q = 0; q + 5u < count; q += stride) {
      for (uint32_t k = 0; k < 6u; ++k) indices.push_back(guest_index(q + k));
    }
    index32 = true;
    ++m.particles_thinned_draws;
  }
  uint32_t index_offset = 0;
  dl::VALUE_TYPE index_type = index32 ? dl::VT_UINT32 : dl::VT_UINT16;
  if (!indices.empty() || indexed) {
    uint32_t stride = index32 ? 4 : 2;
    index_count = indices.empty() ? count : uint32_t(indices.size());
    uint32_t bytes = index_count * stride;
    if (bytes > kIndexRingSize) return false;
    if (m.index_ring_offset + bytes > kIndexRingSize) m.index_ring_offset = 0;
    index_offset = m.index_ring_offset;
    uint8_t* dst_idx = nullptr;
    if (m.index_vk.mapped) {
      // Zero-copy direct write into persistently-mapped HOST_COHERENT index ring:
      // eliminates staging copy, vkCmdCopyBuffer, and ~450 RenderPass breaks per frame!
      dst_idx = m.index_vk.mapped + index_offset;
    } else {
      m.index_scratch.resize(bytes);
      dst_idx = m.index_scratch.data();
    }
    if (!indices.empty()) {
      std::memcpy(dst_idx, indices.data(), bytes);
    } else if (index32) {
      ConvertIndices32(index_src, count, index_endian, reset_enabled, reset,
                       reinterpret_cast<uint32_t*>(dst_idx));
    } else {
      ConvertIndices16(index_src, count, index_endian == xenos::Endian::k8in16, reset_enabled,
                       uint16_t(reset), reinterpret_cast<uint16_t*>(dst_idx));
    }
    if (!m.index_vk.mapped) {
      m.context->UpdateBuffer(m.index_ring, index_offset, bytes, m.index_scratch.data(),
                              dl::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    }
    m.index_ring_offset = (index_offset + bytes + 3) & ~3u;
  }
  const auto t_ix1 = sample_clock();
  m.stage_index_ns += uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(t_ix1 - t_ix0).count());

  // Constants (SDK Vulkan backend layout): always Map(MAP_DISCARD) every dynamic UBO
  // that this pipeline actually binds, skipping UBOs not declared in the pipeline's SPIR-V.
  auto write_float_constants = [&](dl::IBuffer* buffer, const std::vector<FloatCopySpan>& spans,
                                   uint32_t first_register) {
    dl::MapHelper<uint8_t> map(m.context, buffer, dl::MAP_WRITE, dl::MAP_FLAG_DISCARD);
    uint8_t* out = map;
    const auto* src = reinterpret_cast<const uint8_t*>(&regs.values[first_register]);
    for (const auto& span : spans) {
      if (span.bytes == 16) {
        std::memcpy(out, src + span.offset, 16);
      } else {
        std::memcpy(out, src + span.offset, span.bytes);
      }
      out += span.bytes;
    }
  };
  if (pipeline->uses_float_vs) {
    write_float_constants(m.float_vertex, pipeline->float_vs, rg::XE_GPU_REG_SHADER_CONSTANT_000_X);
  }
  if (pipeline->uses_float_ps && shaders.pixel_info) {
    write_float_constants(m.float_pixel, pipeline->float_ps, rg::XE_GPU_REG_SHADER_CONSTANT_256_X);
  }
  if (pipeline->uses_bool_loop) {
    dl::MapHelper<uint8_t> map(m.context, m.bool_loop, dl::MAP_WRITE, dl::MAP_FLAG_DISCARD);
    std::memcpy(map, &regs.values[rg::XE_GPU_REG_SHADER_CONSTANT_BOOL_000_031], (8 + 32) * 4);
  }
  if (pipeline->uses_fetch) {
    dl::MapHelper<uint8_t> map(m.context, m.fetch, dl::MAP_WRITE, dl::MAP_FLAG_DISCARD);
    std::memcpy(map, gpu_fetch, sizeof(fetch_copy));
  }

  // Uploaded after the textures are bound (textures_resolution_scaled).
  Translator::SystemConstants sc;
  std::memset(&sc, 0, sizeof(sc));
  // Stock ReXGlue v0.10.0 SystemConstants runs at 1x native draw scale without
  // dynamic resolution_scale_x/y fields.
  (void)targets;
  uint32_t signs_ready = 0, signed_textures = 0;
  if (pipeline->uses_system_constants) {
    auto vte = regs.Get<reg::PA_CL_VTE_CNTL>();
    auto colorcontrol = regs.Get<reg::RB_COLORCONTROL>();
    uint32_t flags = 0;
    if (vte.vtx_xy_fmt) flags |= Translator::kSysFlag_XYDividedByW;
    if (vte.vtx_z_fmt) flags |= Translator::kSysFlag_ZDividedByW;
    if (vte.vtx_w0_fmt) flags |= Translator::kSysFlag_WNotReciprocal;
    if (!points && (topology == dl::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST ||
                    topology == dl::PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP)) {
      flags |= Translator::kSysFlag_PrimitivePolygonal;
    }
    if (points && indexed) {
      flags |= Translator::kSysFlag_ComputeOrPrimitiveVertexIndexLoad;
      if (initiator.index_size == xenos::IndexFormat::kInt32) {
        flags |= Translator::kSysFlag_ComputeOrPrimitiveVertexIndexLoad32Bit;
      }
    }
    if (rg::draw_util::IsPrimitiveLine(regs)) flags |= Translator::kSysFlag_PrimitiveLine;
    if (regs.Get<reg::RB_DEPTH_INFO>().depth_format == xenos::DepthRenderTargetFormat::kD24FS8) {
      flags |= Translator::kSysFlag_DepthFloat24;
    }
    auto alpha_func =
        colorcontrol.alpha_test_enable ? colorcontrol.alpha_func : xenos::CompareFunction::kAlways;
    flags |= uint32_t(alpha_func) << Translator::kSysFlag_AlphaPassIfLess_Shift;
    for (uint32_t i = 0; i < 4; ++i) {
      auto info = regs.Get<reg::RB_COLOR_INFO>(reg::RB_COLOR_INFO::rt_register_indices[i]);
      if (info.color_format == xenos::ColorRenderTargetFormat::k_8_8_8_8_GAMMA) {
        flags |= Translator::kSysFlag_ConvertColor0ToGamma << i;
      }
      float scale;
      int32_t bias = info.color_exp_bias;
      uint32_t bits = 0x3F800000u + uint32_t(bias << 23);
      std::memcpy(&scale, &bits, 4);
      sc.color_exp_bias[i] = scale;
    }
    sc.flags = flags;
    // Indices are swapped on upload, except guest indices points load in the VS.
    sc.vertex_index_endian = point_index_endian;
    sc.vertex_index_load_address = point_index_load_address;
    if (points) {
      auto minmax = regs.Get<reg::PA_SU_POINT_MINMAX>();
      auto size = regs.Get<reg::PA_SU_POINT_SIZE>();
      sc.point_vertex_diameter_min = float(minmax.min_size) * (2.0f / 16.0f);
      sc.point_vertex_diameter_max = float(minmax.max_size) * (2.0f / 16.0f);
      sc.point_constant_diameter[0] = float(size.width) * (2.0f / 16.0f);
      sc.point_constant_diameter[1] = float(size.height) * (2.0f / 16.0f);
      sc.point_screen_diameter_to_ndc_radius[0] = scale_x / std::max(viewport.xy_extent[0], 1u);
      sc.point_screen_diameter_to_ndc_radius[1] = scale_y / std::max(viewport.xy_extent[1], 1u);
    }
    sc.vertex_base_index = int32_t(regs.values[rg::XE_GPU_REG_VGT_INDX_OFFSET]);
    sc.vertex_index_min = regs.values[rg::XE_GPU_REG_VGT_MIN_VTX_INDX];
    sc.vertex_index_max = regs.values[rg::XE_GPU_REG_VGT_MAX_VTX_INDX];
    for (uint32_t i = 0; i < 3; ++i) {
      sc.ndc_scale[i] = viewport.ndc_scale[i];
      sc.ndc_offset[i] = viewport.ndc_offset[i];
    }
    // DiligentCore flips Vulkan Y with a negative viewport height; undo it.
    sc.ndc_scale[1] = -sc.ndc_scale[1];
    sc.ndc_offset[1] = -sc.ndc_offset[1];
    std::memcpy(&sc.alpha_test_reference, &regs.values[rg::XE_GPU_REG_RB_ALPHA_REF], 4);
    sc.alpha_to_mask =
        colorcontrol.alpha_to_mask_enable ? (colorcontrol.value >> 24) | (1u << 8) : 0;
    // Post-swizzle signs (incl. gamma) of every fetch constant a shader samples.
    uint32_t used = pipeline->translated_fetch_mask;
    signs_ready = used;
    while (used) {
      uint32_t fc = uint32_t(__builtin_ctz(used));
      used &= used - 1;
      rex::graphics::xenos::xe_gpu_texture_fetch_t fetch;
      std::memcpy(&fetch, &regs.values[rg::XE_GPU_REG_SHADER_CONSTANT_FETCH_00_0 + fc * 6],
                  sizeof(fetch));
      uint8_t signs = rg::texture_util::SwizzleSigns(fetch);
      if (rg::texture_util::IsAnySignSigned(signs)) signed_textures |= 1u << fc;
      sc.texture_swizzled_signs[fc >> 2] |= uint32_t(signs) << (8 * (fc & 3));
      // Unsigned normalized fixed-point fetches round to 16 fractional bits like Xenos filtering.
      if (!fetch.num_format && !signs && IsFixedPointTextureFormat(fetch.format)) {
        sc.textures_round_normalized |= 1u << fc;
      }
    }
  }

  // Textures and samplers of this draw -> resolve into per-material MUTABLE SRB cache.
  const auto t_tx0 = sample_clock();
  std::string texture_log;
  // Video frames (VP6 decoded to Y/U/V k_8 planes, drawn full screen): 16:9
  // content that must not be widened by an anamorphic (ultrawide) scale.
  uint32_t video_planes = 0;
  bool video_luma = false;
#if defined(__ANDROID__)
  bool bound_movie = false, screen_texture = false;
#endif
  MaterialKey mat_key{};
  uint64_t mat_h = 0xCBF29CE484222325ull;
  auto push_obj = [&](const void* ptr) {
    if (mat_key.count < MaterialKey::kMaxObjs) {
      mat_key.objs[mat_key.count] = ptr;
    }
    ++mat_key.count;
    uint64_t v = uint64_t(reinterpret_cast<uintptr_t>(ptr));
    mat_h ^= v;
    mat_h *= 0x100000001B3ull;
  };
  dl::ITextureView* resolved_views[MaterialKey::kMaxObjs];
  dl::ISampler* resolved_samplers[MaterialKey::kMaxObjs];
  uint32_t n_views = 0, n_samplers = 0;
  const bool use_overflow =
      (pipeline->textures.size() + pipeline->samplers.size()) > MaterialKey::kMaxObjs;
  if (use_overflow) {
    m.overflow_views.clear();
    m.overflow_views.reserve(pipeline->textures.size());
    m.overflow_samplers.clear();
    m.overflow_samplers.reserve(pipeline->samplers.size());
  }

  for (const TextureSlotDesc& t : pipeline->textures) {
    const uint32_t* fetch = fetch_base + (t.fetch_constant & 31) * 6;
    char source = '-';
    // The signed binding (_s) is ONLY sampled by SPIR-V when at least one swizzled
    // component has kSigned; otherwise skip the duplicate lookup and bind dummy directly.
    xenos::xe_gpu_texture_fetch_t fetch_constant;
    std::memcpy(&fetch_constant, fetch, sizeof(fetch_constant));
    const uint32_t bit = 1u << (t.fetch_constant & 31);
    const bool want_signed = t.is_signed &&
        ((signs_ready & bit) ? (signed_textures & bit) != 0 :
         rg::texture_util::IsAnySignSigned(rg::texture_util::SwizzleSigns(fetch_constant)));
    dl::ITexture* dummy = t.dimension == '3'   ? m.dummy_3d.RawPtr()
                          : t.dimension == 'c' ? m.dummy_cube.RawPtr()
                                               : m.dummy_2d.RawPtr();
    dl::ITextureView* view = nullptr;
    if (!t.is_signed || want_signed) {
      view = t.dimension == '3'   ? m.textures->GetView3D(fetch, base, m.frame, &source, want_signed)
             : t.dimension == 'c' ? m.textures->GetViewCube(fetch, base, m.frame, &source, want_signed)
                                  : m.textures->GetView2D(fetch, base, m.frame, &source, want_signed);
    }
    if (log) {
      texture_log += fmt::format(" t{}{}={:08X}:{}x{}:f{}{}", t.fetch_constant,
                                 t.is_signed ? (want_signed ? "s" : "s~") : "",
                                 fetch[1] & 0xFFFFF000u, (fetch[2] & 0x1FFF) + 1,
                                 ((fetch[2] >> 13) & 0x1FFF) + 1, fetch[1] & 0x3F, source);
    }
    // 3D fetches also get a 2D (stacked) binding; the shader picks one by the
    // fetch constant's dimension, so the other one is unused.
    bool unused_binding =
        (t.is_signed && !want_signed) ||
        (t.dimension == '3') != (fetch_constant.dimension == xenos::DataDimension::k3D);
    if (!view && !unused_binding && m.missing_textures.size() < 64 &&
        m.missing_textures.insert((uint64_t(fetch[1]) << 32) | fetch[2]).second) {
      REXLOG_INFO(
          "NATIVE-TEX no texture for fetch {} ({}): {:08X} {:08X} {:08X} {:08X} {:08X} {:08X}",
          t.fetch_constant, t.dimension, fetch[0], fetch[1], fetch[2], fetch[3], fetch[4],
          fetch[5]);
    }
#if defined(__ANDROID__)
    if (!unused_binding && !t.is_signed && t.stage == dl::SHADER_TYPE_PIXEL &&
        count >= 3 && count <= 384 && view && dantes::menu::IsLuma(fetch_constant) &&
        (count <= 96 || (shaders.pixel_info && !shaders.pixel_info->memexport_eM_written()))) {
      bool video = count <= 12 && source == 'U';
      if (!video) {
        for (const auto& b : pipeline->textures) {
          if (b.is_signed || b.stage != dl::SHADER_TYPE_PIXEL || b.fetch_constant >= 32) continue;
          xenos::xe_gpu_texture_fetch_t other;
          std::memcpy(&other, fetch_base + b.fetch_constant * 6, sizeof(other));
          if (dantes::menu::IsChroma(other)) { video = true; break; }
        }
      }
      if (video && dantes::menu::ShouldOmit(m.menu_smoke, fetch_constant,
                                             guest::PhysicalPtr(base, 0))) return true;
      // Same accepted luma/chroma pairing as the decoder. Interleaved UV
      // and 8_A/8_B aliases never reach the legacy three k_8 plane count.
      bound_movie |= video;
    }
    if (m.flat_content_scale < 1.0f && is_ui_vs && view && !unused_binding &&
        !t.is_signed && t.stage == dl::SHADER_TYPE_PIXEL &&
        fetch_constant.dimension == xenos::DataDimension::k2DOrStacked &&
        !fetch_constant.stacked && fetch_constant.size_2d.width == 1279 &&
        fetch_constant.size_2d.height == 719) {
      screen_texture = true;
    }
#endif
    if (fetch_constant.format == xenos::TextureFormat::k_8 && !t.is_signed) {
      ++video_planes;
      video_luma |= fetch_constant.size_2d.width + 1 >= 640;
    }
    if (view && source == 'R' && (scale_x != 1.0f || scale_y != 1.0f)) {
      sc.textures_resolution_scaled |= 1u << (t.fetch_constant & 31);
    }
    if (view && source == 'R' && count <= 6u && !key.depth_enable && !is_ui_vs &&
        shaders.pixel_info &&
        (fetch_constant.format == xenos::TextureFormat::k_24_8 ||
         fetch_constant.format == xenos::TextureFormat::k_24_8_FLOAT)) {
      m.frame_depth_post_ps_hash = shaders.pixel_info->ucode_data_hash();
    }
    dl::ITextureView* final_view =
        view ? view : dummy->GetDefaultView(dl::TEXTURE_VIEW_SHADER_RESOURCE);
    if (use_overflow) {
      m.overflow_views.push_back(final_view);
    } else if (n_views < MaterialKey::kMaxObjs) {
      resolved_views[n_views] = final_view;
    }
    ++n_views;
    push_obj(final_view);
  }
  for (const SamplerSlotDesc& s : pipeline->samplers) {
    const uint32_t* fetch = fetch_base + (s.fetch_constant & 31) * 6;
    dl::ISampler* sampler = m.textures->GetSampler(fetch, s.mag, s.min, s.mip, s.aniso);
    dl::ISampler* final_sampler = sampler ? sampler : m.dummy_sampler.RawPtr();
    if (use_overflow) {
      m.overflow_samplers.push_back(final_sampler);
    } else if (n_samplers < MaterialKey::kMaxObjs) {
      resolved_samplers[n_samplers] = final_sampler;
    }
    ++n_samplers;
    push_obj(final_sampler);
  }
  mat_key.hash = mat_h;
  const auto t_vk0 = sample_clock();
  m.stage_texture_ns += uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(t_vk0 - t_tx0).count());

  // If TextureCache evicted any view during this draw, drop cached SRBs cleanly first.
  const uint64_t cur_tex_gen = m.textures->Generation();
  if (cur_tex_gen != m.cached_tex_gen) {
    m.ClearMaterialSrbs();
    m.cached_tex_gen = cur_tex_gen;
  }

  dl::IShaderResourceBinding* active_srb = pipeline->default_srb.RawPtr();
  dl::RefCntAutoPtr<dl::IShaderResourceBinding> temp_srb;
  if (mat_key.count > 0) {
    if (mat_key.count <= MaterialKey::kMaxObjs) {
      auto mat_it = pipeline->material_srbs.find(mat_key);
      if (mat_it != pipeline->material_srbs.end()) {
        active_srb = mat_it->second.RawPtr();
        ++m.mat_srb_hits;
      } else {
        dl::RefCntAutoPtr<dl::IShaderResourceBinding> new_srb;
        pipeline->pso->CreateShaderResourceBinding(&new_srb, true);
        if (new_srb) {
          m.BindCommonBuffers(new_srb, dl::SHADER_TYPE_VERTEX, nullptr);
          if (pipeline->has_pixel_stage) {
            m.BindCommonBuffers(new_srb, dl::SHADER_TYPE_PIXEL, nullptr);
          }
          for (uint32_t i = 0; i < n_views; ++i) {
            const auto& td = pipeline->textures[i];
            if (auto* var = new_srb->GetVariableByName(td.stage, td.name.c_str())) {
              var->Set(resolved_views[i]);
            }
          }
          for (uint32_t i = 0; i < n_samplers; ++i) {
            const auto& sd = pipeline->samplers[i];
            if (auto* var = new_srb->GetVariableByName(sd.stage, sd.name.c_str())) {
              var->Set(resolved_samplers[i]);
            }
          }
          active_srb = new_srb.RawPtr();
          pipeline->material_srbs.emplace(mat_key, std::move(new_srb));
          ++m.total_material_srbs;
          ++m.mat_srb_misses;
        }
      }
    } else {
      // Extreme fallback (>96 combined textures+samplers): one-shot SRB with full bindings.
      pipeline->pso->CreateShaderResourceBinding(&temp_srb, true);
      if (temp_srb) {
        m.BindCommonBuffers(temp_srb, dl::SHADER_TYPE_VERTEX, nullptr);
        if (pipeline->has_pixel_stage) {
          m.BindCommonBuffers(temp_srb, dl::SHADER_TYPE_PIXEL, nullptr);
        }
        for (size_t i = 0; i < m.overflow_views.size() && i < pipeline->textures.size(); ++i) {
          const auto& td = pipeline->textures[i];
          if (auto* var = temp_srb->GetVariableByName(td.stage, td.name.c_str())) {
            var->Set(m.overflow_views[i]);
          }
        }
        for (size_t i = 0; i < m.overflow_samplers.size() && i < pipeline->samplers.size(); ++i) {
          const auto& sd = pipeline->samplers[i];
          if (auto* var = temp_srb->GetVariableByName(sd.stage, sd.name.c_str())) {
            var->Set(m.overflow_samplers[i]);
          }
        }
        active_srb = temp_srb.RawPtr();
      }
    }
  }
  if (pipeline->uses_system_constants) {
    dl::MapHelper<Translator::SystemConstants> map(m.context, m.system_constants, dl::MAP_WRITE,
                                                   dl::MAP_FLAG_DISCARD);
    *map = sc;
  }

  dl::ITextureView* rtvs[4] = {};
  for (uint32_t i = 0; i < targets.color_count; ++i) rtvs[i] = targets.color[i];
  bool rts_match = m.bound_rt_valid && m.bound_color_count == targets.color_count &&
                   m.bound_dsv == targets.depth;
  if (rts_match) {
    for (uint32_t i = 0; i < targets.color_count; ++i) {
      if (m.bound_rtvs[i] != rtvs[i]) {
        rts_match = false;
        break;
      }
    }
  }
  if (!rts_match) {
    m.raster_valid = false;
    m.bound_pso = nullptr;
    m.bound_blend_valid = false;
    m.bound_stencil_valid = false;
    m.bound_index_ring = false;
    m.context->SetRenderTargets(targets.color_count, rtvs, targets.depth,
                                dl::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    m.bound_rt_valid = true;
    m.bound_color_count = targets.color_count;
    for (uint32_t i = 0; i < 4; ++i) m.bound_rtvs[i] = (i < targets.color_count) ? rtvs[i] : nullptr;
    m.bound_dsv = targets.depth;
  }
  dl::Viewport vp;
  vp.TopLeftX = float(viewport.xy_offset[0]);
  vp.TopLeftY = float(viewport.xy_offset[1]);
  vp.Width = float(viewport.xy_extent[0]);
  vp.Height = float(viewport.xy_extent[1]);
  vp.MinDepth = viewport.z_min;
  vp.MaxDepth = viewport.z_max;
  const bool ui_squeeze_x = scale_x > scale_y && ui_shader;
#if defined(__ANDROID__)
  // Match FrontMenuTouch's centered 16:9 region. Do not resize render targets,
  // light buffers, shadows or 3D geometry for the sake of the UI.
  const float vertical_scale = m.flat_content_scale;
  const bool main_target = !targets.shadow_map && targets.width == 1280 &&
                           targets.height == 720 && targets.color_count != 0;
  const bool movie = bound_movie || (video_planes >= 3 && video_luma);
  const bool vertical_flat = vertical_scale < 1.0f && main_target && (is_ui_vs || movie);
  if (vertical_scale < 1.0f) {
    m.flat_mask.has_centered_layer |= vertical_flat;
    if (vertical_flat) {
      const bool full_rect = scissor.offset[0] == 0 && scissor.offset[1] == 0 &&
          scissor.extent[0] >= targets.width && scissor.extent[1] >= targets.height &&
          vp.Width >= float(host_x(targets.width)) && vp.Height >= float(host_y(targets.height));
      // Do not gate movie detection on the inherited z-write bit. A paused
      // world can still submit hundreds of depth draws behind the backdrop.
      m.flat_mask.ObserveBackdrop(movie, is_ui_vs, screen_texture, full_rect,
                                  key.depth_enable, count);
    }
    // HUD draws during gameplay must never crop the world above or below them.
    // Shadow and auxiliary passes can continue behind a paused 16:9 menu.
    if (!vertical_flat && !targets.shadow_map && targets.width == 1280 &&
        targets.height == 720 && key.depth_enable && key.depth_write) {
      m.flat_mask.has_world_geometry = true;
      ++m.flat_mask.world_depth_draws;
    }
  }
#else
  constexpr bool vertical_flat = false;
  constexpr float vertical_scale = 1.0f;
#endif
  const bool ui_squeeze_y = vertical_flat || (scale_x < scale_y && ui_shader && !StandardDefinitionMode());
  const float ui_center_x = 0.5f * float(host_x(targets.width));
  const float ui_factor_x = scale_y / scale_x;
  const float ui_center_y = 0.5f * float(host_y(targets.height));
  const float ui_factor_y = vertical_flat ? vertical_scale : scale_x / scale_y;
  if (ui_squeeze_x) {
    vp.TopLeftX = ui_center_x + (vp.TopLeftX - ui_center_x) * ui_factor_x;
    vp.Width *= ui_factor_x;
  } else if (ui_squeeze_y) {
    vp.TopLeftY = ui_center_y + (vp.TopLeftY - ui_center_y) * ui_factor_y;
    vp.Height *= ui_factor_y;
  } else if (video_planes >= 3 && video_luma && scale_x != scale_y && m.cached_present_letterbox) {
    // Squeeze around the render target's centre back to the 16:9 shape only when
    // letterboxing is enabled; fullscreen mode fills edge-to-edge without black bars.
    if (scale_x > scale_y) {
      float squeeze = scale_y / scale_x;
      float center = 0.5f * float(host_x(targets.width));
      vp.TopLeftX = center + (vp.TopLeftX - center) * squeeze;
      vp.Width *= squeeze;
    } else {
      float squeeze = scale_x / scale_y;
      float center = 0.5f * float(host_y(targets.height));
      vp.TopLeftY = center + (vp.TopLeftY - center) * squeeze;
      vp.Height *= squeeze;
    }
  }
  if (video_planes >= 3 && video_luma) {
    m.frame_video_drawn = true;
  }
  const uint32_t host_width = host_x(targets.width), host_height = host_y(targets.height);
  dl::Rect rect{int32_t(host_x(scissor.offset[0])), int32_t(host_y(scissor.offset[1])),
                int32_t(std::min(host_x(scissor.offset[0] + scissor.extent[0]), host_width)),
                int32_t(std::min(host_y(scissor.offset[1] + scissor.extent[1]), host_height))};
  if (ui_squeeze_x) {
    rect.left = int32_t(std::floor(ui_center_x + (float(rect.left) - ui_center_x) * ui_factor_x));
    rect.right = int32_t(std::ceil(ui_center_x + (float(rect.right) - ui_center_x) * ui_factor_x));
  } else if (ui_squeeze_y) {
    rect.top = int32_t(std::floor(ui_center_y + (float(rect.top) - ui_center_y) * ui_factor_y));
    rect.bottom = int32_t(std::ceil(ui_center_y + (float(rect.bottom) - ui_center_y) * ui_factor_y));
  }
  if (rect.right <= rect.left || rect.bottom <= rect.top) {
    ++m.skipped_scissor;
    return false;
  }
  const bool same_target = m.raster_valid && m.last_width == host_width &&
                           m.last_height == host_height && rts_match;
  if (!same_target || std::memcmp(&m.last_viewport, &vp, sizeof(vp))) {
    m.context->SetViewports(1, &vp, host_width, host_height);
    m.last_viewport = vp;
  } else {
    ++m.viewport_reuses;
  }
  if (!same_target || std::memcmp(&m.last_scissor, &rect, sizeof(rect))) {
    m.context->SetScissorRects(1, &rect, host_width, host_height);
    m.last_scissor = rect;
  } else {
    ++m.scissor_reuses;
  }
  m.last_width = host_width;
  m.last_height = host_height;
  m.raster_valid = true;
  if (m.bound_pso != pipeline->pso.RawPtr()) {
    m.context->SetPipelineState(pipeline->pso);
    m.bound_pso = pipeline->pso.RawPtr();
  }
  if (key.stencil_control && (!m.bound_stencil_valid || m.bound_stencil_ref != stencil_refmask.stencilref)) {
    m.context->SetStencilRef(stencil_refmask.stencilref);
    m.bound_stencil_ref = stencil_refmask.stencilref;
    m.bound_stencil_valid = true;
  }
  float blend_constant[4];
  std::memcpy(blend_constant, &regs.values[rg::XE_GPU_REG_RB_BLEND_RED], sizeof(blend_constant));
  if (!m.bound_blend_valid || std::memcmp(m.bound_blend, blend_constant, sizeof(blend_constant)) != 0) {
    m.context->SetBlendFactors(blend_constant);
    std::memcpy(m.bound_blend, blend_constant, sizeof(blend_constant));
    m.bound_blend_valid = true;
  }
  m.context->CommitShaderResources(active_srb, dl::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

  if (index_count) {
    // Keep the Vulkan binding stable. The ring is 4-byte aligned and each draw
    // selects the same byte range via firstIndex, including after wraparound.
    if (!m.bound_index_ring || !m.index_vk.mapped) {
      m.context->SetIndexBuffer(m.index_ring, 0,
                                m.index_vk.mapped ? dl::RESOURCE_STATE_TRANSITION_MODE_NONE
                                                  : dl::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
      m.bound_index_ring = (m.index_vk.mapped != nullptr);
    }
    dl::DrawIndexedAttribs attribs;
    attribs.NumIndices = index_count;
    attribs.IndexType = index_type;
    attribs.FirstIndexLocation = index_offset / (index32 ? 4u : 2u);
    m.context->DrawIndexed(attribs);
  } else {
    dl::DrawAttribs attribs;
    attribs.NumVertices = count;
    m.context->Draw(attribs);
  }
  m.stage_vk_draw_ns += uint64_t(
      std::chrono::duration_cast<std::chrono::nanoseconds>(sample_clock() - t_vk0).count());
  ++m.draws;
  if (log) {
    REXLOG_INFO(
        "NATIVE-DRAW prim={} count={} {} idx={} vp=({},{} {}x{} z {:.3f}..{:.3f}) "
        "ndc=({:.4f},{:.4f},{:.4f})+({:.4f},{:.4f},{:.4f}) scissor=({},{})-({},{}) rt={}x{} "
        "colors={} depth={} zfunc={} ztest={} mask={:04X} blend={:08X} vs={:016X} ps={:016X}{}{}",
        uint32_t(initiator.prim_type), count, indexed ? "dma" : "auto", index_count,
        viewport.xy_offset[0], viewport.xy_offset[1], viewport.xy_extent[0], viewport.xy_extent[1],
        viewport.z_min, viewport.z_max, viewport.ndc_scale[0], viewport.ndc_scale[1],
        viewport.ndc_scale[2], viewport.ndc_offset[0], viewport.ndc_offset[1],
        viewport.ndc_offset[2], rect.left, rect.top, rect.right, rect.bottom, targets.width,
        targets.height, targets.color_count, targets.depth != nullptr, key.depth_func,
        key.depth_enable, key.color_mask, key.blend[0], shaders.vertex_info->ucode_data_hash(),
        shaders.pixel_info ? shaders.pixel_info->ucode_data_hash() : 0, vertex_log, texture_log);
  }
  return true;
}

DrawRenderer::Counts DrawRenderer::GetCounts() const {
  return {impl_->pipelines.size(), impl_->uploaded.size(), impl_->missing_textures.size()};
}

DrawRenderer::StageTimersNs DrawRenderer::TakeStageTimersNs() {
  StageTimersNs out{impl_->stage_upload_ns, impl_->stage_index_ns, impl_->stage_texture_ns,
                    impl_->stage_vk_draw_ns};
  impl_->stage_upload_ns = impl_->stage_index_ns = impl_->stage_texture_ns =
      impl_->stage_vk_draw_ns = 0;
  return out;
}

DrawRenderer::FrameCompileStats DrawRenderer::TakeFrameCompileStats() noexcept {
  FrameCompileStats out{impl_->frame_pso_created, impl_->frame_pso_us};
  impl_->frame_pso_created = 0;
  impl_->frame_pso_us = 0;
  return out;
}

void DrawRenderer::LogStats() {
  REXLOG_INFO(
      "NATIVE-DRAW draws={} pipelines={} pipeline_failures={} skipped: other={} "
      "targets={} viewport={} scissor={} pipeline={} uploaded={} KB",
      impl_->draws, impl_->pipelines.size(), impl_->pipeline_failures, impl_->skipped_other,
      impl_->skipped_targets, impl_->skipped_viewport, impl_->skipped_scissor,
      impl_->skipped_pipeline, impl_->uploaded_bytes / 1024);
}

float DrawRenderer::ConsumeFlatScale(bool repeat) noexcept {
#if defined(__ANDROID__)
  return impl_->flat_mask.Consume(impl_->flat_content_scale, repeat);
#else
  return 1.0f;
#endif
}

bool DrawRenderer::ConsumeVideoFrameDrawn(uint32_t draws, uint32_t resolves) noexcept {
#if defined(__ANDROID__)
  dantes::menu::Finish(impl_->menu_smoke, "native", draws, resolves);
#endif
  const bool had = impl_->frame_video_drawn;
  impl_->frame_video_drawn = false;
  return had;
}

uint64_t DrawRenderer::TakeSlowFramePostPsHash() noexcept {
  const uint64_t h = impl_->frame_depth_post_ps_hash;
  impl_->frame_depth_post_ps_hash = 0;
  return h;
}

std::string DrawRenderer::DebugSummary() const {
  return fmt::format(
      "dr={}/sb={}/dynV={}/idxM={}/upN={}/upKB={}/dvN={}/dvKB={}/srb={}(h{}/m{})/"
      "sk={}.{}.{}.{}.{}/pf={}/df={}/miss={}/reuseVp={}/reuseSc={}/thin={}",
      impl_->draws, impl_->shared_chunks.size(), int(impl_->dynamic_vtx_vk.mapped != nullptr),
      int(impl_->index_vk.mapped != nullptr), (unsigned long long)impl_->upload_calls,
      (unsigned long long)(impl_->uploaded_bytes >> 10),
      (unsigned long long)impl_->dynamic_vtx_calls,
      (unsigned long long)(impl_->dynamic_vtx_bytes >> 10),
      impl_->total_material_srbs, (unsigned long long)impl_->mat_srb_hits,
      (unsigned long long)impl_->mat_srb_misses, impl_->skipped_targets, impl_->skipped_viewport,
      impl_->skipped_scissor, impl_->skipped_pipeline, impl_->skipped_other,
      impl_->pipeline_failures, impl_->draw_failures, impl_->missing_textures.size(),
      impl_->viewport_reuses, impl_->scissor_reuses,
      (unsigned long long)impl_->particles_thinned_draws);
}

}  // namespace renderer

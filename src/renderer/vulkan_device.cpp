#include "vulkan_device.h"

#if defined(_WIN32)
#include <windows.h>
#else
#include <SDL3/SDL.h>
#endif

#include "ThirdParty/volk/volk.h"
#include "Graphics/GraphicsEngineVulkan/interface/EngineFactoryVk.h"
#include "Graphics/GraphicsEngineVulkan/interface/RenderDeviceVk.h"
#include "Graphics/GraphicsEngine/interface/RenderDevice.h"
#include "Graphics/GraphicsEngine/interface/DeviceContext.h"
#include "Graphics/GraphicsEngine/interface/SwapChain.h"
#include "Graphics/GraphicsEngine/interface/PipelineState.h"
#include "Graphics/GraphicsEngine/interface/Shader.h"
#include "Graphics/GraphicsEngine/interface/ShaderResourceBinding.h"
#include "Graphics/GraphicsEngine/interface/ShaderResourceVariable.h"
#include "Graphics/GraphicsEngine/interface/Texture.h"
#include "Graphics/GraphicsEngine/interface/TextureView.h"
#include "Graphics/GraphicsEngine/interface/Sampler.h"
#include "Graphics/GraphicsAccessories/interface/GraphicsAccessories.hpp"
#include "Primitives/interface/DebugOutput.h"
#include "Common/interface/RefCntAutoPtr.hpp"

#include <rex/logging/macros.h>

#if !defined(__ANDROID__)
#include <glslang/Public/ShaderLang.h>
#include <glslang/Include/ResourceLimits.h>
#include <SPIRV/GlslangToSpv.h>
#else
#include <span>
#include <string_view>
#endif

#if defined(__ANDROID__)
#include <android/log.h>
#include <android/native_window.h>
namespace dantes {
void WriteBootDiagnosticLine(const std::string& line);
}  // namespace dantes
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <vector>

#if !defined(__ANDROID__)
// DiligentCore is built without glslang (DILIGENT_NO_GLSLANG): its vendored
// glslang/SPIRV-Tools collide with the SDK's equivalents by target name.
// Shaders are compiled to SPIR-V here with the SDK's glslang instead.
// DefaultTBuiltInResource lives in StandAlone/ResourceLimits.cpp (compiled
// into this target); glslang's public headers only declare TBuiltInResource.
namespace glslang {
extern const TBuiltInResource DefaultTBuiltInResource;
}
#endif

namespace renderer {

#if defined(__ANDROID__)
namespace {
struct WindowRelease {
  void operator()(ANativeWindow* window) const noexcept { ANativeWindow_release(window); }
};
using WindowLease = std::unique_ptr<ANativeWindow, WindowRelease>;

// The SDL property is borrowed. Take a reference before unlocking the
// property group, then call the driver without holding an SDL lock.
WindowLease PinWindow(SDL_Window* sdl) {
  if (!sdl) return {};
  const auto props = SDL_GetWindowProperties(sdl);
  if (!props || !SDL_LockProperties(props)) return {};
  auto* window = static_cast<ANativeWindow*>(
      SDL_GetPointerProperty(props, SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr));
  if (window) ANativeWindow_acquire(window);
  SDL_UnlockProperties(props);
  WindowLease lease{window};
  if (!window || ANativeWindow_getWidth(window) <= 0 || ANativeWindow_getHeight(window) <= 0)
    return {};
  return lease;
}
}  // namespace
#endif

struct VulkanDevice::Impl {
  Diligent::IEngineFactoryVk* factory = nullptr;
  Diligent::IRenderDevice* device = nullptr;
  Diligent::IDeviceContext* context = nullptr;
  Diligent::ISwapChain* swapchain = nullptr;
#if defined(__ANDROID__)
  WindowLease window;
  float acquire_ms = 0, submit_ms = 0;
#endif
  bool initialized = false;

  Diligent::IPipelineState* blit_pipeline = nullptr;
  Diligent::IShaderResourceBinding* blit_srb = nullptr;
  Diligent::ISampler* blit_sampler = nullptr;
  std::string cache_identity;
  uint32_t max_storage_buffer_range = UINT32_MAX;
  uint32_t max_per_stage_storage_buffers = 4;
  bool surface_suspended = false;
  uint32_t consecutive_present_failures = 0;
  uint32_t total_present_failures = 0;
  uint32_t swapchain_recoveries = 0;
  std::chrono::steady_clock::time_point last_recovery_attempt{};

  std::function<void(Diligent::ITextureView*)> before_present;

  void* hwnd = nullptr;
  double display_aspect = 0.0;
  bool letterbox = true;
  uint32_t logged_width = 0;
  uint32_t logged_height = 0;
  double logged_aspect = -1.0;
  bool logged_letterbox = false;

  void Present(uint32_t sync_interval) {
    if (!swapchain || surface_suspended) return;
    if (before_present) {
      auto* back = swapchain->GetCurrentBackBufferRTV();
      if (!back) return;
      before_present(back);
    }
    swapchain->Present(sync_interval);
  }

  void SetBlitViewport(float flat_scale) {
    const auto& desc = swapchain->GetDesc();
    uint32_t width = desc.Width;
    uint32_t height = desc.Height;
    if (letterbox && std::isfinite(display_aspect) && display_aspect > 0.0) {
      if (display_aspect > double(width) / height) {
        height = uint32_t(std::clamp(std::round(width / display_aspect), 1.0, double(height)));
      } else {
        width = uint32_t(std::clamp(std::round(height * display_aspect), 1.0, double(width)));
      }
    }
    const uint32_t x = (desc.Width - width) / 2;
    const uint32_t y = (desc.Height - height) / 2;
    Diligent::Viewport viewport;
    viewport.TopLeftX = float(x);
    viewport.TopLeftY = float(y);
    viewport.Width = float(width);
    viewport.Height = float(height);
    Diligent::Rect scissor{int32_t(x), int32_t(y), int32_t(x + width), int32_t(y + height)};
    // Content is already centered by DrawRenderer. Clip the final blit only,
    // so stale gameplay or a white clear cannot leak into the bars for one frame.
    if (flat_scale > 0.0f && flat_scale < 1.0f) {
      const auto inset = int32_t(std::round(height * (1.0f - flat_scale) * 0.5f));
      scissor.top += inset;
      scissor.bottom -= inset;
    }
    context->SetViewports(1, &viewport, desc.Width, desc.Height);
    context->SetScissorRects(1, &scissor, desc.Width, desc.Height);
    if (logged_width != desc.Width || logged_height != desc.Height ||
        logged_aspect != display_aspect || logged_letterbox != letterbox) {
      REXLOG_INFO(
          "VulkanDevice: presentation window={}x{} target_aspect={:.6f} "
          "letterbox={} viewport=({},{}) {}x{}",
          desc.Width, desc.Height, display_aspect, letterbox, x, y, width, height);
      logged_width = desc.Width;
      logged_height = desc.Height;
      logged_aspect = display_aspect;
      logged_letterbox = letterbox;
    }
  }
};

VulkanDevice::VulkanDevice() : impl_(std::make_unique<Impl>()) {}

VulkanDevice::~VulkanDevice() { Shutdown(); }

bool VulkanDevice::Initialize(void* hwnd, uint32_t width, uint32_t height) {
  Shutdown();

  Diligent::SetDebugMessageCallback([](Diligent::DEBUG_MESSAGE_SEVERITY severity,
                                       const char* message, const char*, const char*, int) {
#if defined(__ANDROID__)
    if (severity >= Diligent::DEBUG_MESSAGE_SEVERITY_WARNING) {
      static std::atomic<uint32_t> s_dl_msgs{0};
      const uint32_t idx = s_dl_msgs.fetch_add(1, std::memory_order_relaxed);
      if (idx < 64) {
        __android_log_print(severity >= Diligent::DEBUG_MESSAGE_SEVERITY_ERROR
                                ? ANDROID_LOG_ERROR
                                : ANDROID_LOG_WARN,
                            "DantesNative", "Diligent[%u]: %s", idx, message ? message : "");
      }
    }
#endif
    if (severity >= Diligent::DEBUG_MESSAGE_SEVERITY_ERROR) {
      REXLOG_ERROR("Diligent: {}", message ? message : "");
    } else if (severity == Diligent::DEBUG_MESSAGE_SEVERITY_WARNING) {
      REXLOG_WARN("Diligent: {}", message ? message : "");
    } else {
      REXLOG_INFO("Diligent: {}", message ? message : "");
    }
  });

  impl_->factory = Diligent::GetEngineFactoryVk();
  if (!impl_->factory) {
    REXLOG_ERROR("VulkanDevice: Failed to get Vulkan engine factory");
    return false;
  }

  Diligent::EngineVkCreateInfo engine_ci;
  engine_ci.GraphicsAPIVersion = Diligent::Version{1, 3};
  // Enable all Vulkan features required/beneficial for Xenos draw & texture translation
  // as OPTIONAL so Diligent activates every supported feature on the GPU without failing init.
  engine_ci.Features.IndependentBlend = Diligent::DEVICE_FEATURE_STATE_OPTIONAL;
  engine_ci.Features.DepthClamp = Diligent::DEVICE_FEATURE_STATE_OPTIONAL;
  engine_ci.Features.DepthBiasClamp = Diligent::DEVICE_FEATURE_STATE_OPTIONAL;
  engine_ci.Features.TextureCompressionBC = Diligent::DEVICE_FEATURE_STATE_OPTIONAL;
  engine_ci.Features.TextureCompressionETC2 = Diligent::DEVICE_FEATURE_STATE_OPTIONAL;
  engine_ci.Features.VertexPipelineUAVWritesAndAtomics = Diligent::DEVICE_FEATURE_STATE_OPTIONAL;
  engine_ci.Features.PixelUAVWritesAndAtomics = Diligent::DEVICE_FEATURE_STATE_OPTIONAL;
  engine_ci.Features.TextureComponentSwizzle = Diligent::DEVICE_FEATURE_STATE_OPTIONAL;
#if defined(__ANDROID__)
  // Generous dynamic heap on unified mobile RAM (192 MB) to prevent mid-frame dynamic heap
  // exhaustion ("Space in dynamic heap is almost exhausted. Allocation forced idling the GPU").
  // 4 MB pages (vs 256 KB default) cut global dynamic-heap page allocs/releases ~16x per frame.
  engine_ci.DynamicHeapSize = 192u << 20;
  engine_ci.DynamicHeapPageSize = 4u << 20;
  engine_ci.UploadHeapPageSize = 4u << 20;
  // Separate texture2D + sampler bindings consume ~4-8 separate samplers per material SRB;
  // default 1024 separate samplers overflows after ~200 SRBs and triggers pool churn.
  engine_ci.MainDescriptorPoolSize = Diligent::VulkanDescriptorPoolSize{
      16384,  // MaxDescriptorSets
      16384,  // NumSeparateSamplerDescriptors
      8192,   // NumCombinedSamplerDescriptors
      24576,  // NumSampledImageDescriptors
      1024,   // NumStorageImageDescriptors
      16384,  // NumUniformBufferDescriptors
      16384,  // NumStorageBufferDescriptors
      1024,   // NumUniformTexelBufferDescriptors
      1024,   // NumStorageTexelBufferDescriptors
      256,    // NumInputAttachmentDescriptors
      64      // NumAccelStructDescriptors
  };
#else
  // Per-draw constant uploads of a full frame (renderer=dante) exceed the 8 MB default.
  engine_ci.DynamicHeapSize = 256u << 20;
#endif
#ifdef NDEBUG
  engine_ci.EnableValidation = false;
#else
  engine_ci.EnableValidation = true;
#endif

  impl_->hwnd = hwnd;
#if defined(_WIN32)
  Diligent::NativeWindow native_window(hwnd);
  RECT client;
  if (GetClientRect(static_cast<HWND>(hwnd), &client) && client.right > 0 && client.bottom > 0) {
    width = uint32_t(client.right);
    height = uint32_t(client.bottom);
  }
  REXLOG_INFO("VulkanDevice: hwnd={} client={}x{} swapchain {}x{} visible={}", fmt::ptr(hwnd),
              client.right, client.bottom, width, height,
              hwnd ? IsWindowVisible(static_cast<HWND>(hwnd)) : false);
#elif defined(__ANDROID__)
  // On Android, hwnd is the SDL_Window*; extract the underlying ANativeWindow*
  // for DiligentCore's Vulkan Android swapchain.
  auto* sdl_window = static_cast<SDL_Window*>(hwnd);
  auto window = PinWindow(sdl_window);
  void* native_handle = window.get();
  if (!native_handle) {
    REXLOG_ERROR("VulkanDevice: SDL window has no ANativeWindow pointer");
    return false;
  }
  Diligent::NativeWindow native_window(native_handle);
  int pixel_w = 0, pixel_h = 0;
  if (SDL_GetWindowSizeInPixels(sdl_window, &pixel_w, &pixel_h) && pixel_w > 0 && pixel_h > 0) {
    width = uint32_t(pixel_w);
    height = uint32_t(pixel_h);
  }
  REXLOG_INFO("VulkanDevice: android ANativeWindow={} swapchain {}x{}",
              fmt::ptr(native_handle), width, height);
#else
  // Elsewhere hwnd is the SDL_Window*; the Vulkan surface comes from its
  // X11 or Wayland handles.
  auto* sdl_window = static_cast<SDL_Window*>(hwnd);
  SDL_PropertiesID props = SDL_GetWindowProperties(sdl_window);
  Diligent::NativeWindow native_window;
  if (void* wl_surface =
          SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr)) {
    native_window.pDisplay =
        SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
    native_window.pWaylandSurface = wl_surface;
  } else {
    native_window.pDisplay =
        SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
    native_window.WindowId =
        Diligent::Uint32(SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
  }
  if (!native_window.pWaylandSurface && native_window.WindowId == 0) {
    REXLOG_ERROR("VulkanDevice: SDL video driver '{}' has no Wayland or X11 window",
                 SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "none");
    return false;
  }
  int pixel_w = 0, pixel_h = 0;
  if (SDL_GetWindowSizeInPixels(sdl_window, &pixel_w, &pixel_h) && pixel_w > 0 && pixel_h > 0) {
    width = uint32_t(pixel_w);
    height = uint32_t(pixel_h);
  }
  REXLOG_INFO("VulkanDevice: {} window={} swapchain {}x{}",
              native_window.pWaylandSurface ? "wayland" : "x11", fmt::ptr(hwnd), width, height);
#endif

  impl_->factory->CreateDeviceAndContextsVk(engine_ci, &impl_->device, &impl_->context);
#if defined(__ANDROID__)
  if (!impl_->device || !impl_->context) {
    // Fallback for lower-RAM / tighter maxMemoryAllocationSize GPUs (e.g. budget Mali devices):
    // retry with a smaller dynamic heap and descriptor pool while keeping all features OPTIONAL.
    REXLOG_WARN("VulkanDevice: 192 MB dynamic heap init failed; retrying with 96 MB mobile fallback");
    engine_ci.DynamicHeapSize = 96u << 20;
    engine_ci.DynamicHeapPageSize = 2u << 20;
    engine_ci.UploadHeapPageSize = 2u << 20;
    engine_ci.MainDescriptorPoolSize = Diligent::VulkanDescriptorPoolSize{
        8192,   // MaxDescriptorSets
        8192,   // NumSeparateSamplerDescriptors
        4096,   // NumCombinedSamplerDescriptors
        12288,  // NumSampledImageDescriptors
        512,    // NumStorageImageDescriptors
        8192,   // NumUniformBufferDescriptors
        8192,   // NumStorageBufferDescriptors
        512,    // NumUniformTexelBufferDescriptors
        512,    // NumStorageTexelBufferDescriptors
        128,    // NumInputAttachmentDescriptors
        0       // NumAccelStructDescriptors
    };
    impl_->factory->CreateDeviceAndContextsVk(engine_ci, &impl_->device, &impl_->context);
  }
#endif
  if (!impl_->device || !impl_->context) {
    REXLOG_ERROR("VulkanDevice: Failed to create Vulkan device/context");
    Shutdown();
    return false;
  }
  {
    Diligent::RefCntAutoPtr<Diligent::IRenderDeviceVk> dev_vk(impl_->device,
                                                              Diligent::IID_RenderDeviceVk);
    if (dev_vk && vkGetPhysicalDeviceProperties) {
      VkPhysicalDevice phys = dev_vk->GetVkPhysicalDevice();
      if (phys != VK_NULL_HANDLE) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(phys, &props);
        constexpr char hex[] = "0123456789abcdef";
        impl_->cache_identity = std::to_string(props.vendorID) + "_" +
            std::to_string(props.deviceID) + "_" + std::to_string(props.driverVersion) + "_";
        for (uint8_t byte : props.pipelineCacheUUID) {
          impl_->cache_identity += hex[byte >> 4];
          impl_->cache_identity += hex[byte & 15];
        }
        if (props.limits.maxStorageBufferRange > 0) {
          impl_->max_storage_buffer_range = props.limits.maxStorageBufferRange;
        }
        if (props.limits.maxPerStageDescriptorStorageBuffers > 0) {
          impl_->max_per_stage_storage_buffers = props.limits.maxPerStageDescriptorStorageBuffers;
        }
      }
    }
#if defined(__ANDROID__)
    if (impl_->max_storage_buffer_range == UINT32_MAX) {
      // Conservative fallback matching Adreno 6xx/7xx/8xx & Mali Vulkan baseline if query failed.
      impl_->max_storage_buffer_range = 128u << 20;
    }
#endif
  }
#if defined(__ANDROID__)
  {
    const auto& adapter = impl_->device->GetAdapterInfo();
    const auto& feats = impl_->device->GetDeviceInfo().Features;
    __android_log_print(
        ANDROID_LOG_INFO, "DantesNative",
        "VulkanDevice features: GPU='%s' VRAM=%lluMB maxAlloc=%lluMB maxSSBO=%uMB indepBlend=%d "
        "BC=%d vtxUAV=%d pixUAV=%d swizzle=%d depthClamp=%d",
        adapter.Description,
        (unsigned long long)((adapter.Memory.LocalMemory + adapter.Memory.UnifiedMemory) >> 20),
        (unsigned long long)(adapter.Memory.MaxMemoryAllocation >> 20),
        unsigned(impl_->max_storage_buffer_range >> 20),
        int(feats.IndependentBlend), int(feats.TextureCompressionBC),
        int(feats.VertexPipelineUAVWritesAndAtomics), int(feats.PixelUAVWritesAndAtomics),
        int(feats.TextureComponentSwizzle), int(feats.DepthClamp));
  }
#endif

  Diligent::SwapChainDesc sc_desc;
  sc_desc.Width = width;
  sc_desc.Height = height;
  sc_desc.ColorBufferFormat = Diligent::TEX_FORMAT_RGBA8_UNORM;
#if defined(__ANDROID__)
  // BlitPipeline has DepthEnable=false; skipping the unused full-screen D32_FLOAT
  // swapchain depth buffer avoids TBDR tile depth load/store overhead every Present.
  sc_desc.DepthBufferFormat = Diligent::TEX_FORMAT_UNKNOWN;
#else
  sc_desc.DepthBufferFormat = Diligent::TEX_FORMAT_D32_FLOAT;
#endif
  sc_desc.BufferCount = 3;
  sc_desc.DefaultDepthValue = 1.0f;
  sc_desc.IsPrimary = true;
#if defined(__ANDROID__)
  // Keep IDENTITY pre-transform on Android so landscape dimensions stay width x height
  // (matching SDL pixels 1:1 without rotating the blit quad or triggering per-frame Resize).
  sc_desc.PreTransform = Diligent::SURFACE_TRANSFORM_IDENTITY;
#endif

  impl_->factory->CreateSwapChainVk(impl_->device, impl_->context, sc_desc, native_window,
                                    &impl_->swapchain);
  if (!impl_->swapchain) {
    REXLOG_ERROR("VulkanDevice: Failed to create Vulkan swapchain");
    Shutdown();
    return false;
  }

#if defined(__ANDROID__)
  impl_->window = std::move(window);
#endif
  if (!CreateBlitPipeline()) {
    Shutdown();
    return false;
  }

  impl_->initialized = true;
#if defined(__ANDROID__)
  const auto& actual_sc = impl_->swapchain->GetDesc();
  __android_log_print(ANDROID_LOG_INFO, "DantesNative",
                      "VulkanDevice swapchain ready: req=%ux%u actual=%ux%u imgs=%u preTransform=%u fmt=%u",
                      width, height, actual_sc.Width, actual_sc.Height,
                      static_cast<unsigned>(actual_sc.BufferCount),
                      static_cast<unsigned>(actual_sc.PreTransform),
                      static_cast<unsigned>(actual_sc.ColorBufferFormat));
#endif
  REXLOG_INFO(
      "VulkanDevice: initialized, swap chain {}x{} {}", width, height,
      Diligent::GetTextureFormatAttribs(impl_->swapchain->GetDesc().ColorBufferFormat).Name);
  return true;
}

void VulkanDevice::BeginFrame() {
  if (!impl_->initialized || !impl_->swapchain || impl_->surface_suspended) return;

  auto* rtv = impl_->swapchain->GetCurrentBackBufferRTV();
  if (!rtv) return;
  auto* dsv = impl_->swapchain->GetDepthBufferDSV();
  impl_->context->SetRenderTargets(1, &rtv, dsv,
                                   Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
}

void VulkanDevice::Clear(float r, float g, float b, float a) {
  if (!impl_->initialized || !impl_->swapchain || impl_->surface_suspended) return;

  const float clear_color[] = {r, g, b, a};
  auto* rtv = impl_->swapchain->GetCurrentBackBufferRTV();
  if (!rtv) return;
  impl_->context->ClearRenderTarget(rtv, clear_color,
                                    Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

  auto* dsv = impl_->swapchain->GetDepthBufferDSV();
  if (dsv) {
    impl_->context->ClearDepthStencil(dsv, Diligent::CLEAR_DEPTH_FLAG, 1.0f, 0,
                                      Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  }
}

void VulkanDevice::Present(uint32_t sync_interval) {
  if (!impl_->initialized || !impl_->swapchain || impl_->surface_suspended) return;
  impl_->Present(sync_interval);
}

static const char* kBlitVS = R"(
#version 450
layout(location = 0) out vec2 out_uv;
void main() {
    uint vid = uint(gl_VertexIndex);
    gl_Position = vec4(vid == 1 ? 3.0 : -1.0,
                       vid == 2 ? 3.0 : -1.0, 0.0, 1.0);
    out_uv = vec2(vid == 1 ? 2.0 : 0.0,
                  vid == 2 ? 2.0 : 0.0);
}
)";

static const char* kBlitPS = R"(
#version 450
layout(binding = 0) uniform texture2D g_Texture;
layout(binding = 1) uniform sampler g_Sampler;
layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;
void main() {
    vec2 uv = vec2(in_uv.x, 1.0 - in_uv.y);
    out_color = texture(sampler2D(g_Texture, g_Sampler), uv);
}
)";

#if defined(__ANDROID__)
#include "android_fixed_shaders.inc"
#else
static bool CompileGlslToSpirv(const char* source, EShLanguage stage,
                               std::vector<uint32_t>& out_spirv) {
  static const bool glslang_ready = [] { return glslang::InitializeProcess(); }();
  if (!glslang_ready) {
    REXLOG_ERROR("VulkanDevice: glslang InitializeProcess failed");
    return false;
  }

  glslang::TShader shader(stage);
  const char* strings[] = {source};
  shader.setStrings(strings, 1);
  shader.setEntryPoint("main");
  shader.setSourceEntryPoint("main");
  shader.setEnvInput(glslang::EShSourceGlsl, stage, glslang::EShClientVulkan, 450);
  shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
  shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);

  const auto messages = EShMessages(EShMsgSpvRules | EShMsgVulkanRules);
  if (!shader.parse(&glslang::DefaultTBuiltInResource, 450, false, messages)) {
    REXLOG_ERROR("VulkanDevice: glslang parse failed: {}",
                 shader.getInfoLog() ? shader.getInfoLog() : "");
    return false;
  }
  glslang::TProgram program;
  program.addShader(&shader);
  if (!program.link(messages)) {
    REXLOG_ERROR("VulkanDevice: glslang link failed: {}",
                 program.getInfoLog() ? program.getInfoLog() : "");
    return false;
  }
  glslang::GlslangToSpv(*program.getIntermediate(stage), out_spirv);
  return !out_spirv.empty();
}
#endif

static Diligent::IShader* CreateShader(Diligent::IRenderDevice* device, const char* source,
                                       Diligent::SHADER_TYPE type, const char* name) {
#if defined(__ANDROID__)
  // Only the built-in renderer passes come through here. Game shaders use
  // ShaderCache and the runtime SPIR-V translator, unchanged.
  const auto spirv = AndroidFixedShader(source, type == Diligent::SHADER_TYPE_VERTEX);
  if (spirv.empty()) {
    dantes::WriteBootDiagnosticLine(std::string("Native fixed shader missing: ") + name);
    return nullptr;
  }
#else
  std::vector<uint32_t> spirv;
  if (!CompileGlslToSpirv(
          source, type == Diligent::SHADER_TYPE_VERTEX ? EShLangVertex : EShLangFragment, spirv)) {
    return nullptr;
  }
#endif
  Diligent::ShaderCreateInfo ci;
  ci.ByteCode = spirv.data();
  ci.ByteCodeSize = spirv.size() * sizeof(uint32_t);
  ci.EntryPoint = "main";
  ci.Desc.ShaderType = type;
  ci.Desc.Name = name;
  Diligent::IShader* shader = nullptr;
  device->CreateShader(ci, &shader);
  return shader;
}

bool VulkanDevice::CreateBlitPipeline() {
  if (!impl_->blit_pipeline) {
    Diligent::IShader* vs =
        CreateShader(impl_->device, kBlitVS, Diligent::SHADER_TYPE_VERTEX, "BlitVS");
    if (!vs) {
      REXLOG_ERROR("VulkanDevice: Failed to compile blit VS");
      return false;
    }

    Diligent::IShader* ps =
        CreateShader(impl_->device, kBlitPS, Diligent::SHADER_TYPE_PIXEL, "BlitPS");
    if (!ps) {
      REXLOG_ERROR("VulkanDevice: Failed to compile blit PS");
      vs->Release();
      return false;
    }

    Diligent::SamplerDesc sdesc;
    sdesc.MinFilter = Diligent::FILTER_TYPE_LINEAR;
    sdesc.MagFilter = Diligent::FILTER_TYPE_LINEAR;
    sdesc.MipFilter = Diligent::FILTER_TYPE_LINEAR;
    sdesc.AddressU = Diligent::TEXTURE_ADDRESS_CLAMP;
    sdesc.AddressV = Diligent::TEXTURE_ADDRESS_CLAMP;
    sdesc.Name = "BlitSampler";
    impl_->device->CreateSampler(sdesc, &impl_->blit_sampler);

    const auto& sc_desc = impl_->swapchain->GetDesc();

    Diligent::GraphicsPipelineStateCreateInfo pso_ci;
    pso_ci.PSODesc.Name = "BlitPipeline";
    pso_ci.PSODesc.PipelineType = Diligent::PIPELINE_TYPE_GRAPHICS;
    pso_ci.pVS = vs;
    pso_ci.pPS = ps;
    pso_ci.GraphicsPipeline.NumRenderTargets = 1;
    pso_ci.GraphicsPipeline.RTVFormats[0] = sc_desc.ColorBufferFormat;
    pso_ci.GraphicsPipeline.DSVFormat = sc_desc.DepthBufferFormat;
    pso_ci.GraphicsPipeline.PrimitiveTopology = Diligent::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    pso_ci.GraphicsPipeline.InputLayout.NumElements = 0;
    pso_ci.GraphicsPipeline.RasterizerDesc.CullMode = Diligent::CULL_MODE_NONE;
    pso_ci.GraphicsPipeline.RasterizerDesc.ScissorEnable = Diligent::True;
    pso_ci.GraphicsPipeline.DepthStencilDesc.DepthEnable = Diligent::False;
    auto& rt0 = pso_ci.GraphicsPipeline.BlendDesc.RenderTargets[0];
    rt0.BlendEnable = Diligent::False;
    rt0.RenderTargetWriteMask = Diligent::COLOR_MASK_ALL;
    pso_ci.PSODesc.ResourceLayout.DefaultVariableType =
        Diligent::SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
    Diligent::ShaderResourceVariableDesc vars[] = {
        {Diligent::SHADER_TYPE_PIXEL, "g_Texture", Diligent::SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
    };
    pso_ci.PSODesc.ResourceLayout.NumVariables = 1;
    pso_ci.PSODesc.ResourceLayout.Variables = vars;

    impl_->device->CreateGraphicsPipelineState(pso_ci, &impl_->blit_pipeline);
    vs->Release();
    ps->Release();

    if (!impl_->blit_pipeline) {
      REXLOG_ERROR("VulkanDevice: Failed to create blit pipeline");
      return false;
    }

    auto* samp_var =
        impl_->blit_pipeline->GetStaticVariableByName(Diligent::SHADER_TYPE_PIXEL, "g_Sampler");
    if (samp_var && impl_->blit_sampler)
      samp_var->Set(impl_->blit_sampler);
    else {
      REXLOG_ERROR("VulkanDevice: blit sampler static var not found or null sampler");
      return false;
    }

    impl_->blit_pipeline->CreateShaderResourceBinding(&impl_->blit_srb, true);
    if (!impl_->blit_srb) {
      REXLOG_ERROR("VulkanDevice: Failed to create persistent blit SRB");
      return false;
    }

    REXLOG_INFO("VulkanDevice: blit pipeline created (GLSL->SPIRV, cull=none, dynamic SRB)");
  }
  return true;
}

bool VulkanDevice::PresentTexture(Diligent::ITextureView* srv, uint32_t sync_interval, float flat_scale) {
  if (!impl_->initialized || !impl_->swapchain || impl_->surface_suspended || !impl_->blit_srb ||
      !srv) {
    return false;
  }
  auto* var = impl_->blit_srb->GetVariableByName(Diligent::SHADER_TYPE_PIXEL, "g_Texture");
  if (!var) {
#if defined(__ANDROID__)
    static bool s_logged_missing = false;
    if (!s_logged_missing) {
      s_logged_missing = true;
      __android_log_print(ANDROID_LOG_ERROR, "DantesNative",
                          "PresentTexture: g_Texture variable not found in blit_srb!");
    }
#endif
    return false;
  }
  // Android acquires here, after recording off-screen draws. A lost surface
  // must not leave work accumulating or let a blit target a stale image.
#if defined(__ANDROID__)
  using Clock = std::chrono::steady_clock;
  const auto acquire_start = Clock::now();
#endif
  auto* rtv = impl_->swapchain->GetCurrentBackBufferRTV();
#if defined(__ANDROID__)
  impl_->acquire_ms = std::chrono::duration<float, std::milli>(Clock::now() - acquire_start).count();
  impl_->submit_ms = 0;
#endif
  if (!rtv) {
    impl_->context->Flush();
    impl_->context->FinishFrame();
    ++impl_->consecutive_present_failures;
    ++impl_->total_present_failures;
#if defined(__ANDROID__)
    if (impl_->total_present_failures <= 3 || (impl_->total_present_failures % 60) == 0) {
      __android_log_print(ANDROID_LOG_WARN, "DantesNative",
                          "PresentTexture: null backbuffer (streak=%u total=%u recoveries=%u)",
                          impl_->consecutive_present_failures, impl_->total_present_failures,
                          impl_->swapchain_recoveries);
      if (impl_->total_present_failures <= 3) {
        dantes::WriteBootDiagnosticLine(
            "PresentTexture: null backbuffer streak=" +
            std::to_string(impl_->consecutive_present_failures) +
            " total=" + std::to_string(impl_->total_present_failures));
      }
    }
    const auto now = std::chrono::steady_clock::now();
    const bool cooldown_elapsed =
        impl_->swapchain_recoveries == 0 ||
        (now - impl_->last_recovery_attempt) >= std::chrono::seconds(2);
    if (impl_->consecutive_present_failures >= 3 && !impl_->surface_suspended &&
        impl_->swapchain_recoveries < 6 && cooldown_elapsed) {
      impl_->last_recovery_attempt = now;
      ++impl_->swapchain_recoveries;
      SuspendSurface();
      const bool recovered = ResumeSurface();
      __android_log_print(ANDROID_LOG_WARN, "DantesNative",
                          "VulkanDevice: swapchain auto-recovery #%u ok=%d",
                          impl_->swapchain_recoveries, recovered ? 1 : 0);
      dantes::WriteBootDiagnosticLine(
          "VulkanDevice: swapchain recovery #" + std::to_string(impl_->swapchain_recoveries) +
          " ok=" + (recovered ? "1" : "0"));
    }
#endif
    return false;
  }
  impl_->consecutive_present_failures = 0;
  var->Set(srv);
  auto* dsv = impl_->swapchain->GetDepthBufferDSV();
  impl_->context->SetRenderTargets(1, &rtv, dsv,
                                   Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  const float clear_color[] = {0.0f, 0.0f, 0.0f, 1.0f};
  impl_->context->ClearRenderTarget(rtv, clear_color,
                                    Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  impl_->SetBlitViewport(flat_scale);
  impl_->context->SetPipelineState(impl_->blit_pipeline);
  impl_->context->CommitShaderResources(impl_->blit_srb,
                                        Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  Diligent::DrawAttribs da;
  da.NumVertices = 3;
  impl_->context->Draw(da);
#if defined(__ANDROID__)
  const auto submit_start = Clock::now();
#endif
  impl_->Present(sync_interval);
#if defined(__ANDROID__)
  impl_->submit_ms = std::chrono::duration<float, std::milli>(Clock::now() - submit_start).count();
#endif
  return true;
}

Diligent::IPipelineState* VulkanDevice::CreateFullscreenPipeline(const char* name,
                                                                 const char* pixel_source,
                                                                 Diligent::TEXTURE_FORMAT format,
                                                                 bool scissor) {
  static constexpr char kFullscreenVS[] = R"(#version 450
void main() {
  uint id = uint(gl_VertexIndex);
  gl_Position = vec4(id == 1u ? 3.0 : -1.0, id == 2u ? 3.0 : -1.0, 0.0, 1.0);
}
)";
  Diligent::RefCntAutoPtr<Diligent::IShader> vs, ps;
  vs.Attach(CreateShader(impl_->device, kFullscreenVS, Diligent::SHADER_TYPE_VERTEX, name));
  ps.Attach(CreateShader(impl_->device, pixel_source, Diligent::SHADER_TYPE_PIXEL, name));
  if (!vs || !ps) return nullptr;
  Diligent::GraphicsPipelineStateCreateInfo ci;
  ci.PSODesc.Name = name;
  ci.PSODesc.ResourceLayout.DefaultVariableType = Diligent::SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC;
  ci.pVS = vs;
  ci.pPS = ps;
  ci.GraphicsPipeline.NumRenderTargets = 1;
  ci.GraphicsPipeline.RTVFormats[0] = format;
  ci.GraphicsPipeline.PrimitiveTopology = Diligent::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  ci.GraphicsPipeline.RasterizerDesc.CullMode = Diligent::CULL_MODE_NONE;
  ci.GraphicsPipeline.RasterizerDesc.ScissorEnable = scissor ? Diligent::True : Diligent::False;
  ci.GraphicsPipeline.DepthStencilDesc.DepthEnable = Diligent::False;
  Diligent::IPipelineState* pso = nullptr;
  impl_->device->CreateGraphicsPipelineState(ci, &pso);
  return pso;
}

Diligent::IShader* VulkanDevice::CompileShader(const char* source, Diligent::SHADER_TYPE type,
                                               const char* name) {
  return CreateShader(impl_->device, source, type, name);
}

void VulkanDevice::SetBeforePresent(
    std::function<void(Diligent::ITextureView* back_buffer)> callback) {
  impl_->before_present = std::move(callback);
}

Diligent::IRenderDevice* VulkanDevice::RenderDevice() const { return impl_->device; }
Diligent::IDeviceContext* VulkanDevice::Context() const { return impl_->context; }
std::string VulkanDevice::CacheIdentity() const { return impl_->cache_identity; }
uint32_t VulkanDevice::MaxStorageBufferRange() const { return impl_->max_storage_buffer_range; }
uint32_t VulkanDevice::MaxPerStageStorageBuffers() const {
  return impl_->max_per_stage_storage_buffers;
}

bool VulkanDevice::IsSurfaceReady() const {
  return impl_->initialized && impl_->swapchain != nullptr && !impl_->surface_suspended;
}

#if defined(__ANDROID__)
float VulkanDevice::AcquireMs() const { return impl_->acquire_ms; }
float VulkanDevice::SubmitMs() const { return impl_->submit_ms; }
#endif

uint32_t VulkanDevice::PresentFailureCount() const {
  return impl_->total_present_failures;
}

void VulkanDevice::SuspendSurface() {
  if (!impl_->initialized) return;
  impl_->surface_suspended = true;
  if (impl_->context) {
    impl_->context->SetRenderTargets(0, nullptr, nullptr,
                                     Diligent::RESOURCE_STATE_TRANSITION_MODE_NONE);
    impl_->context->Flush();
    impl_->context->WaitForIdle();
    impl_->context->FinishFrame();
  }
  if (impl_->swapchain) {
    impl_->swapchain->Release();
    impl_->swapchain = nullptr;
  }
#if defined(__ANDROID__)
  impl_->window.reset();
  __android_log_print(ANDROID_LOG_INFO, "DantesNative",
                      "VulkanDevice::SuspendSurface released swapchain cleanly");
#endif
}

bool VulkanDevice::ResumeSurface() {
  if (!impl_->initialized || !impl_->device || !impl_->context || !impl_->factory) return false;
  if (impl_->swapchain && !impl_->surface_suspended) return true;
#if defined(__ANDROID__)
  auto* sdl_window = static_cast<SDL_Window*>(impl_->hwnd);
  if (!sdl_window) return false;
  auto window = PinWindow(sdl_window);
  void* native_handle = window.get();
  if (!native_handle) {
    __android_log_print(ANDROID_LOG_WARN, "DantesNative",
                        "VulkanDevice::ResumeSurface: no ANativeWindow yet");
    return false;
  }
  int pixel_w = 0, pixel_h = 0;
  uint32_t width = 1280, height = 720;
  if (SDL_GetWindowSizeInPixels(sdl_window, &pixel_w, &pixel_h) && pixel_w > 0 && pixel_h > 0) {
    width = uint32_t(pixel_w);
    height = uint32_t(pixel_h);
  }
  if (impl_->swapchain) {
    impl_->swapchain->Release();
    impl_->swapchain = nullptr;
  }
  impl_->window.reset();
  Diligent::NativeWindow native_window(native_handle);
  Diligent::SwapChainDesc sc_desc;
  sc_desc.Width = width;
  sc_desc.Height = height;
  sc_desc.ColorBufferFormat = Diligent::TEX_FORMAT_RGBA8_UNORM;
  sc_desc.DepthBufferFormat = Diligent::TEX_FORMAT_UNKNOWN;
  sc_desc.BufferCount = 3;
  sc_desc.DefaultDepthValue = 1.0f;
  sc_desc.IsPrimary = true;
  sc_desc.PreTransform = Diligent::SURFACE_TRANSFORM_IDENTITY;
  impl_->factory->CreateSwapChainVk(impl_->device, impl_->context, sc_desc, native_window,
                                    &impl_->swapchain);
  if (!impl_->swapchain) {
    __android_log_print(ANDROID_LOG_ERROR, "DantesNative",
                        "VulkanDevice::ResumeSurface: CreateSwapChainVk failed");
    return false;
  }
  impl_->window = std::move(window);
  impl_->surface_suspended = false;
  impl_->consecutive_present_failures = 0;
  const auto& actual_sc = impl_->swapchain->GetDesc();
  __android_log_print(ANDROID_LOG_INFO, "DantesNative",
                      "VulkanDevice::ResumeSurface recreated swapchain %ux%u preTransform=%u",
                      actual_sc.Width, actual_sc.Height,
                      static_cast<unsigned>(actual_sc.PreTransform));
  return true;
#else
  impl_->surface_suspended = false;
  impl_->consecutive_present_failures = 0;
  return impl_->swapchain != nullptr;
#endif
}

void VulkanDevice::SetDisplayAspect(double aspect, bool letterbox) {
  if (!impl_->initialized) return;
  impl_->display_aspect = aspect;
  impl_->letterbox = letterbox;
}

bool VulkanDevice::UpdateWindowSize() {
  if (!impl_->initialized || !impl_->swapchain || impl_->surface_suspended) return false;
#if defined(_WIN32)
  const auto hwnd = static_cast<HWND>(impl_->hwnd);
  RECT client;
  if (IsIconic(hwnd) || !GetClientRect(hwnd, &client) || client.right <= 0 || client.bottom <= 0)
    return false;
  const auto& desc = impl_->swapchain->GetDesc();
  if (desc.Width != uint32_t(client.right) || desc.Height != uint32_t(client.bottom)) {
    Resize(uint32_t(client.right), uint32_t(client.bottom));
    REXLOG_INFO("VulkanDevice: client resized to {}x{}", client.right, client.bottom);
  }
#else
  auto* sdl_window = static_cast<SDL_Window*>(impl_->hwnd);
  int w = 0, h = 0;
  if ((SDL_GetWindowFlags(sdl_window) & SDL_WINDOW_MINIMIZED) ||
      !SDL_GetWindowSizeInPixels(sdl_window, &w, &h) || w <= 0 || h <= 0)
    return false;
  const auto& desc = impl_->swapchain->GetDesc();
  if (desc.Width != uint32_t(w) || desc.Height != uint32_t(h)) {
    Resize(uint32_t(w), uint32_t(h));
    REXLOG_INFO("VulkanDevice: client resized to {}x{}", w, h);
  }
#endif
  return true;
}

void VulkanDevice::Resize(uint32_t width, uint32_t height) {
  if (!impl_->initialized || !impl_->swapchain || impl_->surface_suspended) return;
  if (width == 0 || height == 0) return;
#if defined(__ANDROID__)
  impl_->swapchain->Resize(width, height, Diligent::SURFACE_TRANSFORM_IDENTITY);
#else
  impl_->swapchain->Resize(width, height, Diligent::SURFACE_TRANSFORM_OPTIMAL);
#endif
}

void VulkanDevice::Shutdown() {
  if (impl_->context) {
    impl_->context->Flush();
    impl_->context->WaitForIdle();
    impl_->context->FinishFrame();
  }
  if (impl_->blit_srb) {
    impl_->blit_srb->Release();
    impl_->blit_srb = nullptr;
  }
  if (impl_->blit_sampler) {
    impl_->blit_sampler->Release();
    impl_->blit_sampler = nullptr;
  }
  if (impl_->blit_pipeline) {
    impl_->blit_pipeline->Release();
    impl_->blit_pipeline = nullptr;
  }

  if (impl_->swapchain) {
    impl_->swapchain->Release();
    impl_->swapchain = nullptr;
  }
#if defined(__ANDROID__)
  impl_->window.reset();
#endif
  if (impl_->context) {
    impl_->context->Release();
    impl_->context = nullptr;
  }
  if (impl_->device) {
    impl_->device->Release();
    impl_->device = nullptr;
  }

  impl_->initialized = false;
}

}  // namespace renderer

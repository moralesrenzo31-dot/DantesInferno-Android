#include "renderer/android_render_scale.h"
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/platform.h>
#include <rex/thread.h>
#include <rex/ui/windowed_app.h>
#include <rex/ui/windowed_app_context_sdl.h>

#if defined(DANTES_TU2_BUILD)
#include "generated/tu2/dantes_inferno_init.h"
#else
#include "generated/default/dantes_inferno_init.h"
#endif
#include "dantes_inferno_app.h"
#include "dantes_driver.h"
#include "boot_guard.h"

#if defined(__ANDROID__)
#include <android/log.h>
#include <unistd.h>
#define MAIN_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "DantesMain", __VA_ARGS__)
#define MAIN_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "DantesMain", __VA_ARGS__)
#else
#define MAIN_LOGI(...)
#define MAIN_LOGE(...)
#endif

#if defined(__ANDROID__)
namespace dantes {
uint64_t SnapshotSdlMainLoopEpoch() noexcept;
void WaitSdlMainLoopSince(uint64_t seen_epoch, int timeout_ms) noexcept;
void SetSdlUiThreadId(pid_t tid) noexcept;
bool IsSdlUiThread() noexcept;
void SetAndroidSurfaceAttached(bool attached);
void RequestAndroidSurfaceDetachSync();
void RequestAndroidSurfaceReattach();
void ProcessPendingAndroidSurfaceTransitions();
bool IsAndroidSurfaceAttached() noexcept;
uint64_t NativePresentFailures() noexcept;
bool IsAudioUserMuted() noexcept;
void SetAdpfTargetFps(int target_fps) noexcept;
void SetAdpfPaused(bool paused) noexcept;
void SetAudioUserMuted(bool muted) noexcept;
void FlushPersistentVkPipelineCacheAsync() noexcept;
void LogStallDiagnostics() noexcept;
void PollAudioDiagnostics() noexcept;
void LogVulkanStageProfile(uint64_t window_frames, int64_t window_ms) noexcept;
bool PresentationActive() noexcept;
uint64_t PresentedFrames() noexcept;
std::string BootCounters();
uint32_t SurfaceErrors() noexcept;
uint64_t CompiledPipelines() noexcept;
void SetXenosHostRenderingDisabled(bool disabled) noexcept;
bool IsXenosHostRenderingDisabled() noexcept;
int GetHudSceneMode() noexcept;
}  // namespace dantes

static bool SDLCALL AndroidSurfaceLifecycleEventWatch(void* /*userdata*/, SDL_Event* event) {
  if (!event) return true;
  if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND || event->type == SDL_EVENT_TERMINATING) {
    // SDL3 invokes WILL_ENTER_BACKGROUND synchronously inside Android_HandleLifecycleEvent on
    // SDLThread right before blocking in background and before Android releases ANativeWindow.
    if (dantes::IsSdlUiThread()) {
      dantes::SetAndroidSurfaceAttached(false);
    } else {
      dantes::RequestAndroidSurfaceDetachSync();
    }
  } else if (event->type == SDL_EVENT_DID_ENTER_FOREGROUND) {
    // By DID_ENTER_FOREGROUND, SDLSurface.surfaceChanged() has installed the fresh ANativeWindow.
    if (dantes::IsSdlUiThread()) {
      dantes::SetAndroidSurfaceAttached(true);
    } else {
      dantes::RequestAndroidSurfaceReattach();
    }
  }
  return true;
}

int rex::ui::SDLWindowedAppContext::RunMainMessageLoop() {
  // Event-driven SDL loop: wakes immediately via HookedSDLPushEvent when GPU Commands
  // queues a Vulkan present or input arrives, with a 6 ms safety ceiling instead of
  // polling SDL_PollEvent at 500 Hz (SDL_Delay(2)).
  MAIN_LOGI("Android SDL event loop: event-driven (6 ms fallback ceiling)");
  dantes::SetSdlUiThreadId(gettid());
  SDL_AddEventWatch(&AndroidSurfaceLifecycleEventWatch, nullptr);
  dantes::timing::PaintWatch watch;
  dantes::boot::Progress progress;
  int64_t next_check_ms = 0, stats_ms = 0, last_reattach_retry_ms = 0;
  uint64_t last_frames = 0, last_presents = 0, last_pipelines = 0;
  uint32_t last_errors = 0;
  bool foreground = true;
  while (!HasQuitFromUIThread()) {
    dantes::ProcessPendingAndroidSurfaceTransitions();
    const uint64_t epoch = dantes::SnapshotSdlMainLoopEpoch();
    SDL_Event event;
    bool handled = false;
    while (SDL_PollEvent(&event)) {
      if (event.type == SDL_EVENT_WILL_ENTER_BACKGROUND || event.type == SDL_EVENT_WINDOW_HIDDEN ||
          event.type == SDL_EVENT_WINDOW_MINIMIZED) foreground = false;
      if (event.type == SDL_EVENT_DID_ENTER_FOREGROUND || event.type == SDL_EVENT_WINDOW_SHOWN ||
          event.type == SDL_EVENT_WINDOW_RESTORED || event.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
        foreground = true;
        dantes::SetAndroidSurfaceAttached(true);
      }
      ProcessEvent(event);
      handled = true;
      if (HasQuitFromUIThread()) {
        break;
      }
    }
    dantes::ProcessPendingAndroidSurfaceTransitions();
    if (HasQuitFromUIThread()) break;
    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    if (now_ms >= next_check_ms) {
      next_check_ms = now_ms + 250;
      const bool xenos_bypass = dantes::IsXenosHostRenderingDisabled();
      // If foreground ResumeSurface() was deferred during an Android 14 surface transition,
      // keep retrying every 500 ms so the swapchain cannot stay permanently black at 60 guest FPS.
      if (foreground && xenos_bypass && !dantes::IsAndroidSurfaceAttached() &&
          now_ms - last_reattach_retry_ms >= 500) {
        last_reattach_retry_ms = now_ms;
        dantes::SetAndroidSurfaceAttached(true);
      }
      const bool active = foreground && windows_.size() == 1 && paint_event_type_ != 0 &&
                          (xenos_bypass || dantes::PresentationActive());
      const auto frames = g_guest_frame_count.load(std::memory_order_relaxed);
      const auto presents = dantes::PresentedFrames();
      if (const char* event = progress.check(now_ms, foreground, frames, presents)) {
        dantes::WriteBootDiagnosticLine(std::string("Frame check ") + event +
            " ms=" + std::to_string(now_ms - progress.start_ms) +
            " guest=" + std::to_string(frames) + " present=" + std::to_string(presents) +
            " surf=" + std::to_string(dantes::IsAndroidSurfaceAttached() ? 1 : 0) +
            " pfail=" + std::to_string(dantes::NativePresentFailures()) +
            " audio=" + std::to_string(g_audio_submit_count.load(std::memory_order_relaxed)) +
            " muted=" + std::to_string(dantes::IsAudioUserMuted() ? 1 : 0) +
            " errors=" + std::to_string(dantes::SurfaceErrors()) +
            " pipelines=" + std::to_string(dantes::CompiledPipelines()) +
            " custom=" + std::to_string(dantes::driver::IsTurnipActive()) + " " + dantes::BootCounters());
      }
      if (!xenos_bypass && watch.check(now_ms, frames, presents, active)) {
        // The SDK sets paint_pending_ before posting to SDL. If that event
        // disappears, RequestPaint alone can never enqueue a replacement.
        // Route a normal coalesced paint on its owning thread to clear it.
        SDL_Event repaint{};
        repaint.type = paint_event_type_;
        repaint.user.windowID = windows_.begin()->first;
        MAIN_LOGI("Retry SDL paint #%u guest=%llu present=%llu errors=%u", watch.attempts,
                  (unsigned long long)frames, (unsigned long long)presents, dantes::SurfaceErrors());
        ProcessEvent(repaint);
        handled = true;
      }
      if (!active || stats_ms == 0 || now_ms - stats_ms >= 5000) {
        const auto pipelines = dantes::CompiledPipelines();
        const auto errors = dantes::SurfaceErrors();
        const auto slow = g_long_guest_frames.exchange(0, std::memory_order_relaxed);
        const auto peak = g_peak_guest_us.exchange(0, std::memory_order_relaxed);
        if (active && stats_ms && frames) {
          const uint64_t win_frames = frames - last_frames;
          const int64_t win_ms = now_ms - stats_ms;
          MAIN_LOGI("Frame window %lldms guest=%llu present=%llu ge50ms=%u peak=%.1fms pipelines=%llu errors=%u",
                    (long long)win_ms, (unsigned long long)win_frames,
                    (unsigned long long)(presents - last_presents), slow, peak * 0.001,
                    (unsigned long long)(pipelines - last_pipelines), errors - last_errors);
          dantes::LogVulkanStageProfile(win_frames, win_ms);
        }
        stats_ms = active ? now_ms : 0;
        last_frames = frames;
        last_presents = presents;
        last_pipelines = pipelines;
        last_errors = errors;
      }
    }
    if (!handled && !HasQuitFromUIThread()) {
      dantes::WaitSdlMainLoopSince(epoch, 6);
    }
  }
  SDL_RemoveEventWatch(&AndroidSurfaceLifecycleEventWatch, nullptr);
  return EXIT_SUCCESS;
}
#endif

namespace {

struct GraphicsConfig {
  int res_scale = 1;
  bool vsync = true;
  std::string present_effect = "none";
  bool async_shaders = true;
  int pipeline_threads = 2;
  int present_mode = 0;
  int anisotropic = 0; // 0 = off by default on mobile
  int perf_profile = 0; // 0 = balanced (720p mid-high), 1 = quality (1080p flagship)
  int output_edge = 720; // 360, 540, 720, 1080, or 0 (native display)
  int user_language = 5; // XLanguage: 1=EN, 3=DE, 4=FR, 5=ES, 6=IT, 9=PT, 12=RU
  double ultrawide_aspect = 0.0; // 0.0 = 16:9 letterboxed, >0 = fullscreen Hor+ aspect
  bool fifo_relaxed = true;
  bool use_native_renderer = false;
  bool low_end_effects = false;
  std::string guest_resolution = "720p";
  bool extended_configured = false;
  bool configured = false;
};
static GraphicsConfig g_graphics_config;

std::string SanitizeSwapPostEffect(const std::string& effect) {
  if (effect == "none" || effect == "fxaa" || effect == "fxaa_extreme") {
    return effect;
  }
  return "none";
}

void ApplyGraphicsConfig() {
  // Phase 5: 48-block (~256 ms) audio reserve absorbs heavy combat/cinematic shader spikes
  // with zero underruns while keeping audio latency crisp.
  rex::cvar::SetFlagByName("audio_maxqframes", "48");
  if (!g_graphics_config.configured) return;
  rex::cvar::SetFlagByName("resolution", "720p");
  rex::cvar::SetFlagByName("host_present_from_non_ui_thread", "false");
  rex::cvar::SetFlagByName("resolution_scale", std::to_string(g_graphics_config.res_scale));
  rex::cvar::SetFlagByName("draw_resolution_scale_x", std::to_string(g_graphics_config.res_scale));
  rex::cvar::SetFlagByName("draw_resolution_scale_y", std::to_string(g_graphics_config.res_scale));
  // Persist Xenos->SPIR-V shader cache on fast internal UFS (/data/user/0/.../cache/rex_shader_cache)
  // for BOTH System Vulkan and Turnip to eliminate repeated scene/cinematic shader compilation stutters.
  rex::cvar::SetFlagByName("store_shaders", "true");

  const int target_fps = g_target_fps_limit.load(std::memory_order_relaxed);

  // ALWAYS keep ReXGlue VSync enabled (60 Hz VBlank) for all <60 FPS caps.
  // Disabling vsync switches librexgpu-xenosrd.so's VBlank thread to a 1,000 Hz
  // global_critical_region::mutex() storm (chopping audio) + 100% CPU WAIT_REG_MEM spin.
  // At 60 FPS (or uncapped <= 0), honor the user's vsync setting (default true).
  const bool effective_vsync =
      (target_fps > 0 && target_fps < 60) ? true : g_graphics_config.vsync;
  rex::cvar::SetFlagByName("vsync", effective_vsync ? "true" : "false");

  const std::string safe_swap_effect = SanitizeSwapPostEffect(g_graphics_config.present_effect);
  rex::cvar::SetFlagByName("swap_post_effect", safe_swap_effect);
  // FidelityFX (CAS/FSR) is not compiled into librexruntimerd.so; always use bilinear present.
  rex::cvar::SetFlagByName("present_effect", "bilinear");
  rex::cvar::SetFlagByName("anisotropic_override", std::to_string(g_graphics_config.anisotropic));
  rex::cvar::SetFlagByName("async_shader_compilation", g_graphics_config.async_shaders ? "true" : "false");
  // Always keep vulkan_async_skip_incomplete_frames=false: compiles brand-new pipelines on
  // background LITTLE cores without freezing GPU Commands (450-1042ms) OR skipping whole frames.
  rex::cvar::SetFlagByName("vulkan_async_skip_incomplete_frames", "false");
  int safe_threads = g_graphics_config.pipeline_threads;
  if (safe_threads <= 0) {
    safe_threads = 2;
  } else if (safe_threads > 4) {
    safe_threads = 4;
  }
  rex::cvar::SetFlagByName("vulkan_pipeline_creation_threads", std::to_string(safe_threads));

  // Eliminate Qualcomm/OEM Vulkan VK_EXT_debug_utils callback & validation overhead
  rex::cvar::SetFlagByName("vulkan_log_debug_messages", "false");
  rex::cvar::SetFlagByName("vulkan_validation_enabled", "false");
  rex::cvar::SetFlagByName("gpu_debug_markers", "false");
  rex::cvar::SetFlagByName("log_noisy", "false");
  rex::cvar::SetFlagByName("log_verbose", "false");
  rex::cvar::SetFlagByName("log_high_frequency_kernel_calls", "false");

  // Eliminate synchronous GPU->CPU pipeline stalls, redundant MSAA/UNORM16 bandwidth,
  // Qualcomm sparse-buffer crashes, dynamic-rendering GMEM/SYSMEM overhead on Adreno TBDR,
  // and hard geometryShader/fillModeNonSolid device rejections on ARM Mali-G57/Valhall GPUs.
  rex::cvar::SetFlagByName("vulkan_require_geometry_shader", "false");
  rex::cvar::SetFlagByName("vulkan_require_fill_mode_non_solid", "false");
  rex::cvar::SetFlagByName("vulkan_require_vertex_pipeline_stores_and_atomics", "false");
  rex::cvar::SetFlagByName("vulkan_sparse_shared_memory", "false");
  rex::cvar::SetFlagByName("gpu_allow_invalid_fetch_constants", "true");
  rex::cvar::SetFlagByName("render_target_path_vulkan", "fbo");
  rex::cvar::SetFlagByName("gamma_render_target_as_unorm16", "false");
  rex::cvar::SetFlagByName("vulkan_dynamic_rendering", "false");
  rex::cvar::SetFlagByName("readback_resolve", "none");
  rex::cvar::SetFlagByName("vulkan_readback_resolve", "false");
  rex::cvar::SetFlagByName("readback_memexport", "false");
  rex::cvar::SetFlagByName("vulkan_readback_memexport", "false");
  rex::cvar::SetFlagByName("native_2x_msaa", "false");
  rex::cvar::SetFlagByName("present_dither", "false");
  rex::cvar::SetFlagByName("occlusion_query_enable", "false");
  rex::cvar::SetFlagByName("query_occlusion_fake_sample_count", "1000");
  // Batch all primary-buffer draws into a single per-frame submission to prevent mid-frame
  // Adreno 730 tile GMEM flushes, and keep SharedMemory valid page state across frames
  // (ARM64 ESR_EL1 write-watches track dynamic CPU writes without wiping static geometry).
  rex::cvar::SetFlagByName("vulkan_submit_on_primary_buffer_end", "false");
  rex::cvar::SetFlagByName("clear_memory_page_state", "false");
  // Avoid slow Adreno TBDR Geometry Shaders for rectangle lists (bloom/post-process/UI),
  // quad lists, and point sprites (combat fire/sparks/magic particles): expand in Vertex Shader
  // and convert to triangle lists natively in PrimitiveProcessor.
  rex::cvar::SetFlagByName("vulkan_force_expand_rectangle_lists_in_vs", "true");
  rex::cvar::SetFlagByName("vulkan_force_expand_point_sprites_in_vs", "true");
  rex::cvar::SetFlagByName("vulkan_force_convert_quad_lists_to_triangle_lists", "true");
  rex::cvar::SetFlagByName("force_convert_quad_lists_to_triangle_lists", "true");
  // Skip PrimitiveProcessor mutex + unordered_map caching on small dynamic combat quads/particles
  // (<1024 indices; default 0 locked a mutex on every 4-index draw), keeping large static meshes cached.
  rex::cvar::SetFlagByName("primitive_processor_cache_min_indices", "1024");

  if (g_graphics_config.present_mode == 1) {
    rex::cvar::SetFlagByName("vulkan_allow_present_mode_mailbox", "true");
    rex::cvar::SetFlagByName("vulkan_allow_present_mode_immediate", "false");
    rex::cvar::SetFlagByName("vulkan_allow_present_mode_fifo_relaxed", "false");
  } else if (g_graphics_config.present_mode == 2) {
    rex::cvar::SetFlagByName("vulkan_allow_present_mode_immediate", "true");
    rex::cvar::SetFlagByName("vulkan_allow_present_mode_mailbox", "false");
    rex::cvar::SetFlagByName("vulkan_allow_present_mode_fifo_relaxed", "false");
  } else {
    // Default (Auto): allow IMMEDIATE + MAILBOX + FIFO_RELAXED on Android SurfaceFlinger.
    // Android HWC composites atomically (zero tearing even with IMMEDIATE / swapInterval=0),
    // eliminating the 60 Hz FIFO VSync cliff (34 ms -> 50.0 ms = 18.8 FPS) when HyperOS steps
    // the panel from 120 Hz to 60 Hz, while guest 60 Hz VBlank (vsync=true) paces cleanly.
    rex::cvar::SetFlagByName("vulkan_allow_present_mode_immediate", "true");
    rex::cvar::SetFlagByName("vulkan_allow_present_mode_mailbox", "true");
    rex::cvar::SetFlagByName("vulkan_allow_present_mode_fifo_relaxed",
                             g_graphics_config.fifo_relaxed ? "true" : "false");
  }

  if (g_graphics_config.extended_configured) {
    if (g_graphics_config.perf_profile >= 1) {
      // Quality profile (flagship high-RAM Android devices): generous RTT budget for heavy combat effects
      rex::cvar::SetFlagByName("texture_cache_memory_limit_soft", "768");
      rex::cvar::SetFlagByName("texture_cache_memory_limit_hard", "1024");
      rex::cvar::SetFlagByName("texture_cache_memory_limit_render_to_texture", "256");
      rex::cvar::SetFlagByName("texture_cache_memory_limit_soft_lifetime", "150");
    } else {
      // Balanced profile (mid-high Android devices): generous RTT limits avoid combat eviction hitches
      rex::cvar::SetFlagByName("texture_cache_memory_limit_soft", "512");
      rex::cvar::SetFlagByName("texture_cache_memory_limit_hard", "768");
      rex::cvar::SetFlagByName("texture_cache_memory_limit_render_to_texture", "192");
      rex::cvar::SetFlagByName("texture_cache_memory_limit_soft_lifetime", "120");
    }

    if (g_graphics_config.user_language > 0) {
      rex::cvar::SetFlagByName("user_language", std::to_string(g_graphics_config.user_language));
    }
    // Keep the base game's default independent of optional package imports.
    rex::cvar::SetFlagByName("license_mask", "1");

    // Disable Xbox 360 CRT 10% safe-area black margin around all 4 edges (SDK default is 90).
    rex::cvar::SetFlagByName("present_safe_area_x", "100");
    rex::cvar::SetFlagByName("present_safe_area_y", "100");
    rex::cvar::SetFlagByName("present_allow_overscan_cutoff", "false");

    if (g_graphics_config.ultrawide_aspect > 0.0) {
      rex::cvar::SetFlagByName("ultrawide_target_aspect", std::to_string(g_graphics_config.ultrawide_aspect));
      g_ultrawide_target_aspect = static_cast<float>(g_graphics_config.ultrawide_aspect);
      const bool fill_display = DanteFillDisplay(g_graphics_config.ultrawide_aspect);
      rex::cvar::SetFlagByName("present_letterbox", fill_display ? "false" : "true");
      // Skip clearing the swapchain attachment only when blitting edge-to-edge
      rex::cvar::SetFlagByName("present_render_pass_clear", fill_display ? "false" : "true");
      rex::cvar::SetFlagByName("dante_ui_16_9", "false");
    } else {
      rex::cvar::SetFlagByName("ultrawide_target_aspect", "0.0");
      g_ultrawide_target_aspect = 0.0f;
      rex::cvar::SetFlagByName("present_letterbox", "true");
      rex::cvar::SetFlagByName("present_render_pass_clear", "true");
      rex::cvar::SetFlagByName("dante_ui_16_9", "true");
    }
  }

  if (g_graphics_config.use_native_renderer) {
    rex::cvar::SetFlagByName("renderer", "dante");
    rex::cvar::SetFlagByName("gpu_host_rendering", "false");
    rex::cvar::SetFlagByName("store_shaders", "false");
    // The SDK's integer resolution controls stay at 1. Reduced native
    // targets use a matching translator and do not affect the Xenos plugin.
    rex::cvar::SetFlagByName("dante_resolution", "");
    rex::cvar::SetFlagByName("dante_resolution_scale", "1");
    rex::cvar::SetFlagByName("dante_compact_particles",
                             (g_graphics_config.output_edge == 540 || g_graphics_config.output_edge == 360) ? "true" : "false");
    rex::cvar::SetFlagByName("dante_low_end_effects",
                             g_graphics_config.low_end_effects ? "true" : "false");
  } else {
    rex::cvar::SetFlagByName("renderer", "xenos");
  }
  MAIN_LOGI("Applied Graphics Config: renderer=%s, res=%d, vsync=%d(eff=%d), effect=%s, aniso=%d, async=%d, threads=%d, mode=%d, perf=%d, fps_cap=%d, lang=%d, aspect=%.4f, dyn_render=0",
            g_graphics_config.use_native_renderer ? "dante" : "xenos",
            g_graphics_config.res_scale, g_graphics_config.vsync, effective_vsync,
            g_graphics_config.present_effect.c_str(),
            g_graphics_config.anisotropic, g_graphics_config.async_shaders, safe_threads,
            g_graphics_config.present_mode, g_graphics_config.perf_profile, target_fps,
            g_graphics_config.user_language, g_graphics_config.ultrawide_aspect);
}

int RunWindowedApp(int argc, char** argv) {
#if defined(__ANDROID__)
  rex::memory::AndroidInitialize();
  rex::thread::AndroidInitialize();
  rex::filesystem::AndroidInitialize();
  dantes::ResetBootDiagnostics();
#if defined(DANTES_TU2_BUILD)
  const char* engine_tag = "TU2";
#else
  const char* engine_tag = "BASE";
#endif
  const char* sid_env = std::getenv("DANTES_SESSION_ID");
  const char* req_env = std::getenv("DANTES_REQUESTED_RENDERER");
  dantes::WriteBootDiagnosticLine(
      std::string("Boot start: sid=") + ((sid_env && *sid_env) ? sid_env : "00000000") +
      " engine=" + engine_tag +
      " req=" + ((req_env && *req_env) ? req_env : (g_graphics_config.use_native_renderer ? "dante" : "xenos")) +
      " renderer=" + (g_graphics_config.use_native_renderer ? "dante" : "xenos") +
      " output_edge=" + std::to_string(g_graphics_config.output_edge) +
      " perf=" + std::to_string(g_graphics_config.perf_profile));
  if (const char* xex_probe = std::getenv("DANTES_XEX_PROBE"); xex_probe && *xex_probe) {
    dantes::WriteBootDiagnosticLine(std::string("XEX probe: ") + xex_probe);
  }

  // CRITICAL: Initialize AdrenoTools / Turnip driver BEFORE any Vulkan initialization!
  // ReXApp::SetupPresentation() creates the VkInstance and VkDevice during OnInitialize().
  // If InitializeDriver() is called late in OnPreSetup(), the VkInstance is already created
  // by the Qualcomm proprietary driver, creating a fatal handle mismatch and black screen with Turnip.
  dantes::driver::InitializeDriver();
  if (!dantes::driver::GetDriverConfig().disable_debug &&
      std::getenv("DANTES_LOG_VK_CAPS") != nullptr) {
    dantes::driver::LogTextureCompressionSupport();
  }
#endif
  auto remaining = rex::cvar::Init(argc, argv);

  rex::cvar::SetFlagByName("vulkan_require_geometry_shader", "false");
  rex::cvar::SetFlagByName("vulkan_require_fill_mode_non_solid", "false");
  rex::cvar::SetFlagByName("vulkan_require_vertex_pipeline_stores_and_atomics", "false");
  rex::cvar::SetFlagByName("async_shader_compilation", "true");
  rex::cvar::SetFlagByName("vulkan_async_skip_incomplete_frames", "false");
  rex::cvar::SetFlagByName("gpu_allow_invalid_fetch_constants", "true");
  rex::cvar::SetFlagByName("render_target_path_vulkan", "fbo");
  rex::cvar::SetFlagByName("gamma_render_target_as_unorm16", "false");
  rex::cvar::SetFlagByName("vulkan_dynamic_rendering", "false");
  rex::cvar::SetFlagByName("present_safe_area_x", "100");
  rex::cvar::SetFlagByName("present_safe_area_y", "100");
  rex::cvar::SetFlagByName("present_allow_overscan_cutoff", "false");
  rex::cvar::SetFlagByName("vulkan_submit_on_primary_buffer_end", "false");
  rex::cvar::SetFlagByName("clear_memory_page_state", "false");
  rex::cvar::SetFlagByName("vulkan_force_expand_rectangle_lists_in_vs", "true");
  rex::cvar::SetFlagByName("vulkan_force_expand_point_sprites_in_vs", "true");
  rex::cvar::SetFlagByName("vulkan_force_convert_quad_lists_to_triangle_lists", "true");
  rex::cvar::SetFlagByName("force_convert_quad_lists_to_triangle_lists", "true");
  rex::cvar::SetFlagByName("primitive_processor_cache_min_indices", "1024");
  // Use 2 background pipeline compilation threads (nice +6 on LITTLE 0..3) to eliminate incomplete-frame
  // drop bursts without starving Audio (-18) or core simulation/GPU threads (-8).
  rex::cvar::SetFlagByName("vulkan_pipeline_creation_threads", "2");
  rex::cvar::SetFlagByName("store_shaders", "true");
  rex::cvar::SetFlagByName("present_effect", "bilinear");
  rex::cvar::SetFlagByName("resolution", "720p");
  rex::cvar::SetFlagByName("host_present_from_non_ui_thread", "false");

  rex::cvar::SetFlagByName("texture_cache_memory_limit_soft", "512");
  rex::cvar::SetFlagByName("texture_cache_memory_limit_hard", "768");
  rex::cvar::SetFlagByName("texture_cache_memory_limit_render_to_texture", "192");
  rex::cvar::SetFlagByName("texture_cache_memory_limit_soft_lifetime", "120");
  rex::cvar::SetFlagByName("vsync", "true");
  rex::cvar::SetFlagByName("vulkan_allow_present_mode_immediate", "true");
  rex::cvar::SetFlagByName("vulkan_allow_present_mode_mailbox", "true");
  rex::cvar::SetFlagByName("vulkan_allow_present_mode_fifo_relaxed", "true");
  rex::cvar::SetFlagByName("audio_maxqframes", "16");
  rex::cvar::SetFlagByName("vulkan_log_debug_messages", "false");
  rex::cvar::SetFlagByName("vulkan_validation_enabled", "false");
  rex::cvar::SetFlagByName("gpu_debug_markers", "false");
  rex::cvar::SetFlagByName("readback_resolve", "none");
  rex::cvar::SetFlagByName("vulkan_readback_resolve", "false");
  rex::cvar::SetFlagByName("readback_memexport", "false");
  rex::cvar::SetFlagByName("vulkan_readback_memexport", "false");
  rex::cvar::SetFlagByName("native_2x_msaa", "false");
  rex::cvar::SetFlagByName("occlusion_query_enable", "false");
  rex::cvar::SetFlagByName("query_occlusion_fake_sample_count", "1000");
  rex::cvar::SetFlagByName("present_dither", "false");

  // Critical for Android ARM64 big.LITTLE / DynamIQ CPU topologies (e.g. Snapdragon):
  // Prevent guest threads from being pinned to host cores 0..3 (LITTLE low-power A510/A55 cores).
  // This allows the Linux kernel scheduler to run CPU-intensive recompilation and GPU threads
  // across all Big (Cortex-A710/A78) and Prime (Cortex-X2/X1) performance cores.
  rex::cvar::SetFlagByName("ignore_thread_affinities", "true");
  rex::cvar::SetFlagByName("ignore_thread_priorities", "true");

  // Fix for Qualcomm Adreno proprietary Vulkan drivers (Adreno 730/740/830):
  // Sparse buffer residency causes an uncatchable abort in Qualcomm proprietary drivers.
  // Disabling sparse shared memory forces the robust 512 MB fully-bound buffer fallback.
  rex::cvar::SetFlagByName("vulkan_sparse_shared_memory", "false");

  const char* env_root = std::getenv("DANTES_GAME_ROOT");
  std::filesystem::path ext = env_root ? std::filesystem::path(env_root) : std::filesystem::path("/storage/emulated/0/Android/data/com.dantesinferno.game/files");

#if defined(__ANDROID__)
  // Set user_data_root and cache_root to writable Android app directories.
  // Without this, the SDK's SetupEnvironment() calls GetUserFolder() which
  // resolves to /data on Android (no $HOME), then tries to create
  // "/data/.local" → Permission denied → fatal crash in the GPU thread.
  //
  // DANTES_GAME_ROOT typically points to .../files/game — we need the parent
  // (.../files) so user_data/ and cache/ are siblings of game/, not inside it.
  {
    std::filesystem::path ext_base = ext;
    if (ext_base.filename() == "game") {
      ext_base = ext_base.parent_path();
    }
    auto user_data = dantes::ResolveWritableUserDataRoot(ext);
    std::error_code ec;
    const char* internal_dir = std::getenv("DANTES_INTERNAL_FILES_DIR");
    std::filesystem::path internal_base =
        (internal_dir && *internal_dir)
            ? std::filesystem::path(internal_dir)
            : std::filesystem::path("/data/user/0/com.dantesinferno.game/files");
#if defined(DANTES_TU2_BUILD)
    std::filesystem::path cache_data = internal_base / "shader_cache_tu2";
#else
    std::filesystem::path cache_data = internal_base / "shader_cache";
#endif
    if (!std::filesystem::create_directories(cache_data, ec) &&
        !std::filesystem::is_directory(cache_data, ec)) {
      cache_data = ext_base / "cache";
      std::filesystem::create_directories(cache_data, ec);
    }
    rex::cvar::SetFlagByName("user_data_root", user_data.string());
    rex::cvar::SetFlagByName("cache_root", cache_data.string());
    MAIN_LOGI("Set user_data_root=%s", user_data.string().c_str());
    MAIN_LOGI("Set cache_root=%s", cache_data.string().c_str());
  }
#endif

  bool disable_debug = dantes::driver::GetDriverConfig().disable_debug;

  // Load dantes_inferno.toml from optional game dir first, then authoritative DANTES_CONFIG_DIR
  // (fallback /storage/emulated/0/Android/data/com.dantesinferno.game/files) last so the freshly
  // saved app settings TOML always wins even when game files live under /sdcard/DantesInferno.
  {
    const char* env_config_dir = std::getenv("DANTES_CONFIG_DIR");
    std::filesystem::path config_dir =
        (env_config_dir && *env_config_dir)
            ? std::filesystem::path(env_config_dir)
            : std::filesystem::path("/storage/emulated/0/Android/data/com.dantesinferno.game/files");

    std::error_code toml_ec;
    auto app_toml = config_dir / "dantes_inferno.toml";
    const bool has_app_toml = std::filesystem::exists(app_toml, toml_ec);

    if (has_app_toml) {
      rex::cvar::LoadConfig(app_toml);
      MAIN_LOGI("Loaded authoritative config-dir TOML: %s", app_toml.string().c_str());
    } else if (!ext.empty()) {
      auto toml_path = ext / "dantes_inferno.toml";
      toml_ec.clear();
      if (std::filesystem::exists(toml_path, toml_ec)) {
        rex::cvar::LoadConfig(toml_path);
        MAIN_LOGI("Loaded fallback game-dir TOML: %s", toml_path.string().c_str());
      } else if (ext.filename() == "game") {
        auto parent_toml = ext.parent_path() / "dantes_inferno.toml";
        toml_ec.clear();
        if (std::filesystem::exists(parent_toml, toml_ec)) {
          rex::cvar::LoadConfig(parent_toml);
          MAIN_LOGI("Loaded fallback parent-dir TOML: %s", parent_toml.string().c_str());
        }
      }
    }
    ApplyGraphicsConfig();
  }

  if (disable_debug) {
    // Zero disk logging & zero FUSE logcat reader thread -> eliminates 100+ MB log rotation stalls
    rex::cvar::SetFlagByName("log_level", "off");
    rex::cvar::SetFlagByName("log_file", "");
    MAIN_LOGI("Disk logging disabled (disable_debug=true) for maximum FPS and zero FUSE I/O stalls.");
  } else if (!ext.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(ext / "logs", ec);
    std::string log_path = (ext / "logs" / "dantes_inferno.log").string();
    rex::cvar::SetFlagByName("log_file", log_path);
    rex::cvar::SetFlagByName("log_level", "error");
    rex::cvar::SetFlagByName("log_max_file_size_mb", "2");
    rex::cvar::SetFlagByName("log_max_files", "2");
  }

  rex::InitLoggingEarly();

  int result = EXIT_FAILURE;
  {
#if defined(__ANDROID__)
    // Force SDL to respect the landscape orientation. Without this, SDL3
    // might override the AndroidManifest setting and switch to portrait (requestedOrientation=13).
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");

    // Disable SDL3 raw USB HIDAPI polling/probing. This prevents modal Android OS
    // "Allow app to access USB device" permission popups, eliminates device enumeration
    // stalls, and lets Android's native InputDevice subsystem handle gamepads smoothly.
    SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_HIDAPI, "0", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_HIDAPI_LIBUSB, "0", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_AUTO_UPDATE_SENSORS, "0", SDL_HINT_OVERRIDE);

    // Phase 5: OpenSL ES 512-frame callbacks (10.67 ms = 2 exact guest 256-sample blocks)
    // paired with 48-block (~256 ms) queue reserve — verified 0.0 underruns/s on POCO F5 Pro.
    const char* audio_driver_env = std::getenv("DANTES_AUDIO_DRIVER");
    const char* audio_driver = (audio_driver_env && *audio_driver_env) ? audio_driver_env : "openslES";
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, audio_driver, SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DEVICE_STREAM_ROLE, "Game", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_ANDROID_LOW_LATENCY_AUDIO, "0", SDL_HINT_OVERRIDE);
    const char* sample_frames = "512";
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, sample_frames, SDL_HINT_OVERRIDE);
    MAIN_LOGI("Audio device request: driver=%s sample_frames=%s queue_blocks=48", audio_driver, sample_frames);

    // Keep normal EAS thread scheduling for SDL non-audio threads; audio threads are elevated
    // via nice priority in HookedPthreadSetNameNp, without forcing a realtime policy.
    SDL_SetHintWithPriority(SDL_HINT_THREAD_PRIORITY_POLICY, "normal", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_THREAD_FORCE_REALTIME_TIME_CRITICAL, "0", SDL_HINT_OVERRIDE);
#endif
    MAIN_LOGI("Initializing SDLWindowedAppContext...");
    rex::ui::SDLWindowedAppContext app_context;
    if (!app_context.Initialize()) {
      MAIN_LOGE("app_context.Initialize() failed!");
      return EXIT_FAILURE;
    }
    MAIN_LOGI("SDLWindowedAppContext initialized successfully.");

    std::unique_ptr<rex::ui::WindowedApp> app = DantesInfernoApp::Create(app_context);

    const auto& option_names = app->GetPositionalOptions();
    std::map<std::string, std::string> parsed;
    size_t count = std::min(remaining.size(), option_names.size());
    for (size_t i = 0; i < count; ++i) {
      parsed[option_names[i]] = remaining[i];
    }
    app->SetParsedArguments(std::move(parsed));

    MAIN_LOGI("Calling app->OnInitialize()...");
    bool init_ok = app->OnInitialize();
    MAIN_LOGI("app->OnInitialize() returned: %s", init_ok ? "SUCCESS" : "FAILED");
    dantes::WriteBootDiagnosticLine(std::string("OnInitialize: ") + (init_ok ? "SUCCESS" : "FAILED"));
    if (!init_ok && dantes::GetLastBootError().empty()) {
      dantes::SetLastBootError("Engine initialization failed. Check Android/data/com.dantesinferno.game/files/logs/last_boot.log");
    }

    result = init_ok ? app_context.RunMainMessageLoop() : EXIT_FAILURE;
    MAIN_LOGI("RunMainMessageLoop() exited with code: %d. Beginning teardown...", result);

    app->InvokeOnDestroy();
#if defined(__ANDROID__)
    MAIN_LOGI("Shutting down driver and Android subsystems...");
    dantes::driver::ShutdownDriver();
    rex::filesystem::AndroidShutdown();
    rex::thread::AndroidShutdown();
    rex::memory::AndroidShutdown();
#endif
  }

  return result;
}

}  // namespace

namespace dantes {

void ApplyPostGpuPluginConfig() {
  // Called immediately AFTER dlopen("librexgpu-xenosrd.so") so all 55 GPU plugin cvars
  // are registered in rex::cvar::GetRegistryIndex() and none are silently dropped.
  ApplyGraphicsConfig();

  const int target_fps = g_target_fps_limit.load(std::memory_order_relaxed);
  // NEVER disable vsync for <60 FPS caps (prevents 1,000 Hz VBlank mutex storm & audio chops).
  const bool effective_vsync =
      (target_fps > 0 && target_fps < 60) ? true : g_graphics_config.vsync;
  int safe_threads = g_graphics_config.pipeline_threads;
  if (safe_threads <= 0) {
    safe_threads = 2;
  } else if (safe_threads > 4) {
    safe_threads = 4;
  }
  const int safe_res_scale = (g_graphics_config.res_scale <= 1) ? 1 : g_graphics_config.res_scale;
  const bool async_enabled = g_graphics_config.async_shaders;
  const std::string safe_swap_effect = SanitizeSwapPostEffect(g_graphics_config.present_effect);

  int applied_ok = 0;
  int failed = 0;
  auto apply_flag = [&](const char* name, const std::string& value) {
    if (rex::cvar::SetFlagByName(name, value)) {
      ++applied_ok;
    } else {
      ++failed;
      MAIN_LOGE("ApplyPostGpuPluginConfig: FAILED to set '%s' = '%s'", name, value.c_str());
    }
  };

  // Critical Adreno / Mali / Qualcomm OEM & Turnip stability/performance GPU cvars
  apply_flag("vulkan_require_geometry_shader", "false");
  apply_flag("vulkan_require_fill_mode_non_solid", "false");
  apply_flag("vulkan_require_vertex_pipeline_stores_and_atomics", "false");
  apply_flag("vulkan_sparse_shared_memory", "false");
  apply_flag("gpu_allow_invalid_fetch_constants", "true");
  apply_flag("render_target_path_vulkan", "fbo");
  apply_flag("gamma_render_target_as_unorm16", "false");
  apply_flag("vulkan_dynamic_rendering", "false");
  apply_flag("vulkan_submit_on_primary_buffer_end", "false");
  apply_flag("clear_memory_page_state", "false");
  apply_flag("direct_host_resolve", "true");
  apply_flag("pre_mask_resolve_l2_block", "true");
  apply_flag("mrt_edram_used_range_clamp_to_min", "true");
  apply_flag("vulkan_force_expand_rectangle_lists_in_vs", "true");
  apply_flag("vulkan_force_expand_point_sprites_in_vs", "true");
  apply_flag("vulkan_force_convert_quad_lists_to_triangle_lists", "true");
  apply_flag("force_convert_quad_lists_to_triangle_lists", "true");
  apply_flag("force_convert_triangle_fans_to_lists", "false");
  apply_flag("force_convert_line_loops_to_strips", "false");
  apply_flag("primitive_processor_cache_min_indices", "1024");
  apply_flag("async_shader_compilation", async_enabled ? "true" : "false");
  apply_flag("vulkan_async_skip_incomplete_frames", "false");
  apply_flag("store_shaders", g_graphics_config.use_native_renderer ? "false" : "true");
  if (g_graphics_config.use_native_renderer) {
    apply_flag("renderer", "dante");
    apply_flag("gpu_host_rendering", "false");
  } else {
    apply_flag("renderer", "xenos");
  }

  apply_flag("readback_resolve", "none");
  apply_flag("vulkan_readback_resolve", "false");
  apply_flag("readback_memexport", "false");
  apply_flag("vulkan_readback_memexport", "false");
  apply_flag("native_2x_msaa", "false");
  apply_flag("occlusion_query_enable", "false");
  apply_flag("query_occlusion_fake_sample_count", "1000");
  apply_flag("present_dither", "false");
  apply_flag("gpu_debug_markers", "false");

  apply_flag("anisotropic_override", std::to_string(g_graphics_config.anisotropic));
  apply_flag("resolution_scale", std::to_string(safe_res_scale));
  apply_flag("draw_resolution_scale_x", std::to_string(safe_res_scale));
  apply_flag("draw_resolution_scale_y", std::to_string(safe_res_scale));
  apply_flag("vulkan_pipeline_creation_threads", std::to_string(safe_threads));
  apply_flag("swap_post_effect", safe_swap_effect);
  apply_flag("vsync", effective_vsync ? "true" : "false");

  if (g_graphics_config.perf_profile >= 1) {
    apply_flag("texture_cache_memory_limit_soft", "768");
    apply_flag("texture_cache_memory_limit_hard", "1024");
    apply_flag("texture_cache_memory_limit_render_to_texture", "256");
    apply_flag("texture_cache_memory_limit_soft_lifetime", "150");
  } else {
    apply_flag("texture_cache_memory_limit_soft", "512");
    apply_flag("texture_cache_memory_limit_hard", "768");
    apply_flag("texture_cache_memory_limit_render_to_texture", "192");
    apply_flag("texture_cache_memory_limit_soft_lifetime", "120");
  }

  MAIN_LOGI("Post-dlopen GPU cvar apply: applied_ok=%d failed=%d "
            "(sparse=%s, inv_fetch=%s, rt_path=%s, unorm16=%s, dyn_render=%s, submit_prim=%s, clear_mem=%s, "
            "dhr=%s, pre_l2=%s, mrt_clamp=%s, rect_vs=%s, point_vs=%s, quad_tri=%s, prim_cache=%s, "
            "rtt_mb=%s, async=%s, skip_inc=%s, store_shaders=%s, threads=%s, scale=%s, aniso=%s, vsync=%s)",
            applied_ok, failed,
            rex::cvar::GetFlagByName("vulkan_sparse_shared_memory").c_str(),
            rex::cvar::GetFlagByName("gpu_allow_invalid_fetch_constants").c_str(),
            rex::cvar::GetFlagByName("render_target_path_vulkan").c_str(),
            rex::cvar::GetFlagByName("gamma_render_target_as_unorm16").c_str(),
            rex::cvar::GetFlagByName("vulkan_dynamic_rendering").c_str(),
            rex::cvar::GetFlagByName("vulkan_submit_on_primary_buffer_end").c_str(),
            rex::cvar::GetFlagByName("clear_memory_page_state").c_str(),
            rex::cvar::GetFlagByName("direct_host_resolve").c_str(),
            rex::cvar::GetFlagByName("pre_mask_resolve_l2_block").c_str(),
            rex::cvar::GetFlagByName("mrt_edram_used_range_clamp_to_min").c_str(),
            rex::cvar::GetFlagByName("vulkan_force_expand_rectangle_lists_in_vs").c_str(),
            rex::cvar::GetFlagByName("vulkan_force_expand_point_sprites_in_vs").c_str(),
            rex::cvar::GetFlagByName("vulkan_force_convert_quad_lists_to_triangle_lists").c_str(),
            rex::cvar::GetFlagByName("primitive_processor_cache_min_indices").c_str(),
            rex::cvar::GetFlagByName("texture_cache_memory_limit_render_to_texture").c_str(),
            rex::cvar::GetFlagByName("async_shader_compilation").c_str(),
            rex::cvar::GetFlagByName("vulkan_async_skip_incomplete_frames").c_str(),
            rex::cvar::GetFlagByName("store_shaders").c_str(),
            rex::cvar::GetFlagByName("vulkan_pipeline_creation_threads").c_str(),
            rex::cvar::GetFlagByName("resolution_scale").c_str(),
            rex::cvar::GetFlagByName("anisotropic_override").c_str(),
            rex::cvar::GetFlagByName("vsync").c_str());
}

}  // namespace dantes

extern "C" __attribute__((visibility("default"))) SDLMAIN_DECLSPEC int SDLCALL SDL_main(int argc, char* argv[]) {
  return RunWindowedApp(argc, argv);
}

#if defined(__ANDROID__)
#include <jni.h>
#include "android_menu_hooks.inl"
#include "android_vertical_aspect.h"

// The perspective builders write m[0] = -cot(FOV/2) and m[5] = aspect * cot(FOV/2).
// Preserve the horizontal FOV and extend the visible vertical range on 4:3.
#if defined(DANTES_TU2_BUILD)
REX_EXTERN(__imp__sub_824E2048);
REX_HOOK_RAW(sub_824E2048) {
  ctx.f2.f64 = dantes::vertical::ProjectionAspect(ctx.f2.f64);
  __imp__sub_824E2048(ctx, base);
}
#else
REX_EXTERN(__imp__sub_8251DC68);
REX_HOOK_RAW(sub_8251DC68) {
  ctx.f2.f64 = dantes::vertical::ProjectionAspect(ctx.f2.f64);
  __imp__sub_8251DC68(ctx, base);
}
#endif

#if !defined(DANTES_TU2_BUILD)
// Base, #12: both callers (82394E40 and 82388C28) already handle an
// unavailable entry. The lookup itself reads [pool + 49] before checking it.
REX_EXTERN(__imp__sub_8237F150);
REX_HOOK_RAW(sub_8237F150) {
  if (ctx.r3.u32 == 0) {
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_8237F150(ctx, base);
}
#endif

extern "C" JNIEXPORT void JNICALL
Java_com_dantesinferno_game_MainActivity_setGameRootEnv(JNIEnv* env, jobject /* thiz */, jstring path) {
  if (!path) return;
  const char* native_str = env->GetStringUTFChars(path, nullptr);
  if (native_str) {
    setenv("DANTES_GAME_ROOT", native_str, 1);
    MAIN_LOGI("JNI: setenv DANTES_GAME_ROOT=%s", native_str);
    env->ReleaseStringUTFChars(path, native_str);
  }
}

extern "C" JNIEXPORT void JNICALL
Java_com_dantesinferno_game_MainActivity_setConfigDirEnv(JNIEnv* env, jclass /* clazz */, jstring path) {
  if (!path) return;
  const char* native_str = env->GetStringUTFChars(path, nullptr);
  if (native_str) {
    setenv("DANTES_CONFIG_DIR", native_str, 1);
    MAIN_LOGI("JNI: setenv DANTES_CONFIG_DIR=%s", native_str);
    env->ReleaseStringUTFChars(path, native_str);
  }
}

extern "C" JNIEXPORT void JNICALL
Java_com_dantesinferno_game_MainActivity_setInternalFilesDirEnv(JNIEnv* env, jclass /* clazz */, jstring path) {
  if (!path) return;
  const char* native_str = env->GetStringUTFChars(path, nullptr);
  if (native_str) {
    setenv("DANTES_INTERNAL_FILES_DIR", native_str, 1);
    MAIN_LOGI("JNI: setenv DANTES_INTERNAL_FILES_DIR=%s", native_str);
    env->ReleaseStringUTFChars(path, native_str);
  }
}

extern "C" JNIEXPORT void JNICALL
Java_com_dantesinferno_game_MainActivity_nativeSetOutputEdge(JNIEnv* /* env */, jclass /* clazz */, jint edge,
                                                               jboolean reduce540, jboolean rescue) {
  g_graphics_config.output_edge = edge;
  // Called once per game process before native graphics initialization.
  dantes::android_scale::active = dantes::android_scale::Select(
      edge, reduce540 == JNI_TRUE, g_graphics_config.use_native_renderer, rescue == JNI_TRUE);
  MAIN_LOGI("JNI: nativeSetOutputEdge -> %d", edge);
}

extern "C" JNIEXPORT void JNICALL
Java_com_dantesinferno_game_MainActivity_nativeGetIsoProgress(JNIEnv* env, jclass /* clazz */, jlongArray out_arr) {
  if (!out_arr || env->GetArrayLength(out_arr) < 3) return;
  bool active = false;
  uint64_t copied = 0, total = 0;
  dantes::android::GetIsoInstallProgress(active, copied, total);
  jlong vals[3] = {active ? 1 : 0, static_cast<jlong>(copied), static_cast<jlong>(total)};
  env->SetLongArrayRegion(out_arr, 0, 3, vals);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_dantesinferno_game_MainActivity_nativeGetLastBootError(JNIEnv* env, jclass /* clazz */) {
  std::string err = dantes::GetLastBootError();
  return env->NewStringUTF(err.c_str());
}

extern "C" JNIEXPORT void JNICALL
Java_com_dantesinferno_game_MainActivity_nativeOnIsoPicked(JNIEnv* env, jobject /* thiz */, jstring path) {
  if (!path) {
    dantes::android::SetPendingIsoPath("");
    return;
  }
  const char* native_str = env->GetStringUTFChars(path, nullptr);
  if (native_str) {
    setenv("DANTES_INSTALL_ISO", native_str, 1);
    setenv("DANTES_FORCE_ISO_REINSTALL", "1", 1);
    dantes::android::SetPendingIsoPath(native_str);
    MAIN_LOGI("JNI: setenv DANTES_INSTALL_ISO=%s (force_reinstall=1)", native_str);
    env->ReleaseStringUTFChars(path, native_str);
  }
}

extern "C" JNIEXPORT void JNICALL
Java_com_dantesinferno_game_MainActivity_nativeSetNativeRenderer(
    JNIEnv* /* env */, jclass /* clazz */, jboolean enabled) {
  g_graphics_config.use_native_renderer = (enabled == JNI_TRUE);
  MAIN_LOGI("JNI: nativeSetNativeRenderer -> %s",
            g_graphics_config.use_native_renderer ? "dante (DiligentCore/Vulkan)" : "xenos");
}

extern "C" JNIEXPORT void JNICALL
Java_com_dantesinferno_game_MainActivity_nativeSetLowEndEffects(
    JNIEnv* /* env */, jclass /* clazz */, jboolean enabled) {
  g_graphics_config.low_end_effects = (enabled == JNI_TRUE);
  rex::cvar::SetFlagByName("dante_low_end_effects",
                           g_graphics_config.low_end_effects ? "true" : "false");
  MAIN_LOGI("JNI: nativeSetLowEndEffects -> %s",
            g_graphics_config.low_end_effects ? "true" : "false");
}

extern "C" JNIEXPORT void JNICALL
Java_com_dantesinferno_game_MainActivity_nativeSetGraphicsConfig(
    JNIEnv* env, jobject /* thiz */,
    jint res_scale, jboolean vsync, jstring present_effect,
    jboolean async_shaders, jint pipeline_threads, jint present_mode, jint anisotropic) {
  g_graphics_config.guest_resolution = "720p";
  g_graphics_config.res_scale = (res_scale <= 1) ? 1 : res_scale;
  g_graphics_config.vsync = vsync;
  if (present_effect) {
    const char* effect_str = env->GetStringUTFChars(present_effect, nullptr);
    if (effect_str) {
      g_graphics_config.present_effect = effect_str;
      env->ReleaseStringUTFChars(present_effect, effect_str);
    }
  }
  g_graphics_config.async_shaders = async_shaders;
  g_graphics_config.pipeline_threads = pipeline_threads;
  g_graphics_config.present_mode = present_mode;
  g_graphics_config.anisotropic = anisotropic;
  g_graphics_config.configured = true;

  MAIN_LOGI("JNI: nativeSetGraphicsConfig: res=%d, vsync=%d, effect=%s, aniso=%d, async=%d, threads=%d, mode=%d",
            res_scale, vsync, g_graphics_config.present_effect.c_str(), anisotropic, async_shaders, pipeline_threads, present_mode);
}

extern "C" JNIEXPORT void JNICALL
Java_com_dantesinferno_game_MainActivity_nativeSetExtendedConfig(
    JNIEnv* /* env */, jobject /* thiz */,
    jint perf_profile, jint user_language, jdouble ultrawide_aspect, jboolean fifo_relaxed, jint fps_limit,
    jboolean fill_4_3) {
  g_graphics_config.perf_profile = perf_profile;
  g_graphics_config.user_language = user_language;
  g_graphics_config.ultrawide_aspect = ultrawide_aspect;
  dantes::vertical::Configure(ultrawide_aspect, g_graphics_config.use_native_renderer,
                              fill_4_3 == JNI_TRUE);
  if (dantes::vertical::FullFrame())
    MAIN_LOGI("Full 4:3 display active, camera and UI aspect=%.4f", ultrawide_aspect);
  g_graphics_config.fifo_relaxed = fifo_relaxed;
  const int initial_limit = (fps_limit >= 30 && fps_limit <= 60) ? fps_limit : 60;
  g_graphics_config.extended_configured = true;
  g_target_fps_limit.store(initial_limit, std::memory_order_relaxed);
  dantes::SetAdpfTargetFps(initial_limit);
}

extern "C" JNIEXPORT void JNICALL
Java_com_dantesinferno_game_MainActivity_nativeSetFpsLimit(
    JNIEnv* /* env */, jclass /* clazz */, jint fps_limit) {
  int clamped = (fps_limit >= 20 && fps_limit <= 60) ? fps_limit : 60;
  g_target_fps_limit.store(clamped, std::memory_order_relaxed);
  dantes::SetAdpfTargetFps(clamped);
  const bool effective_vsync =
      (clamped > 0 && clamped < 60) ? true : g_graphics_config.vsync;
  rex::cvar::SetFlagByName("vsync", effective_vsync ? "true" : "false");
  MAIN_LOGI("JNI: nativeSetFpsLimit -> %d FPS (vsync=%s)", clamped,
            effective_vsync ? "true" : "false");
}

extern "C" JNIEXPORT void JNICALL
Java_com_dantesinferno_game_MainActivity_nativeSetPaused(
    JNIEnv* /* env */, jclass /* clazz */, jboolean paused) {
  dantes::SetAdpfPaused(paused);
  // Soft-mute OpenSL ES output with smooth fade instead of calling AudioSystem::Pause() /
  // XmaDecoder::Pause(), which raced with running guest threads and permanently froze VdSwap
  // after switching away to another app and returning.
  dantes::SetAudioUserMuted(paused);
  if (paused) {
    dantes::FlushPersistentVkPipelineCacheAsync();
  }
}

extern "C" JNIEXPORT void JNICALL
Java_com_dantesinferno_game_MainActivity_nativeOnSurfaceDestroyedSync(
    JNIEnv* /* env */, jclass /* clazz */) {
  dantes::RequestAndroidSurfaceDetachSync();
}

extern "C" JNIEXPORT void JNICALL
Java_com_dantesinferno_game_MainActivity_nativeOnSurfaceReady(
    JNIEnv* /* env */, jclass /* clazz */) {
  dantes::RequestAndroidSurfaceReattach();
}

extern "C" JNIEXPORT void JNICALL
Java_com_dantesinferno_game_MainActivity_nativeApplyLiveSettings(
    JNIEnv* env, jclass /* clazz */,
    jstring present_effect, jint anisotropic, jdouble ultrawide_aspect, jboolean fill_4_3) {
  if (present_effect) {
    const char* effect_str = env->GetStringUTFChars(present_effect, nullptr);
    if (effect_str) {
      g_graphics_config.present_effect = SanitizeSwapPostEffect(effect_str);
      rex::cvar::SetFlagByName("swap_post_effect", g_graphics_config.present_effect);
      env->ReleaseStringUTFChars(present_effect, effect_str);
    }
  }
  g_graphics_config.anisotropic = anisotropic;
  rex::cvar::SetFlagByName("anisotropic_override", std::to_string(anisotropic));
  g_graphics_config.ultrawide_aspect = ultrawide_aspect;
  dantes::vertical::Configure(ultrawide_aspect, g_graphics_config.use_native_renderer,
                              fill_4_3 == JNI_TRUE);
  if (dantes::vertical::FullFrame())
    MAIN_LOGI("Full 4:3 display active, camera and UI aspect=%.4f", ultrawide_aspect);
  rex::cvar::SetFlagByName("present_safe_area_x", "100");
  rex::cvar::SetFlagByName("present_safe_area_y", "100");
  rex::cvar::SetFlagByName("present_allow_overscan_cutoff", "false");
  if (ultrawide_aspect > 0.0) {
    rex::cvar::SetFlagByName("ultrawide_target_aspect", std::to_string(ultrawide_aspect));
    g_ultrawide_target_aspect = static_cast<float>(ultrawide_aspect);
    const bool fill_display = DanteFillDisplay(ultrawide_aspect);
    rex::cvar::SetFlagByName("present_letterbox", fill_display ? "false" : "true");
    rex::cvar::SetFlagByName("present_render_pass_clear", fill_display ? "false" : "true");
    rex::cvar::SetFlagByName("dante_ui_16_9", "false");
  } else {
    rex::cvar::SetFlagByName("ultrawide_target_aspect", "0.0");
    g_ultrawide_target_aspect = 0.0f;
    rex::cvar::SetFlagByName("present_letterbox", "true");
    rex::cvar::SetFlagByName("present_render_pass_clear", "true");
    rex::cvar::SetFlagByName("dante_ui_16_9", "true");
  }
  MAIN_LOGI("JNI: nativeApplyLiveSettings effect=%s aniso=%d aspect=%.4f",
            g_graphics_config.present_effect.c_str(), anisotropic, ultrawide_aspect);
}

extern "C" JNIEXPORT jint JNICALL
Java_com_dantesinferno_game_MainActivity_nativeGetHudSceneMode(JNIEnv*, jclass) {
  return static_cast<jint>(dantes::GetHudSceneMode());
}

extern "C" JNIEXPORT jlong JNICALL
Java_com_dantesinferno_game_MainActivity_nativeGetGuestFrameCount(JNIEnv*, jclass) {
  dantes::PollAudioDiagnostics();
  return static_cast<jlong>(g_guest_frame_count.load(std::memory_order_relaxed));
}

extern "C" JNIEXPORT jlong JNICALL
Java_com_dantesinferno_game_MainActivity_nativeGetFastFrames(JNIEnv*, jclass) {
  return static_cast<jlong>(g_fast_guest_frames.load(std::memory_order_relaxed));
}

extern "C" JNIEXPORT jfloat JNICALL
Java_com_dantesinferno_game_MainActivity_nativeGetEngineFps(JNIEnv* /* env */, jclass /* clazz */) {
  uint64_t frames = g_guest_frame_count.load(std::memory_order_relaxed);
  if (frames == 0) {
    return 0.0f;
  }
  const int64_t last_ns = g_last_swap_ns.load(std::memory_order_relaxed);
  if (last_ns <= 0) {
    return g_guest_fps.load(std::memory_order_relaxed);
  }
  auto now = std::chrono::steady_clock::now();
  const int64_t now_ns =
      std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
  double elapsed_ms = static_cast<double>(now_ns - last_ns) * 1e-6;
  if (elapsed_ms > 250.0) {
    // Passive freeze watchdog: log rate-limited diagnostics if VdSwap stalls > 5 seconds
    if (frames > 10 && elapsed_ms > 5000.0) {
      int64_t now_sec = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
      int64_t prev_sec = g_last_watchdog_log_sec.load(std::memory_order_relaxed);
      if (now_sec - prev_sec >= 5 &&
          g_last_watchdog_log_sec.compare_exchange_strong(prev_sec, now_sec)) {
        __android_log_print(ANDROID_LOG_WARN, "DantesWatchdog",
                            "VdSwap stalled for %.1f ms (frames=%llu, audio_submits=%llu, turnip=%d)",
                            elapsed_ms,
                            static_cast<unsigned long long>(frames),
                            static_cast<unsigned long long>(g_audio_submit_count.load(std::memory_order_relaxed)),
                            dantes::driver::IsTurnipActive() ? 1 : 0);
        dantes::LogStallDiagnostics();
      }
    }
    // Engine is stalled/frozen (e.g. compiling shaders or loading); degrade FPS accurately
    return static_cast<float>(1000.0 / elapsed_ms);
  }
  return g_guest_fps.load(std::memory_order_relaxed);
}

extern "C" JNIEXPORT jfloat JNICALL
Java_com_dantesinferno_game_MainActivity_nativeGetEngineFrametime(JNIEnv* /* env */, jclass /* clazz */) {
  if (g_guest_frame_count.load(std::memory_order_relaxed) == 0) {
    return 0.0f;
  }
  const int64_t last_ns = g_last_swap_ns.load(std::memory_order_relaxed);
  if (last_ns <= 0) {
    return g_guest_frametime_ms.load(std::memory_order_relaxed);
  }
  auto now = std::chrono::steady_clock::now();
  const int64_t now_ns =
      std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
  double elapsed_ms = static_cast<double>(now_ns - last_ns) * 1e-6;
  if (elapsed_ms > 250.0) {
    return static_cast<float>(elapsed_ms);
  }
  return g_guest_frametime_ms.load(std::memory_order_relaxed);
}
#endif


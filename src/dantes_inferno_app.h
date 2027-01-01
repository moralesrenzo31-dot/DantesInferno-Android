#pragma once

#include <rex/rex_app.h>
#include <rex/cvar.h>
#include <rex/chrono/clock.h>
#include <rex/filesystem.h>
#include <rex/input/device_assignment.h>
#include <rex/input/flags.h>
#include <rex/input/input_system.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/graphics/command_processor.h>
#include <rex/graphics/graphics_system.h>
#include <rex/logging/macros.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/content_manager.h>
#include <fmt/format.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <unordered_set>
#include <vector>

#if defined(__ANDROID__)
#include <android/log.h>
#include "android_vertical_aspect.h"
#endif

#if defined(DANTES_TU2_BUILD)
#include <rex/memory/utils.h>
#include <rex/system/function_dispatcher.h>
#include "dantes_inferno_tu2_hooks.h"
namespace dantes {
void RegisterTu2MissingFunctions(rex::runtime::FunctionDispatcher* dispatcher,
                                 uint8_t* base) noexcept;
}
#else
#include "dantes_inferno_hooks.h"
#endif

REXCVAR_DEFINE_DOUBLE(time_scalar, 1.0, "Gameplay",
                      "Guest time scaling factor (1.0 = normal, 50.0 = fast-forward)");

REXCVAR_DEFINE_BOOL(show_fps_overlay, false, "UI",
                    "Show FPS and frametime overlay (top-left corner)");

REXCVAR_DEFINE_STRING(glyph_family, "auto", "UI",
                      "Button glyph family: auto, xbox, or playstation");

REXCVAR_DEFINE_DOUBLE(ultrawide_target_aspect, 0.0, "Graphics",
                      "Target aspect ratio for ultrawide (0=disabled, 1.7778=16:9, "
                      "2.3889=21:9, 3.5556=32:9)");

// Keep the startup flags and runtime cvar callback in sync. Otherwise the
// latter reinstates a 16:9 inset on Xenos for a deliberately full 4:3 view.
inline bool DanteFillDisplay(double aspect) noexcept {
#if defined(__ANDROID__)
  if (dantes::vertical::FullFrame()) return true;
#endif
  return aspect >= 1.7778;
}

class FpsOverlayDialog : public rex::ui::ImGuiDialog {
 public:
  explicit FpsOverlayDialog(rex::ui::ImGuiDrawer* drawer,
                            rex::graphics::CommandProcessor* command_processor)
      : rex::ui::ImGuiDialog(drawer),
        command_processor_(command_processor),
        last_time_(std::chrono::steady_clock::now()),
        last_guest_frame_count_(command_processor ? command_processor->counter() : 0) {}

 protected:
  void OnDraw(ImGuiIO& io) override {
    auto now = std::chrono::steady_clock::now();
    auto delta = std::chrono::duration<double, std::milli>(now - last_time_);
    last_time_ = now;

    uint64_t current_guest_frames =
        command_processor_ ? command_processor_->counter() : 0;
    uint64_t frames_delta = current_guest_frames - last_guest_frame_count_;
    last_guest_frame_count_ = current_guest_frames;

    double interval_ms = delta.count();
    double guest_fps = 0;
    double guest_ft_ms = 0;
    if (frames_delta > 0 && interval_ms > 0) {
      guest_fps = frames_delta * 1000.0 / interval_ms;
      guest_ft_ms = interval_ms / frames_delta;
    }

    frame_history_[history_idx_] = static_cast<float>(guest_ft_ms);
    history_idx_ = (history_idx_ + 1) % kHistorySize;

    if (smoothed_fps_ == 0.0) {
      smoothed_fps_ = guest_fps;
      smoothed_ft_ = guest_ft_ms;
    } else {
      smoothed_fps_ = smoothed_fps_ * 0.85 + guest_fps * 0.15;
      smoothed_ft_ = smoothed_ft_ * 0.85 + guest_ft_ms * 0.15;
    }

    g_guest_fps.store(static_cast<float>(smoothed_fps_), std::memory_order_relaxed);
    g_guest_frametime_ms.store(static_cast<float>(smoothed_ft_), std::memory_order_relaxed);

#if !defined(__ANDROID__)
    ImGui::SetNextWindowPos(ImVec2(8, 8), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.65f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 8));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4.0f);

    bool visible = true;
    if (ImGui::Begin("##fps_overlay", &visible,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                         ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                         ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoFocusOnAppearing)) {
      ImGui::SetWindowFontScale(2.0f);
      ImU32 fps_color = smoothed_fps_ >= 55.0f ? IM_COL32(80, 255, 80, 255) :
                       smoothed_fps_ >= 30.0f ? IM_COL32(255, 220, 60, 255) :
                                                IM_COL32(255, 80, 80, 255);
      ImGui::PushStyleColor(ImGuiCol_Text, fps_color);
      ImGui::Text("%.0f FPS", smoothed_fps_);
      ImGui::PopStyleColor();
      ImGui::SetWindowFontScale(1.0f);

      ImGui::SetWindowFontScale(1.3f);
      ImGui::Text("%.1f ms", smoothed_ft_);
      ImGui::SetWindowFontScale(1.0f);

      ImGui::Spacing();
      ImGui::PlotLines("##frametime", frame_history_.data(),
                       static_cast<int>(kHistorySize),
                       static_cast<int>(history_idx_), nullptr,
                       0.0f, 50.0f, ImVec2(220, 50));
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
#endif
  }

 private:
  static constexpr size_t kHistorySize = 120;
  std::array<float, kHistorySize> frame_history_{};
  size_t history_idx_ = 0;
  rex::graphics::CommandProcessor* command_processor_;
  std::chrono::steady_clock::time_point last_time_;
  uint64_t last_guest_frame_count_;
  double smoothed_fps_ = 0.0;
  double smoothed_ft_ = 0.0;
};

#include "touch_overlay.h"
#include "dantes_driver.h"
#include "dantes_iso_installer.h"
#if defined(DANTESINFERNO_NATIVE_RENDERER)
#include "renderer/renderer.h"
#include "renderer/renderer_config.h"
namespace renderer {
void SetNativeHooksActive(bool active) noexcept;
}
#endif

#include <atomic>
#include <mutex>
#include <rex/audio/audio_system.h>

namespace dantes {
inline std::mutex g_runtime_audio_mutex;
inline rex::audio::AudioSystem* g_runtime_audio_system = nullptr;

inline void SetEngineAudioPaused(bool paused) {
  std::lock_guard<std::mutex> lock(g_runtime_audio_mutex);
  if (!g_runtime_audio_system) return;
  if (paused) {
    g_runtime_audio_system->Pause();
  } else {
    g_runtime_audio_system->Resume();
  }
}

void ApplyPostGpuPluginConfig();
void FlushPersistentVkPipelineCache();
#if defined(__ANDROID__)
void SetXenosHostRenderingDisabled(bool disabled) noexcept;
bool IsXenosHostRenderingDisabled() noexcept;
void InstallAndroidFaultHandler() noexcept;

inline bool IsDirectoryWritable(const std::filesystem::path& dir) noexcept {
  if (dir.empty()) return false;
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  if (!std::filesystem::is_directory(dir, ec)) return false;
  const auto probe = dir / ".dantes_write_probe";
  std::FILE* fp = std::fopen(probe.c_str(), "wb");
  if (!fp) return false;
  std::fclose(fp);
  std::filesystem::remove(probe, ec);
  return true;
}

inline std::filesystem::path ResolveWritableUserDataRoot(
    const std::filesystem::path& game_root) {
  std::filesystem::path ext_base =
      !game_root.empty()
          ? game_root
          : std::filesystem::path("/storage/emulated/0/Android/data/com.dantesinferno.game/files");
  if (ext_base.filename() == "game") {
    ext_base = ext_base.parent_path();
  }
  const std::filesystem::path primary = ext_base / "user_data";
  if (IsDirectoryWritable(primary)) {
    return primary;
  }

  // Fallback for read-only external storage / third-party launchers (e.g. Android 15 / Recompa).
  if (const char* cfg_dir = std::getenv("DANTES_CONFIG_DIR"); cfg_dir && *cfg_dir) {
    const std::filesystem::path candidate = std::filesystem::path(cfg_dir) / "user_data";
    if (candidate != primary && IsDirectoryWritable(candidate)) {
      WriteBootDiagnosticLine("user_data fallback (config_dir): " + candidate.string());
      return candidate;
    }
  }
  if (const char* internal_dir = std::getenv("DANTES_INTERNAL_FILES_DIR");
      internal_dir && *internal_dir) {
    const std::filesystem::path candidate = std::filesystem::path(internal_dir) / "user_data";
    if (candidate != primary && IsDirectoryWritable(candidate)) {
      WriteBootDiagnosticLine("user_data fallback (internal): " + candidate.string());
      return candidate;
    }
  }
  const std::filesystem::path app_ext =
      "/storage/emulated/0/Android/data/com.dantesinferno.game/files/user_data";
  if (app_ext != primary && IsDirectoryWritable(app_ext)) {
    WriteBootDiagnosticLine("user_data fallback (app_ext): " + app_ext.string());
    return app_ext;
  }
  return primary;
}
#endif
}  // namespace dantes


class DantesInfernoApp : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;

  static std::unique_ptr<rex::ui::WindowedApp> Create(
      rex::ui::WindowedAppContext& ctx) {
    return std::unique_ptr<DantesInfernoApp>(new DantesInfernoApp(ctx, "dantes_inferno",
        PPCImageConfig));
  }

  void OnConfigurePaths(rex::PathConfig& paths) override {
    if (paths.game_data_root.empty()) {
      // Check environment override (e.g. passed from Android Activity/JNI)
      if (const char* env_root = std::getenv("DANTES_GAME_ROOT")) {
        std::filesystem::path p(env_root);
        std::error_code ec;
        if (std::filesystem::is_directory(p, ec)) {
          paths.game_data_root = p;
          REXLOG_INFO("PATHS: Found game_data_root via DANTES_GAME_ROOT: {}", p.string());
        } else if (!p.empty()) {
          paths.game_data_root = p;
        }
      }

      if (paths.game_data_root.empty()) {
        const std::filesystem::path candidates[] = {
            // Standard PC candidates
            rex::filesystem::GetExecutableFolder() / "game",
            std::filesystem::current_path() / "game",
            // Android storage candidates
            std::filesystem::path("/sdcard/DantesInferno/game"),
            std::filesystem::path("/sdcard/DantesInferno"),
            std::filesystem::path("/sdcard/Dantes Inferno"),
            std::filesystem::path("/storage/emulated/0/DantesInferno/game"),
            std::filesystem::path("/storage/emulated/0/DantesInferno"),
            std::filesystem::path("/storage/emulated/0/Dantes Inferno"),
            std::filesystem::path("/sdcard/Android/data/com.dantesinferno.game/files/game"),
            std::filesystem::path("/data/data/com.dantesinferno.game/files/game"),
        };
        for (const auto& candidate : candidates) {
          std::error_code ec;
          if (std::filesystem::is_directory(candidate, ec)) {
            paths.game_data_root = candidate;
            REXLOG_INFO("PATHS: Selected game_data_root: {}", candidate.string());
            break;
          }
        }
      }

      if (paths.game_data_root.empty()) {
        // Default target path if not yet created (for first-run ISO extraction)
#if defined(__ANDROID__)
        paths.game_data_root = "/storage/emulated/0/Android/data/com.dantesinferno.game/files/game";
#else
        paths.game_data_root = rex::filesystem::GetExecutableFolder() / "game";
#endif
        REXLOG_INFO("PATHS: Defaulted initial game_data_root to: {}", paths.game_data_root.string());
      }
    }

#if defined(__ANDROID__)
    // Ensure user_data_root and cache_root point to writable Android directories.
    // Without this, the SDK falls back to GetUserFolder() which resolves to /data
    // on Android (no $HOME set), creating "/data/.local" → Permission denied crash.
    if (paths.user_data_root.empty()) {
      std::filesystem::path root_hint = paths.game_data_root;
      if (const char* env_root = std::getenv("DANTES_GAME_ROOT"); env_root && *env_root) {
        root_hint = std::filesystem::path(env_root);
      }
      paths.user_data_root = dantes::ResolveWritableUserDataRoot(root_hint);
      REXLOG_INFO("PATHS: Android user_data_root set to: {}", paths.user_data_root.string());
    }
    if (paths.cache_root.empty()) {
      std::error_code ec;
      const char* internal_dir = std::getenv("DANTES_INTERNAL_FILES_DIR");
      std::filesystem::path internal_base =
          (internal_dir && *internal_dir)
              ? std::filesystem::path(internal_dir)
              : std::filesystem::path("/data/user/0/com.dantesinferno.game/files");
#if defined(DANTES_TU2_BUILD)
      std::filesystem::path internal_cache = internal_base / "shader_cache_tu2";
#else
      std::filesystem::path internal_cache = internal_base / "shader_cache";
#endif
      if (std::filesystem::create_directories(internal_cache, ec) ||
          std::filesystem::is_directory(internal_cache, ec)) {
        paths.cache_root = internal_cache;
      } else {
        paths.cache_root = paths.user_data_root.parent_path() / "cache";
        std::filesystem::create_directories(paths.cache_root, ec);
      }
      REXLOG_INFO("PATHS: Android cache_root set to: {}", paths.cache_root.string());
    }
    {
      const char* env_config_dir = std::getenv("DANTES_CONFIG_DIR");
      std::filesystem::path cfg_dir =
          (env_config_dir && *env_config_dir)
              ? std::filesystem::path(env_config_dir)
              : std::filesystem::path("/storage/emulated/0/Android/data/com.dantesinferno.game/files");
      paths.config_path = cfg_dir / "dantes_inferno.toml";
    }
#endif
  }

  std::optional<rex::PathConfig> OnFinalizePaths(
      const rex::PathConfig& defaults,
      std::function<void(rex::PathConfig)> resume) override {
    rex::PathConfig runtime_paths = defaults;
    const auto& game_root = runtime_paths.game_data_root;

#if defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_INFO, "DantesApp",
                        "OnFinalizePaths: game_root='%s', is_installed=%d",
                        game_root.string().c_str(),
                        dantes::IsGameDataInstalled(game_root) ? 1 : 0);
#endif

    const char* force_reinstall_env = std::getenv("DANTES_FORCE_ISO_REINSTALL");
    const bool force_iso_reinstall =
        (force_reinstall_env != nullptr && force_reinstall_env[0] == '1');
    if (!dantes::IsGameDataInstalled(game_root) || force_iso_reinstall) {
      if (const char* iso = std::getenv("DANTES_INSTALL_ISO");
          iso != nullptr && *iso != '\0') {
        std::string error;
#if defined(__ANDROID__)
        __android_log_print(ANDROID_LOG_INFO, "DantesApp",
                            "Attempting automatic install from DANTES_INSTALL_ISO='%s' to '%s' (force=%d)",
                            iso, game_root.string().c_str(), force_iso_reinstall ? 1 : 0);
#endif
        REXLOG_INFO("Installing game data from DANTES_INSTALL_ISO={} (force={})",
                    iso, force_iso_reinstall);
        dantes::WriteBootDiagnosticLine(std::string("ISO install started -> ") + game_root.string());
        if (!dantes::InstallGameDataFromIso(iso, game_root, nullptr, nullptr, error,
                                            force_iso_reinstall)) {
#if defined(__ANDROID__)
          __android_log_print(ANDROID_LOG_ERROR, "DantesApp",
                              "Automated game data installation failed: %s", error.c_str());
#endif
          dantes::SetLastBootError("ISO extraction failed: " + error);
          REXLOG_ERROR("Automated game data installation failed: {}", error);
          return std::nullopt;
        } else {
#if defined(__ANDROID__)
          __android_log_print(ANDROID_LOG_INFO, "DantesApp",
                              "Automated game data installation succeeded!");
          unsetenv("DANTES_FORCE_ISO_REINSTALL");
          unsetenv("DANTES_INSTALL_ISO");
#endif
          dantes::WriteBootDiagnosticLine("ISO install succeeded");
        }
      }
    }

    if (!dantes::IsGameDataInstalled(game_root)) {
#if defined(__ANDROID__)
      __android_log_print(ANDROID_LOG_WARN, "DantesApp",
                          "Game data still not installed at '%s'; launching disc image wizard",
                          game_root.string().c_str());
#endif
      REXLOG_INFO(
          "Dante's Inferno game data not found at {}; launching the "
          "disc image installer.",
          game_root.string());
      dantes::ShowIsoInstallWizard(imgui_drawer(), std::move(runtime_paths),
                                   std::move(resume));
      return std::nullopt;
    }

#if defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_INFO, "DantesApp",
                        "OnFinalizePaths returning valid runtime_paths! Game is ready to launch.");
#endif
    return runtime_paths;
  }

  void OnPreSetup(rex::RuntimeConfig& config) override {
    config.gpu_plugin = "xenos";

    REXCVAR_SET(input_backend, std::string("sdl"));


#if defined(__ANDROID__)
    // Disable SDK's ImGui touch & FPS overlays on Android: Java VirtualControllerLayout handles them
    // with zero ImGui per-frame UI-thread marshaling overhead.
    rex::cvar::SetFlagByName("show_touch_controls", "false");
    rex::cvar::SetFlagByName("show_fps_overlay", "false");
    rex::cvar::SetFlagByName("host_present_from_non_ui_thread", "false");
    rex::cvar::SetFlagByName("mnk_mode", "false");

    // Adreno/Mali Vulkan driver stability & performance: disable sparse residency, UNORM16 FSI fallback,
    // debug callbacks, and geometryShader/fillModeNonSolid/vertexPipelineStoresAndAtomics hard requirements
    // (ARM Mali-G57/G68/Valhall compatibility).
    rex::cvar::SetFlagByName("vulkan_require_geometry_shader", "false");
    rex::cvar::SetFlagByName("vulkan_require_fill_mode_non_solid", "false");
    rex::cvar::SetFlagByName("vulkan_require_vertex_pipeline_stores_and_atomics", "false");
    rex::cvar::SetFlagByName("gamma_render_target_as_unorm16", "false");
    rex::cvar::SetFlagByName("vulkan_sparse_shared_memory", "false");
    rex::cvar::SetFlagByName("vulkan_log_debug_messages", "false");
    rex::cvar::SetFlagByName("vulkan_validation_enabled", "false");
    rex::cvar::SetFlagByName("gpu_debug_markers", "false");
    rex::cvar::SetFlagByName("readback_resolve", "none");
    rex::cvar::SetFlagByName("vulkan_readback_resolve", "false");
    rex::cvar::SetFlagByName("native_2x_msaa", "false");
    rex::cvar::SetFlagByName("occlusion_query_enable", "false");
    rex::cvar::SetFlagByName("query_occlusion_fake_sample_count", "1000");
    rex::cvar::SetFlagByName("present_safe_area_x", "100");
    rex::cvar::SetFlagByName("present_safe_area_y", "100");
    rex::cvar::SetFlagByName("present_allow_overscan_cutoff", "false");
#else
    rex::cvar::SetFlagByName("mnk_mode", "true");
    rex::cvar::SetFlagByName("mnk_mouse", "true");
    rex::cvar::SetFlagByName("mnk_sensitivity", "1.5");
#endif

    rex::cvar::SetFlagByName("keybind_a", "Space");
    rex::cvar::SetFlagByName("keybind_b", "F");
    rex::cvar::SetFlagByName("keybind_x", "MouseLeft");
    rex::cvar::SetFlagByName("keybind_y", "E");
    rex::cvar::SetFlagByName("keybind_left_shoulder", "Q");
    rex::cvar::SetFlagByName("keybind_right_shoulder", "MouseRight");
    rex::cvar::SetFlagByName("keybind_left_trigger", "Shift");
    rex::cvar::SetFlagByName("keybind_right_trigger", "Ctrl");
    rex::cvar::SetFlagByName("keybind_lstick_up", "W");
    rex::cvar::SetFlagByName("keybind_lstick_down", "S");
    rex::cvar::SetFlagByName("keybind_lstick_left", "A");
    rex::cvar::SetFlagByName("keybind_lstick_right", "D");
    rex::cvar::SetFlagByName("keybind_lstick_press", "X");
    rex::cvar::SetFlagByName("keybind_rstick_up", "Up");
    rex::cvar::SetFlagByName("keybind_rstick_down", "Down");
    rex::cvar::SetFlagByName("keybind_rstick_left", "Left");
    rex::cvar::SetFlagByName("keybind_rstick_right", "Right");
    rex::cvar::SetFlagByName("keybind_rstick_press", "R");
    rex::cvar::SetFlagByName("keybind_dpad_up", "Shift+Up");
    rex::cvar::SetFlagByName("keybind_dpad_down", "Shift+Down");
    rex::cvar::SetFlagByName("keybind_dpad_left", "Shift+Left");
    rex::cvar::SetFlagByName("keybind_dpad_right", "Shift+Right");
    rex::cvar::SetFlagByName("keybind_back", "Tab");
    rex::cvar::SetFlagByName("keybind_start", "Escape");

    double target_aspect = REXCVAR_GET(ultrawide_target_aspect);
    if (target_aspect > 0.0) {
      g_ultrawide_target_aspect = static_cast<float>(target_aspect);
      if (DanteFillDisplay(target_aspect)) {
        rex::cvar::SetFlagByName("present_letterbox", "false");
        rex::cvar::SetFlagByName("present_render_pass_clear", "false");
        REXLOG_INFO("ULTRAWIDE: target_aspect={:.4f}, present_letterbox disabled",
                    target_aspect);
      } else {
        rex::cvar::SetFlagByName("present_letterbox", "true");
        REXLOG_INFO("ULTRAWIDE: target_aspect={:.4f}, present_letterbox enabled",
                    target_aspect);
      }
    } else {
      REXLOG_INFO("ULTRAWIDE: disabled (target_aspect={:.4f})", target_aspect);
    }
  }

  void OnPreLaunchModule() override {
    if (!runtime() || !runtime()->memory()) {
      dantes::SetLastBootError("Runtime memory unavailable before module launch.");
      return;
    }
    uint8_t* membase = runtime()->memory()->virtual_membase();
#if defined(DANTES_TU2_BUILD)
    g_guest_membase = membase;
    auto is_range_mapped = [&](uint32_t addr, uint32_t size) -> bool {
      auto* heap = runtime()->memory()->LookupHeap(addr);
      if (!heap) return false;
      auto access = heap->QueryRangeAccess(addr, addr + size - 1u);
      return (static_cast<uint32_t>(access) &
              static_cast<uint32_t>(rex::memory::PageAccess::kReadOnly)) != 0;
    };
    if (!membase || !is_range_mapped(0x82879110u, 4u)) {
      std::string msg =
          "Title Update 2 executable memory at 0x82879110 is not mapped. "
          "The selected default.xex may be an incompatible Base 1.0 or truncated XEX in " +
          game_data_root().string();
      dantes::SetLastBootError(msg);
      REXLOG_CRITICAL("{}", msg);
      return;
    }
    const uint32_t tu2_insn =
        rex::memory::load_and_swap<uint32_t>(membase + 0x82879110u);
    if (tu2_insn != 0x3C8082CEu) {
      char hexbuf[16];
      std::snprintf(hexbuf, sizeof(hexbuf), "0x%08X", tu2_insn);
      std::string msg =
          std::string("Title Update 2 executable marker mismatch (found ") + hexbuf +
          ", expected 0x3C8082CE at 0x82879110). Check default.xex / default.xexp in " +
          game_data_root().string();
      dantes::SetLastBootError(msg);
      REXLOG_CRITICAL("{}", msg);
      return;
    }
    if (!is_range_mapped(0x82CE68E4u, 4u)) {
      std::string msg =
          "Title Update 2 fiber slot at 0x82CE68E4 is not mapped in " +
          game_data_root().string();
      dantes::SetLastBootError(msg);
      REXLOG_CRITICAL("{}", msg);
      return;
    }
    // Clear TU2 fiber-switch callback slot (prevents save/load fiber crash)
    *reinterpret_cast<uint32_t*>(membase + 0x82CE68E4u) = 0u;
    dantes::RegisterTu2MissingFunctions(runtime()->function_dispatcher(), membase);
    dantes::WriteBootDiagnosticLine("OnPreLaunchModule(TU2): marker=0x3C8082CE OK");
#else
    auto* ptr = reinterpret_cast<uint32_t*>(membase + 0x82B101E4);
    *ptr = 0u;
#endif
  }

  void OnPostSetup() override {
#if defined(__ANDROID__)
    // Install AFTER Runtime::Setup()/MMIOHandler so normal GPU write-watches
    // have 0 ns overhead while unhandled SIGSEGV/SIGILL faults log PC/LR/guest
    // state and hand off to SIG_DFL instead of hanging forever at 0 FPS.
    dantes::InstallAndroidFaultHandler();
#endif
    if (runtime() && runtime()->input_system()) {
      // Single-player title: route virtual touch pad AND any physical Bluetooth/USB/launcher
      // gamepad to signed-in offline gamer profile user 0 (fixes "need to sign in to a gamer
      // profile" when starting with an external controller while the virtual joystick holds slot 0).
      static_cast<rex::input::InputSystem*>(runtime()->input_system())
          ->SetDeviceAssignment(std::make_unique<rex::input::SharedAssignment>());
      REXLOG_INFO("INPUT: SharedAssignment active (all controllers -> signed-in user 0)");
#if defined(__ANDROID__)
      dantes::WriteBootDiagnosticLine("Input: SharedAssignment active (all pads -> user 0)");
#endif
    }

    AutoInstallDlc();

    {
      std::lock_guard<std::mutex> lock(dantes::g_runtime_audio_mutex);
      auto* audio_sys = runtime() ? runtime()->audio_system() : nullptr;
      dantes::g_runtime_audio_system = static_cast<rex::audio::AudioSystem*>(audio_sys);
    }

    rex::chrono::Clock::set_guest_time_scalar(REXCVAR_GET(time_scalar));

    rex::cvar::RegisterChangeCallback("time_scalar",
        [](std::string_view, std::string_view new_value) {
          double scalar = std::stod(std::string(new_value));
          if (scalar < 0.0) scalar = 0.0;
          rex::chrono::Clock::set_guest_time_scalar(scalar);
        });

    rex::cvar::RegisterChangeCallback("ultrawide_target_aspect",
        [](std::string_view, std::string_view new_value) {
          double aspect = std::stod(std::string(new_value));
          g_ultrawide_target_aspect = static_cast<float>(aspect);
          if (DanteFillDisplay(aspect)) {
            rex::cvar::SetFlagByName("present_letterbox", "false");
          } else {
            rex::cvar::SetFlagByName("present_letterbox", "true");
          }
        });

    rex::cvar::RegisterChangeCallback("show_touch_controls",
        [this](std::string_view, std::string_view new_value) {
          bool show = (new_value == "true" || new_value == "1");
          if (show && !touch_overlay_ && imgui_drawer()) {
            touch_overlay_ = std::make_unique<TouchOverlayDialog>(imgui_drawer());
          } else if (!show && touch_overlay_) {
            touch_overlay_.reset();
          }
        });

    rex::ui::RegisterBind("bind_exit_game", "Alt+F4",
                          "Exit game to desktop", [this] {
      app_context().RequestDeferredQuit();
    });

    if (REXCVAR_GET(show_fps_overlay) && imgui_drawer()) {
      auto* gfx_sys = runtime() ? runtime()->graphics_system() : nullptr;
      auto* command_processor = gfx_sys
          ? static_cast<rex::graphics::GraphicsSystem*>(gfx_sys)->command_processor()
          : nullptr;
      fps_overlay_ = std::make_unique<FpsOverlayDialog>(imgui_drawer(), command_processor);
    }

    if (REXCVAR_GET(show_touch_controls) && imgui_drawer()) {
      touch_overlay_ = std::make_unique<TouchOverlayDialog>(imgui_drawer());
    }

    rex::ui::RegisterBind("bind_fps_overlay", "F1",
                          "Toggle FPS overlay", [this] {
      if (fps_overlay_) {
        fps_overlay_.reset();
      } else if (imgui_drawer()) {
        auto* gfx_sys = runtime() ? runtime()->graphics_system() : nullptr;
        auto* command_processor = gfx_sys
            ? static_cast<rex::graphics::GraphicsSystem*>(gfx_sys)->command_processor()
            : nullptr;
        fps_overlay_ = std::make_unique<FpsOverlayDialog>(imgui_drawer(), command_processor);
      }
    });

    rex::ui::RegisterBind("bind_fast_forward", "F2",
                          "Toggle 50x fast-forward", [this] {
      double current = REXCVAR_GET(time_scalar);
      bool fast = current > 1.0;
      double target = fast ? 1.0 : 50.0;
      rex::cvar::SetFlagByName("time_scalar", std::to_string(target));
      rex::chrono::Clock::set_guest_time_scalar(target);
      rex::cvar::SetFlagByName("vsync", fast ? "true" : "false");
    });

#if defined(DANTESINFERNO_NATIVE_RENDERER)
    if (rex::cvar::Query<std::string>("renderer") == "dante") {
      std::string err;
      const char* internal_dir = std::getenv("DANTES_INTERNAL_FILES_DIR");
      std::filesystem::path internal_base =
          (internal_dir && *internal_dir)
              ? std::filesystem::path(internal_dir)
              : std::filesystem::path("/data/user/0/com.dantesinferno.game/files");
#if defined(DANTES_TU2_BUILD)
      std::filesystem::path cache_dir = internal_base / "dante_native_cache_tu2";
#else
      std::filesystem::path cache_dir = internal_base / "dante_native_cache";
#endif
      std::error_code ec;
      std::filesystem::create_directories(cache_dir, ec);
      if (renderer::Start(window(), cache_dir, err)) {
        native_renderer_started_ = true;
#if defined(__ANDROID__)
        dantes::SetXenosHostRenderingDisabled(true);
#endif
        renderer::SetNativeHooksActive(true);
        dantes::WriteBootDiagnosticLine("Native renderer (DiligentCore/Vulkan) STARTED");
#if defined(__ANDROID__)
        __android_log_print(ANDROID_LOG_INFO, "DantesNative",
                            "Dante Native Renderer (DiligentCore/Vulkan) STARTED! cache=%s",
                            cache_dir.string().c_str());
#endif
      } else {
        renderer::SetNativeHooksActive(false);
#if defined(__ANDROID__)
        dantes::SetXenosHostRenderingDisabled(false);
        dantes::vertical::Configure(
            dantes::vertical::target.load(std::memory_order_relaxed), false,
            dantes::vertical::FullFrame());
#endif
        rex::cvar::SetFlagByName("renderer", "xenos");
        rex::cvar::SetFlagByName("gpu_host_rendering", "true");
        dantes::WriteBootDiagnosticLine("Native renderer FAILED (" + err + "); fell back to Xenos");
#if defined(__ANDROID__)
        __android_log_print(ANDROID_LOG_ERROR, "DantesNative",
                            "Dante Native Renderer FAILED (%s); falling back to Xenos!",
                            err.c_str());
#endif
      }
    } else {
      renderer::SetNativeHooksActive(false);
#if defined(__ANDROID__)
      dantes::SetXenosHostRenderingDisabled(false);
#endif
    }
#endif
  }

  void OnShutdown() override {
#if defined(DANTESINFERNO_NATIVE_RENDERER)
    renderer::SetNativeHooksActive(false);
#if defined(__ANDROID__)
    dantes::SetXenosHostRenderingDisabled(false);
#endif
    if (native_renderer_started_) {
      renderer::Stop();
      native_renderer_started_ = false;
    }
#endif
    {
      std::lock_guard<std::mutex> lock(dantes::g_runtime_audio_mutex);
      dantes::g_runtime_audio_system = nullptr;
    }
    rex::ui::UnregisterBind("bind_fast_forward");
    rex::ui::UnregisterBind("bind_fps_overlay");
    rex::ui::UnregisterBind("bind_exit_game");
    rex::cvar::UnregisterChangeCallbacks("time_scalar");
    rex::cvar::UnregisterChangeCallbacks("ultrawide_target_aspect");
    rex::cvar::UnregisterChangeCallbacks("show_touch_controls");
    touch_overlay_.reset();
    fps_overlay_.reset();
    rex::chrono::Clock::set_guest_time_scalar(1.0);
    rex::cvar::SetFlagByName("vsync", "true");
#if defined(__ANDROID__)
    dantes::driver::ShutdownDriver();
#endif
  }

 private:
  static bool IsValidDanteDlcStfs(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return false;
    const auto sz = std::filesystem::file_size(path, ec);
    if (ec || sz < 0x491u) return false;
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    uint8_t hdr[0x364];
    if (!f.read(reinterpret_cast<char*>(hdr), sizeof(hdr))) return false;
    const bool magic_ok =
        (std::memcmp(hdr, "LIVE", 4) == 0) ||
        (std::memcmp(hdr, "PIRS", 4) == 0) ||
        (std::memcmp(hdr, "CON ", 4) == 0);
    if (!magic_ok) return false;
    auto be32 = [&](size_t off) -> uint32_t {
      return (uint32_t(hdr[off]) << 24) | (uint32_t(hdr[off + 1]) << 16) |
             (uint32_t(hdr[off + 2]) << 8) | uint32_t(hdr[off + 3]);
    };
    const uint32_t content_type = be32(0x344);
    const uint32_t title_id = be32(0x360);
    return content_type == 0x00000002u && title_id == 0x454108CFu;
  }

  static size_t MirrorPreExtractedDlc(const std::filesystem::path& src_title_dir,
                                      const std::filesystem::path& dst_title_dir) {
    size_t mirrored = 0;
    std::error_code ec;
    const auto src_content = src_title_dir / "00000002";
    const auto src_headers = src_title_dir / "Headers" / "00000002";
    if (!std::filesystem::is_directory(src_content, ec)) return 0;
    const auto dst_content = dst_title_dir / "00000002";
    const auto dst_headers = dst_title_dir / "Headers" / "00000002";
    std::filesystem::create_directories(dst_content, ec);
    for (const auto& entry : std::filesystem::directory_iterator(src_content, ec)) {
      if (ec || !entry.is_directory(ec)) continue;
      const auto pkg_name = entry.path().filename();
      const auto target_pkg = dst_content / pkg_name;
      if (!std::filesystem::exists(target_pkg, ec)) {
        std::filesystem::copy(entry.path(), target_pkg,
                              std::filesystem::copy_options::recursive |
                                  std::filesystem::copy_options::skip_existing,
                              ec);
        if (!ec) ++mirrored;
      }
      const auto src_hdr = src_headers / (pkg_name.string() + ".header");
      if (std::filesystem::is_regular_file(src_hdr, ec)) {
        std::filesystem::create_directories(dst_headers, ec);
        const auto dst_hdr = dst_headers / (pkg_name.string() + ".header");
        if (!std::filesystem::exists(dst_hdr, ec)) {
          std::filesystem::copy_file(src_hdr, dst_hdr,
                                     std::filesystem::copy_options::skip_existing, ec);
        }
      }
    }
    return mirrored;
  }

  void AutoInstallDlc() {
    if (!runtime() || !runtime()->kernel_state()) return;
    auto* cm = runtime()->kernel_state()->content_manager();
    if (!cm) return;

    const auto user_root = runtime()->user_data_root();
    if (user_root.empty()) return;

    const auto title_ud_dir = user_root / "0000000000000000" / "454108CF";
    const auto content_ud_dir = title_ud_dir / "00000002";
    const auto headers_ud_dir = title_ud_dir / "Headers" / "00000002";
    const auto marker_path = user_root / ".dlc_installed";

    std::unordered_set<std::string> installed_markers;
    {
      std::ifstream in(marker_path);
      std::string line;
      while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (!line.empty()) installed_markers.insert(line);
      }
    }

    std::vector<std::filesystem::path> dlc_roots;
    auto add_dlc_root = [&](const std::filesystem::path& p) {
      std::error_code ec;
      if (p.empty() || !std::filesystem::is_directory(p, ec)) return;
      auto canon = std::filesystem::weakly_canonical(p, ec);
      const auto& key = ec ? p : canon;
      for (const auto& existing : dlc_roots) {
        if (existing == key) return;
      }
      dlc_roots.push_back(key);
    };

#if defined(__ANDROID__)
    if (const char* cfg_dir = std::getenv("DANTES_CONFIG_DIR"); cfg_dir && *cfg_dir) {
      add_dlc_root(std::filesystem::path(cfg_dir) / "dlc");
    }
    if (const char* internal_dir = std::getenv("DANTES_INTERNAL_FILES_DIR");
        internal_dir && *internal_dir) {
      add_dlc_root(std::filesystem::path(internal_dir) / "dlc");
    }
#endif
    if (!game_data_root().empty()) {
      add_dlc_root(game_data_root() / "dlc");
      if (game_data_root().has_parent_path()) {
        add_dlc_root(game_data_root().parent_path() / "dlc");
      }
    }
    if (user_root.has_parent_path()) {
      add_dlc_root(user_root.parent_path() / "dlc");
    }

    size_t newly_installed = 0;
    size_t mirrored = 0;
    bool marker_dirty = false;

    for (const auto& root : dlc_roots) {
      std::error_code ec;
      // 1. Pre-extracted Xenia content trees under <dlc>/0000000000000000/454108CF or <dlc>/454108CF
      mirrored += MirrorPreExtractedDlc(root / "0000000000000000" / "454108CF", title_ud_dir);
      mirrored += MirrorPreExtractedDlc(root / "454108CF", title_ud_dir);

      // 2. Standard STFS DLC files anywhere inside <dlc> (skip staging/hidden dirs)
      for (auto it = std::filesystem::recursive_directory_iterator(
               root, std::filesystem::directory_options::skip_permission_denied, ec);
           !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (it.depth() > 5) {
          it.disable_recursion_pending();
          continue;
        }
        const auto name = it->path().filename().string();
        if (!name.empty() && name[0] == '.') {
          if (it->is_directory(ec)) it.disable_recursion_pending();
          continue;
        }
        if (it->is_directory(ec)) {
          if (name == "Headers" || name == "0000000000000000") {
            it.disable_recursion_pending();
          }
          continue;
        }
        if (!IsValidDanteDlcStfs(it->path())) continue;

        const std::string pkg_id = name.substr(0, 42);
        const bool already_marked = installed_markers.count(pkg_id) > 0;
        const bool content_present = std::filesystem::is_directory(content_ud_dir / pkg_id, ec);
        const bool header_present =
            std::filesystem::is_regular_file(headers_ud_dir / (pkg_id + ".header"), ec);
        if (already_marked && content_present && header_present) {
          continue;
        }

        const auto res = cm->InstallContent(it->path());
        if (res == 0u) {
          ++newly_installed;
          installed_markers.insert(pkg_id);
          marker_dirty = true;
          REXLOG_INFO("DLC: installed STFS package '{}'", pkg_id);
        } else {
          REXLOG_WARN("DLC: InstallContent('{}') returned 0x{:08X}", name, uint32_t(res));
        }
      }
    }

    if (marker_dirty) {
      std::error_code ec;
      std::filesystem::create_directories(user_root, ec);
      std::ofstream out(marker_path, std::ios::trunc);
      if (out) {
        for (const auto& m : installed_markers) {
          out << m << "\n";
        }
      }
    }

    // The content manager owns package metadata. Only report incomplete imports.
    size_t packages = 0, missing_headers = 0;
    std::error_code scan_error;
    for (auto it = std::filesystem::directory_iterator(content_ud_dir, scan_error);
         !scan_error && it != std::filesystem::directory_iterator(); it.increment(scan_error)) {
      std::error_code ec;
      if (!it->is_directory(ec)) continue;
      ++packages;
      auto header = headers_ud_dir / (it->path().filename().string() + ".header");
      if (!std::filesystem::is_regular_file(header, ec)) ++missing_headers;
    }
    if (packages || newly_installed || mirrored) {
      REXLOG_INFO("DLC: installed={} mirrored={} folders={} missing_headers={}",
                  newly_installed, mirrored, packages, missing_headers);
#if defined(__ANDROID__)
      dantes::WriteBootDiagnosticLine(
          fmt::format("DLC: installed={} mirrored={} folders={} missing_headers={}",
                      newly_installed, mirrored, packages, missing_headers));
#endif
    }
  }

  std::unique_ptr<FpsOverlayDialog> fps_overlay_;
  std::unique_ptr<TouchOverlayDialog> touch_overlay_;
#if defined(DANTESINFERNO_NATIVE_RENDERER)
  bool native_renderer_started_ = false;
#endif
};

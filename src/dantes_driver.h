#pragma once

#include <string>

namespace dantes::driver {

struct DriverConfig {
  bool use_turnip = false;
  bool non_adreno = false;     // Android Mesa PanVK / RADV HAL package
  std::string driver_dir;      // Directory containing custom driver (e.g. /data/user/0/com.dantesinferno.game/files/custom_driver/)
  std::string driver_name;     // Soname of the driver (e.g. vulkan.adreno.so)
  std::string hook_lib_dir;    // Path to app's nativeLibraryDir
  bool enable_turbo = false;   // Force maximum Adreno GPU clocks (opt-in only; causes rapid overheating)
  bool disable_debug = true;   // Disable all debug logging
  bool a6xx_compat = false;    // Disable UBWC and apply Adreno 6xx workarounds
};

// Sets driver configuration (called via JNI from MainActivity)
void SetDriverConfig(const DriverConfig& config);

// Gets current driver configuration
const DriverConfig& GetDriverConfig();

// Initializes AdrenoTools Turnip driver and installs dlopen interception
bool InitializeDriver();

// Checks if Turnip driver is currently loaded and active
bool IsTurnipActive();

// Dynamically enables or disables AdrenoTools KGSL GPU Turbo (safe no-op if Turnip is inactive)
void SetGpuTurbo(bool enable);

// Cleanup on shutdown
void ShutdownDriver();

// Diagnostic only: creates a throwaway VkInstance to log GPU caps (BC texture support)
void LogTextureCompressionSupport();

}  // namespace dantes::driver

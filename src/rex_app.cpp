/**
 * @file        ui/rex_app.cpp
 * @brief       ReXApp implementation - compiled as part of the consumer executable
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include <rex/rex_app.h>
#include "menu_transition.h"

#include <cstdlib>
#include <dlfcn.h>

#include <rex/assert.h>
#include <rex/cvar.h>
#include <rex/ui/flags.h>
#include <rex/kernel/crt/heap.h>
#include <rex/filesystem.h>
#include <rex/logging/sink.h>
#include <rex/logging.h>
#include <rex/ui/overlay/achievement_toast.h>
#include <rex/ui/overlay/achievements_overlay.h>
#include <rex/ui/overlay/console_overlay.h>
#include <rex/ui/overlay/debug_overlay.h>
#include <rex/ui/overlay/settings_overlay.h>
#include <rex/audio/audio_system.h>
#include <rex/audio/sdl/sdl_audio_system.h>
#include <rex/input/input_system.h>
#include <rex/kernel/init.h>
#include <rex/string/numeric.h>
#include <rex/system.h>
#include <rex/system/achievement_manager.h>
#include <rex/system/gpu_plugin.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xthread.h>
#include <rex/ui/graphics_provider.h>
#include <rex/ui/keybinds.h>
#include <rex/version.h>

#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <filesystem>
#include <string_view>

REXCVAR_DEFINE_STRING(gpu_plugin, "", "GPU",
                      "GPU emulation plugin to load at startup (e.g. 'xenos'); empty disables "
                      "GPU emulation")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

#if defined(__ANDROID__)
#include <link.h>
#include <fcntl.h>
#include <linux/futex.h>
#include "android_frame_policy.h"
#include "renderer/menu_video.h"
#include <rex/graphics/graphics_system.h>
#include <rex/graphics/command_processor.h>
#include <rex/graphics/pipeline/shader/shader.h>
#include <rex/graphics/registers.h>
#include "android_audio_policy.h"
#include "dantes_iso_installer.h"
#include "boot_guard.h"
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <signal.h>
#include <ucontext.h>
#include <unistd.h>
#include <android/log.h>
#include <android/trace.h>
#include <pthread.h>
#include <elf.h>
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_events.h>
#include <rex/exception_handler.h>
#include <rex/ppc/context.h>
#include <rex/memory/utils.h>
#include <rex/system/thread_state.h>
#include <rex/thread.h>
#include <rex/platform.h>
#include <rex/platform/dynlib.h>
// rex/ui/renderdoc_api.h includes <renderdoc_app.h> when !REX_PLATFORM_MAC,
// while CMakeLists.txt does not expose rex::renderdoc's .../include/renderdoc dir.
// Pre-including renderdoc_api.h with REX_PLATFORM_MAC=1 forward-declares
// RENDERDOC_API_1_0_0 (exact same RenderDocAPI/VulkanInstance layout) and restores
// REX_PLATFORM_MAC before parsing any Vulkan headers.
#pragma push_macro("REX_PLATFORM_MAC")
#undef REX_PLATFORM_MAC
#define REX_PLATFORM_MAC 1
#include <rex/ui/renderdoc_api.h>
#pragma pop_macro("REX_PLATFORM_MAC")
#include <rex/ui/vulkan/device.h>
#include <rex/ui/vulkan/provider.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <cstring>
#include <cmath>
#include <cerrno>
#include <climits>
#include <ctime>

namespace dantes {
void ApplyPostGpuPluginConfig();
void FlushPersistentVkPipelineCache();
void FlushPersistentVkPipelineCacheAsync() noexcept;
void SetAdpfTargetFps(int target_fps) noexcept;
void SetAdpfPaused(bool paused) noexcept;
void SetAudioUserMuted(bool muted) noexcept;
void ObserveAudioCallbackEnter() noexcept;
void LogStallDiagnostics() noexcept;
void FastGuestFenceSpinWaitFixed(uint32_t tracker_addr, uint32_t wait_state) noexcept;
void FastGuestBarrierSpinWaitFixed(uint32_t& spin_count) noexcept;
void FastGuestIdleSpinWaitFixed(uint32_t& spin_count) noexcept;
void SignalSdlMainLoop() noexcept;
uint64_t SnapshotSdlMainLoopEpoch() noexcept;
void WaitSdlMainLoopSince(uint64_t seen_epoch, int timeout_ms) noexcept;
#if defined(DANTES_TU2_BUILD)
bool TryExecuteTu2UnresolvedThunk(uint32_t target, PPCContext& ctx, uint8_t* base) noexcept;
#else
bool TryExecuteBaseUnresolvedThunk(uint32_t target, PPCContext& ctx, uint8_t* base) noexcept;
#endif
void SetSdlUiThreadId(pid_t tid) noexcept;
bool IsSdlUiThread() noexcept;
void SetAndroidSurfaceAttached(bool attached);
void RequestAndroidSurfaceDetachSync();
void RequestAndroidSurfaceReattach();
void ProcessPendingAndroidSurfaceTransitions();
bool IsXenosHostRenderingDisabled() noexcept;
void NotifyNativeFramePresented() noexcept;
void ReportHudSceneFrame(uint32_t draws, bool fullscreen_video, uint32_t resolves) noexcept;
int GetHudSceneMode() noexcept;
void InstallAndroidFaultHandler() noexcept;
}  // namespace dantes
#if defined(DANTESINFERNO_NATIVE_RENDERER)
namespace renderer {
void SuspendSurface();
bool ResumeSurface();
void SavePsoCacheAsync();
bool RunWhenPrecompiled(std::function<void()> done);
}  // namespace renderer
#endif

namespace {

static std::mutex g_thread_tracking_mutex;
static std::unordered_set<pthread_t> g_active_threads;
static std::unordered_set<pthread_t> g_joined_or_detached_threads;

static int (*g_real_pthread_create)(pthread_t*, const pthread_attr_t*, void*(*)(void*), void*) = nullptr;
static int (*g_real_pthread_join)(pthread_t, void**) = nullptr;
static int (*g_real_pthread_detach)(pthread_t) = nullptr;

static bool IsPointerMapped(const void* ptr) {
  uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
  if (addr < 0x10000) return false;
  uintptr_t page_mask = sysconf(_SC_PAGESIZE) - 1;
  uintptr_t page = addr & ~page_mask;
  unsigned char vec = 0;
  return mincore(reinterpret_cast<void*>(page), 1, &vec) == 0;
}

#include <sys/resource.h>
#include <sched.h>

struct ThreadStartArg {
  void* (*real_start)(void*);
  void* real_arg;
  int detachstate;
};

static void ConfigurePerformanceThread() {
  // Keep normal SCHED_OTHER so Android EAS (Energy Aware Scheduler) dynamically scales clocks
  // and migrates the SDL/UI thread across cores without real-time busy-wait thermal runaway.
  setpriority(PRIO_PROCESS, 0, -6);
}

static void* PerformanceThreadWrapper(void* arg) {
  auto* t_arg = reinterpret_cast<ThreadStartArg*>(arg);
  void* (*real_start)(void*) = t_arg->real_start;
  void* real_arg = t_arg->real_arg;
  delete t_arg;

  // Do NOT call ConfigurePerformanceThread() here for worker/streaming/audio threads.
  // Pinning ALL threads to the big/prime cores with nice -10 causes them to fight
  // for the same cores, starves background texture streaming (causing white textures),
  // leaves LITTLE cores completely idle, and triggers severe thermal throttling.
  // The Android Linux scheduler with EAS (Energy Aware Scheduling) manages
  // thread distribution across big.LITTLE cores automatically.
  // ConfigurePerformanceThread() is only called once for the main thread in InitBionicPthreadFix.

  return real_start(real_arg);
}

static int HookedPthreadCreate(pthread_t* thread, const pthread_attr_t* attr, void* (*start_routine)(void*), void* arg) {
  int detachstate = PTHREAD_CREATE_JOINABLE;
  if (attr) {
    pthread_attr_getdetachstate(attr, &detachstate);
  }
  if (!g_real_pthread_create) {
    g_real_pthread_create = (int(*)(pthread_t*, const pthread_attr_t*, void*(*)(void*), void*))dlsym(RTLD_DEFAULT, "pthread_create");
  }

  auto* t_arg = new ThreadStartArg{start_routine, arg, detachstate};
  int res = g_real_pthread_create(thread, attr, &PerformanceThreadWrapper, t_arg);
  if (res == 0 && thread && *thread) {
    std::lock_guard<std::mutex> lock(g_thread_tracking_mutex);
    if (detachstate == PTHREAD_CREATE_JOINABLE) {
      // Erase any stale recycled pthread_t before recording as active so pthread_join
      // never returns early on a Bionic-reused handle (prevents UAF / Scudo abort).
      g_joined_or_detached_threads.erase(*thread);
      g_active_threads.insert(*thread);
    } else {
      g_active_threads.erase(*thread);
      g_joined_or_detached_threads.insert(*thread);
    }
  } else if (res != 0) {
    delete t_arg;
  }
  return res;
}

static int HookedPthreadDetach(pthread_t thread) {
  uintptr_t tval = static_cast<uintptr_t>(thread);
  if (tval < 0x10000) {
    __android_log_print(ANDROID_LOG_WARN, "BionicPthreadFix",
                        "Blocked pthread_detach on null/invalid ptr (%p)", reinterpret_cast<void*>(tval));
    return 0;
  }

  {
    std::lock_guard<std::mutex> lock(g_thread_tracking_mutex);
    if (g_joined_or_detached_threads.find(thread) != g_joined_or_detached_threads.end()) {
      __android_log_print(ANDROID_LOG_WARN, "BionicPthreadFix",
                          "Blocked duplicate pthread_detach on already joined/detached thread (%p)", reinterpret_cast<void*>(tval));
      return 0;
    }
  }

  if (!IsPointerMapped(reinterpret_cast<const void*>(tval))) {
    __android_log_print(ANDROID_LOG_WARN, "BionicPthreadFix",
                        "Blocked pthread_detach on unmapped memory (%p) to prevent Bionic abort", reinterpret_cast<void*>(tval));
    return 0;
  }

  if (!g_real_pthread_detach) {
    g_real_pthread_detach = (int(*)(pthread_t))dlsym(RTLD_DEFAULT, "pthread_detach");
  }

  int res = g_real_pthread_detach(thread);

  {
    std::lock_guard<std::mutex> lock(g_thread_tracking_mutex);
    g_active_threads.erase(thread);
    g_joined_or_detached_threads.insert(thread);
  }

  return res;
}

static int HookedPthreadJoin(pthread_t thread, void** retval) {
  uintptr_t tval = static_cast<uintptr_t>(thread);
  if (tval < 0x10000) {
    __android_log_print(ANDROID_LOG_WARN, "BionicPthreadFix",
                        "Blocked pthread_join on null/invalid ptr (%p)", reinterpret_cast<void*>(tval));
    if (retval) *retval = nullptr;
    return 0;
  }

  if (pthread_equal(thread, pthread_self())) {
    __android_log_print(ANDROID_LOG_WARN, "BionicPthreadFix",
                        "Blocked pthread_join on current thread (%p) to prevent deadlock", reinterpret_cast<void*>(tval));
    if (retval) *retval = nullptr;
    return EDEADLK;
  }

  {
    std::lock_guard<std::mutex> lock(g_thread_tracking_mutex);
    if (g_joined_or_detached_threads.find(thread) != g_joined_or_detached_threads.end()) {
      __android_log_print(ANDROID_LOG_WARN, "BionicPthreadFix",
                          "Blocked duplicate pthread_join on already joined/detached thread (%p)", reinterpret_cast<void*>(tval));
      if (retval) *retval = nullptr;
      return 0;
    }
  }

  // If the pointer memory is unmapped, it is a stale pointer that was freed/destroyed
  if (!IsPointerMapped(reinterpret_cast<const void*>(tval))) {
    __android_log_print(ANDROID_LOG_WARN, "BionicPthreadFix",
                        "Blocked pthread_join on unmapped memory (%p) to prevent Bionic abort", reinterpret_cast<void*>(tval));
    if (retval) *retval = nullptr;
    return 0;
  }

  if (!g_real_pthread_join) {
    g_real_pthread_join = (int(*)(pthread_t, void**))dlsym(RTLD_DEFAULT, "pthread_join");
  }

  int res = g_real_pthread_join(thread, retval);

  {
    std::lock_guard<std::mutex> lock(g_thread_tracking_mutex);
    g_active_threads.erase(thread);
    g_joined_or_detached_threads.insert(thread);
  }

  return res;
}

static int (*g_real_pthread_setname_np)(pthread_t, const char*) = nullptr;
static pid_t (*g_real_pthread_gettid_np)(pthread_t) = nullptr;

// =============================================================================
// Android ADPF (APerformanceHintManager / APerformanceHintSession) Integration
// =============================================================================
// Dynamically resolved from libandroid.so (Android 12+ / API 31+) so minSdk 26
// builds cleanly while driving Android 15 / HyperOS PowerHAL uclamp.min boosts
// on Presentation, GPU Commands, Main XThread, and SDLThread (unlocking Big/Prime
// cores from ~1.28 GHz idle-perceived clocks to 2.4-3.0 GHz during 3D combat).
struct AdpfState {
  using GetManagerFn = void* (*)();
  using CreateSessionFn = void* (*)(void*, const int32_t*, size_t, int64_t);
  using UpdateTargetFn = int (*)(void*, int64_t);
  using ReportActualFn = int (*)(void*, int64_t);
  using CloseSessionFn = void (*)(void*);
  using SetThreadsFn = int (*)(void*, const int32_t*, size_t);

  std::mutex mutex;
  bool resolved = false;
  bool available = false;
  bool creation_failed = false;
  void* manager = nullptr;
  void* session = nullptr;
  GetManagerFn pfn_get_manager = nullptr;
  CreateSessionFn pfn_create_session = nullptr;
  UpdateTargetFn pfn_update_target = nullptr;
  ReportActualFn pfn_report_actual = nullptr;
  CloseSessionFn pfn_close_session = nullptr;
  SetThreadsFn pfn_set_threads = nullptr;

  int32_t tids[8]{};
  size_t tid_count = 0;
  int64_t applied_target_ns = 14500000LL;
  std::atomic<int64_t> desired_target_ns{14500000LL};
  std::atomic<bool> threads_dirty{false};
  std::atomic<bool> target_dirty{false};
  std::atomic<bool> paused{false};
  int64_t last_present_ns = 0;
  uint64_t report_count = 0;
};

static AdpfState g_adpf;

static void ResolveAdpfLocked() noexcept {
  if (g_adpf.resolved) return;
  g_adpf.resolved = true;
  void* lib = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
  auto sym = [&](const char* name) -> void* {
    void* p = lib ? dlsym(lib, name) : nullptr;
    return p ? p : dlsym(RTLD_DEFAULT, name);
  };
  g_adpf.pfn_get_manager =
      reinterpret_cast<AdpfState::GetManagerFn>(sym("APerformanceHint_getManager"));
  g_adpf.pfn_create_session =
      reinterpret_cast<AdpfState::CreateSessionFn>(sym("APerformanceHint_createSession"));
  g_adpf.pfn_update_target = reinterpret_cast<AdpfState::UpdateTargetFn>(
      sym("APerformanceHint_updateTargetWorkDuration"));
  g_adpf.pfn_report_actual = reinterpret_cast<AdpfState::ReportActualFn>(
      sym("APerformanceHint_reportActualWorkDuration"));
  g_adpf.pfn_close_session =
      reinterpret_cast<AdpfState::CloseSessionFn>(sym("APerformanceHint_closeSession"));
  g_adpf.pfn_set_threads =
      reinterpret_cast<AdpfState::SetThreadsFn>(sym("APerformanceHint_setThreads"));

  if (g_adpf.pfn_get_manager && g_adpf.pfn_create_session &&
      g_adpf.pfn_update_target && g_adpf.pfn_report_actual && g_adpf.pfn_close_session) {
    g_adpf.manager = g_adpf.pfn_get_manager();
    g_adpf.available = (g_adpf.manager != nullptr);
  }
  __android_log_print(ANDROID_LOG_INFO, "DantesADPF",
                      "ADPF init: available=%d manager=%p setThreads=%d",
                      g_adpf.available ? 1 : 0, g_adpf.manager,
                      g_adpf.pfn_set_threads ? 1 : 0);
}

static void RegisterAdpfCriticalThread(pid_t tid, const char* role) noexcept {
  if (tid <= 0) return;
  std::lock_guard<std::mutex> lk(g_adpf.mutex);
  const int32_t t = static_cast<int32_t>(tid);
  for (size_t i = 0; i < g_adpf.tid_count; ++i) {
    if (g_adpf.tids[i] == t) return;
  }
  if (g_adpf.tid_count >= 8) return;
  g_adpf.tids[g_adpf.tid_count++] = t;
  g_adpf.threads_dirty.store(true, std::memory_order_release);
  __android_log_print(ANDROID_LOG_INFO, "DantesADPF",
                      "Registered critical thread '%s' tid=%d (total=%zu)",
                      role ? role : "?", static_cast<int>(t), g_adpf.tid_count);
}

static void AdpfOnFramePresented() noexcept {
  static thread_local bool t_sdl_registered = false;
  if (!t_sdl_registered) {
    t_sdl_registered = true;
    setpriority(PRIO_PROCESS, 0, -8);
    RegisterAdpfCriticalThread(gettid(), "SDLThread");
  }
  if (g_adpf.paused.load(std::memory_order_relaxed)) {
    g_adpf.last_present_ns = 0;
    return;
  }

  struct timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  const int64_t now_ns = static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
  const int64_t prev_ns = g_adpf.last_present_ns;
  g_adpf.last_present_ns = now_ns;

  if (g_adpf.threads_dirty.load(std::memory_order_acquire) ||
      g_adpf.target_dirty.load(std::memory_order_acquire) ||
      !g_adpf.resolved) {
    std::lock_guard<std::mutex> lk(g_adpf.mutex);
    ResolveAdpfLocked();
    if (!g_adpf.available || g_adpf.tid_count == 0) {
      g_adpf.threads_dirty.store(false, std::memory_order_release);
      g_adpf.target_dirty.store(false, std::memory_order_release);
      return;
    }
    const int64_t target_ns = g_adpf.desired_target_ns.load(std::memory_order_relaxed);
    const bool need_threads = g_adpf.threads_dirty.exchange(false, std::memory_order_acq_rel);
    const bool need_target = g_adpf.target_dirty.exchange(false, std::memory_order_acq_rel);

    if (!g_adpf.session) {
      if (g_adpf.creation_failed && !need_threads) return;
      g_adpf.session = g_adpf.pfn_create_session(
          g_adpf.manager, g_adpf.tids, g_adpf.tid_count, target_ns);
      g_adpf.creation_failed = !g_adpf.session;
      if (!g_adpf.session) {
        __android_log_print(ANDROID_LOG_WARN, "DantesADPF",
                            "Session unavailable for %zu threads, using Android scheduler", g_adpf.tid_count);
        return;
      }
      g_adpf.applied_target_ns = target_ns;
      __android_log_print(ANDROID_LOG_INFO, "DantesADPF",
                          "Created ADPF session=%p tids=%zu target=%.2f ms",
                          g_adpf.session, g_adpf.tid_count,
                          static_cast<double>(target_ns) * 1e-6);
    } else if (need_threads) {
      bool updated_in_place = false;
      if (g_adpf.pfn_set_threads) {
        updated_in_place =
            (g_adpf.pfn_set_threads(g_adpf.session, g_adpf.tids, g_adpf.tid_count) == 0);
      }
      if (!updated_in_place) {
        g_adpf.pfn_close_session(g_adpf.session);
        g_adpf.session = g_adpf.pfn_create_session(
            g_adpf.manager, g_adpf.tids, g_adpf.tid_count, target_ns);
        g_adpf.applied_target_ns = target_ns;
      } else if (need_target && target_ns != g_adpf.applied_target_ns) {
        g_adpf.pfn_update_target(g_adpf.session, target_ns);
        g_adpf.applied_target_ns = target_ns;
      }
      __android_log_print(ANDROID_LOG_INFO, "DantesADPF",
                          "Updated ADPF session=%p tids=%zu (in_place=%d) target=%.2f ms",
                          g_adpf.session, g_adpf.tid_count, updated_in_place ? 1 : 0,
                          static_cast<double>(target_ns) * 1e-6);
    } else if (need_target && target_ns != g_adpf.applied_target_ns) {
      g_adpf.pfn_update_target(g_adpf.session, target_ns);
      g_adpf.applied_target_ns = target_ns;
    }
  }

  if (g_adpf.session && g_adpf.pfn_report_actual && prev_ns > 0) {
    int64_t dt_ns = now_ns - prev_ns;
    if (dt_ns < 4000000LL) dt_ns = 4000000LL;
    if (dt_ns > 50000000LL) dt_ns = 50000000LL;
    g_adpf.pfn_report_actual(g_adpf.session, dt_ns);
    const uint64_t n = ++g_adpf.report_count;
    if (n == 60 || (n % 600) == 0) {
      __android_log_print(ANDROID_LOG_INFO, "DantesADPF",
                          "ADPF active: frames=%llu tids=%zu target=%.2fms actual=%.2fms",
                          static_cast<unsigned long long>(n), g_adpf.tid_count,
                          static_cast<double>(g_adpf.applied_target_ns) * 1e-6,
                          static_cast<double>(dt_ns) * 1e-6);
    }
  }
}

// Linux threads inherit the creator's affinity. Undo a Big-only parent
// mask for audio, jobs and streaming. Android cpusets still constrain this.
// A 6+2 SoC has efficiency CPUs at 4 and 5. A fixed mask for the 4+3+1
// layout would strand the audio mixer there. Only relax that mask when
// the kernel reports two clear capacity groups. Never poll during frames.
static bool IsSixPlusTwo(const unsigned* cap) noexcept {
  unsigned lo = cap[0], hi = cap[0];
  for (int i = 1; i < 6; ++i) {
    if (cap[i] < lo) lo = cap[i];
    if (cap[i] > hi) hi = cap[i];
  }
  return lo > 0 && hi * 100ull <= lo * 110ull &&
         cap[6] * 100ull >= hi * 120ull && cap[7] * 100ull >= hi * 120ull;
}

static bool FlexibleWorkers() noexcept {
  static const bool flexible = [] {
    if (sysconf(_SC_NPROCESSORS_CONF) != 8) return false;
    unsigned cap[8]{};
    for (int i = 0; i < 8; ++i) {
      char path[96];
      std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/cpu_capacity", i);
      FILE* f = std::fopen(path, "r");
      if (!f) return false;
      const int n = std::fscanf(f, "%u", &cap[i]);
      std::fclose(f);
      if (n != 1 || !cap[i]) return false;
    }
    const bool detected = IsSixPlusTwo(cap);
    if (detected) __android_log_print(ANDROID_LOG_INFO, "ThreadPriority",
        "CPU 6+2 detected: audio, streaming and job masks include both performance CPUs");
    return detected;
  }();
  return flexible;
}

static int WorkerAffinity(pid_t tid, cpu_set_t& mask) noexcept {
  if (FlexibleWorkers()) {
    CPU_SET(6, &mask);
    CPU_SET(7, &mask);
  }
  return sched_setaffinity(tid, sizeof(mask), &mask);
}

static void AllowWorkerCpus(pid_t tid, int limit = CPU_SETSIZE) noexcept {
  const long count = sysconf(_SC_NPROCESSORS_CONF);
  if (count < 8 || count > CPU_SETSIZE) return;
  cpu_set_t allowed;
  CPU_ZERO(&allowed);
  for (int i = 0; i < count && i < limit; ++i) CPU_SET(i, &allowed);
  if (limit == 6 || limit == 7) WorkerAffinity(tid, allowed);
  else sched_setaffinity(tid, sizeof(allowed), &allowed);
}

static int HookedPthreadSetNameNp(pthread_t thread, const char* name) {
  if (!g_real_pthread_setname_np) {
    g_real_pthread_setname_np = (int(*)(pthread_t, const char*))dlsym(RTLD_DEFAULT, "pthread_setname_np");
  }
  if (!g_real_pthread_gettid_np) {
    g_real_pthread_gettid_np = (pid_t(*)(pthread_t))dlsym(RTLD_DEFAULT, "pthread_gettid_np");
  }

  int res = g_real_pthread_setname_np ? g_real_pthread_setname_np(thread, name) : 0;

  if (name && *name) {
    pid_t tid = 0;
    if (pthread_equal(thread, pthread_self())) {
      tid = gettid();
    } else if (g_real_pthread_gettid_np) {
      uintptr_t tval = static_cast<uintptr_t>(thread);
      bool safe_handle = (tval >= 0x10000);
      if (safe_handle) {
        std::lock_guard<std::mutex> lock(g_thread_tracking_mutex);
        if (g_joined_or_detached_threads.find(thread) != g_joined_or_detached_threads.end()) {
          safe_handle = false;
        }
      }
      if (safe_handle && IsPointerMapped(reinterpret_cast<const void*>(tval))) {
        tid = g_real_pthread_gettid_np(thread);
      }
    }

    if (tid > 0) {
      if (strstr(name, "RwAudio") != nullptr ||
          strstr(name, "Dac") != nullptr ||
          strstr(name, "Audio Worker") != nullptr) {
        // Tier 1b: Recompiled PowerPC Audio DSP (RwAudioCore Dac) + XAudio2 Audio Worker.
        // Preserve CPU 4..5 on 4+3+1, let Android schedule on 4..7 on 6+2.
        int prio_res = setpriority(PRIO_PROCESS, tid, -18);
        int aff_res = -1;
        if (sysconf(_SC_NPROCESSORS_CONF) >= 8) {
          cpu_set_t cpuset;
          CPU_ZERO(&cpuset);
          CPU_SET(4, &cpuset);
          CPU_SET(5, &cpuset);
          aff_res = WorkerAffinity(tid, cpuset);
        }
        __android_log_print(ANDROID_LOG_INFO, "AudioPriority",
                            "Audio DSP thread '%s' (tid %d): nice -18 (res=%d, aff=%d)",
                            name, (int)tid, prio_res, aff_res);
      } else if (strstr(name, "XMA") != nullptr) {
        // Tier 1c: Dedicated XMA voice decoder thread (nice -14 on cpus 0..5).
        // Lightweight (~0.5% CPU); allow Big 4..5 for dialogue bursts while keeping 6..7 clean.
        int prio_res = setpriority(PRIO_PROCESS, tid, -14);
        int aff_res = -1;
        if (sysconf(_SC_NPROCESSORS_CONF) >= 8) {
          cpu_set_t cpuset;
          CPU_ZERO(&cpuset);
          for (int cpu = 0; cpu <= 5; ++cpu) {
            CPU_SET(cpu, &cpuset);
          }
          aff_res = WorkerAffinity(tid, cpuset);
        } else {
          AllowWorkerCpus(tid);
        }
        __android_log_print(ANDROID_LOG_INFO, "AudioPriority",
                            "XMA decoder thread '%s' (tid %d): nice -14 (res=%d, aff=%d)",
                            name, (int)tid, prio_res, aff_res);
      } else if (strstr(name, "Audio") != nullptr ||
                 strstr(name, "OpenSL") != nullptr ||
                 strstr(name, "AAudio") != nullptr ||
                 strstr(name, "AudioTrack") != nullptr ||
                 strstr(name, "SDLAudio") != nullptr) {
        AllowWorkerCpus(tid, 6);
        // Tier 1: Pure low-latency Audio delivery pipeline (nice -18 on cpus 0..5).
        int prio_res = setpriority(PRIO_PROCESS, tid, -18);
        __android_log_print(ANDROID_LOG_INFO, "AudioPriority",
                            "Elevated EAS priority for audio thread '%s' (tid %d): nice -18 (res=%d)",
                            name, (int)tid, prio_res);
      } else if (strstr(name, "EARS") != nullptr) {
        // Tier 1.5: EA Audio/VP6 Movie Streamer (nice -12 on Big cores 4..6).
        // Keeping EARS off slow Cortex-A510 LITTLE cores prevents cutscene stream starvation.
        int prio_res = setpriority(PRIO_PROCESS, tid, -12);
        int aff_res = -1;
        if (sysconf(_SC_NPROCESSORS_CONF) >= 8) {
          cpu_set_t cpuset;
          CPU_ZERO(&cpuset);
          for (int cpu = 4; cpu <= 6; ++cpu) CPU_SET(cpu, &cpuset);
          aff_res = WorkerAffinity(tid, cpuset);
        } else {
          AllowWorkerCpus(tid, 6);
        }
        __android_log_print(ANDROID_LOG_INFO, "AudioPriority",
                            "EARS streamer thread '%s' (tid %d): nice -12 (res=%d, aff=%d)",
                            name, (int)tid, prio_res, aff_res);
      } else if (strstr(name, "MoviePlayer") != nullptr) {
        dantes::menu::decoder.store(static_cast<uint32_t>(tid), std::memory_order_relaxed);
        // Tier 1.7: .vp6 cutscene video/audio demux & decode thread (nice -10 on Big cores 4..6).
        // Keeping MoviePlayer off slow LITTLE cores prevents .vp6 audio/video stream stalls.
        int prio_res = setpriority(PRIO_PROCESS, tid, -10);
        int aff_res = -1;
        if (sysconf(_SC_NPROCESSORS_CONF) >= 8) {
          cpu_set_t cpuset;
          CPU_ZERO(&cpuset);
          for (int cpu = 4; cpu <= 6; ++cpu) CPU_SET(cpu, &cpuset);
          aff_res = WorkerAffinity(tid, cpuset);
        } else {
          AllowWorkerCpus(tid, 6);
        }
        __android_log_print(ANDROID_LOG_INFO, "AudioPriority",
                            "Cutscene thread '%s' (tid %d): nice -10 (res=%d, aff=%d)",
                            name, (int)tid, prio_res, aff_res);
      } else if (strstr(name, "Presentation") != nullptr ||
                 strstr(name, "GPU Commands") != nullptr ||
                 strstr(name, "Main XThread") != nullptr ||
                 strstr(name, "Render") != nullptr ||
                 strstr(name, "DantesInferno") != nullptr) {
        // Tier 2: Core Game Simulation, Render and Presentation (SCHED_OTHER EAS + nice -8).
        // On >=8-core SoCs, allow ALL Big+Prime cores (4..7) so when HyperOS thermal-caps
        // Prime cpu7 down to 1.4 GHz, Presentation, GPU Commands, and Main XThread still have
        // three full Cortex-A710 Big cores (4, 5, 6) instead of contending on only 5..6.
        int prio_res = setpriority(PRIO_PROCESS, tid, -8);
        int aff_res = -1;
        if (sysconf(_SC_NPROCESSORS_CONF) >= 8) {
          cpu_set_t cpuset;
          CPU_ZERO(&cpuset);
          for (int cpu = 4; cpu <= 7; ++cpu) {
            CPU_SET(cpu, &cpuset);
          }
          aff_res = sched_setaffinity(tid, sizeof(cpuset), &cpuset);
        }
        if (strstr(name, "Presentation") != nullptr ||
            strstr(name, "GPU Commands") != nullptr ||
            strstr(name, "Main XThread") != nullptr) {
          RegisterAdpfCriticalThread(tid, name);
        }
        __android_log_print(ANDROID_LOG_INFO, "ThreadPriority",
                            "Elevated EAS+ADPF priority for core game thread '%s' (tid %d): nice -8 (res=%d, big_prime_aff=%d)",
                            name, (int)tid, prio_res, aff_res);
      } else if (strstr(name, "Job Manager") != nullptr) {
        // Tier 2.5: 3D physics/collision/animation combat worker jobs (nice -6).
        // On >=8-core SoCs, pin to Big cores (4..6) so combat physics/animation barriers
        // finish at full Cortex-A710 speed without dropping onto slow LITTLE cores (0..3)
        // or preempting Presentation/GPU Commands on Prime cpu7 or Audio (-18).
        int prio_res = setpriority(PRIO_PROCESS, tid, -6);
        int aff_res = -1;
        if (sysconf(_SC_NPROCESSORS_CONF) >= 8) {
          cpu_set_t cpuset;
          CPU_ZERO(&cpuset);
          for (int cpu = 4; cpu <= 6; ++cpu) {
            CPU_SET(cpu, &cpuset);
          }
          aff_res = WorkerAffinity(tid, cpuset);
        } else {
          AllowWorkerCpus(tid);
        }
        __android_log_print(ANDROID_LOG_INFO, "ThreadPriority",
                            "Combat worker '%s' (tid %d): nice -6 (res=%d, aff=%d)",
                            name, (int)tid, prio_res, aff_res);
      } else if (strstr(name, "GPU VSync") != nullptr) {
        // Tier 3b: Lightweight 60 Hz VBlank timer — keep on LITTLE cores (0..3) so it never
        // preempts Presentation, GPU Commands, or Main XThread on Big/Prime cores (4..7).
        setpriority(PRIO_PROCESS, tid, 0);
        if (sysconf(_SC_NPROCESSORS_CONF) >= 8) {
          cpu_set_t cpuset;
          CPU_ZERO(&cpuset);
          for (int cpu = 0; cpu <= 3; ++cpu) {
            CPU_SET(cpu, &cpuset);
          }
          sched_setaffinity(tid, sizeof(cpuset), &cpuset);
        }
      } else if (strstr(name, "Vulkan Storage") != nullptr) {
        // Tier 3c: Background disk cache storage writer — confine strictly to LITTLE cores (0..3) at nice +6.
        setpriority(PRIO_PROCESS, tid, 6);
        AllowWorkerCpus(tid, 4);
      } else if (strstr(name, "Vulkan Pipeline") != nullptr ||
                 strstr(name, "Shader") != nullptr) {
        // Tier 3a: Active async pipeline compilers — allow Big cores (0..6) at nice +2 so new
        // scene/cutscene shader transitions finish quickly without stealing thermal budget from
        // Audio (-18), EARS (-12), MoviePlayer (-10), Render (-8), or Jobs (-6).
        setpriority(PRIO_PROCESS, tid, 2);
        AllowWorkerCpus(tid, 7);
        __android_log_print(ANDROID_LOG_INFO, "ThreadPriority",
                            "Tuned shader compiler '%s' (tid %d): nice +2",
                            name, (int)tid);
      } else if (strstr(name, "TextureWorker") != nullptr) {
        // Tier 3a: Texture streaming worker for NPC close-ups, cinematics, and level transitions.
        // Elevated from nice +4 -> nice 0 on cpus 0..6 so facial/scene textures stream smoothly
        // on Big cores without ever preempting Prime cpu7 or Audio/EARS/Presentation.
        AllowWorkerCpus(tid, 7);
        int prio_res = setpriority(PRIO_PROCESS, tid, 0);
        __android_log_print(ANDROID_LOG_INFO, "ThreadPriority",
                            "Tuned streaming worker '%s' (tid %d): nice 0 (res=%d)",
                            name, (int)tid, prio_res);
      }
    }
  }

  return res;
}

// =============================================================================
// Event-Driven Targeted WaitMultiple, AlertableSleep, Adaptive MaybeYield,
// and Single-Open 2-ch Stereo Audio GOT Hooks
// =============================================================================
// Fixes four major Android bottlenecks inside prebuilt librexruntimerd.so:
// 1. PosixConditionBase::WaitMultiple & AlertableSleep poll in 1ms loops; our
//    per-slot WaiterSlot[64] + 64-bucket atomic filter wakes ONLY the exact
//    thread waiting on a signaled cv (zero global thundering herd -> <15% sys).
// 2. NtYieldExecution -> MaybeYield calls raw sched_yield(), causing guest
//    fence/VBlank spin-waits to burn 90-100% of a Prime core; adaptive backoff
//    keeps single yields at 0us while capping tight spin-waits at 50-200us.
// 3. SDLAudioDriver::Initialize opens 6ch 5.1 surround on Android then destroys
//    and reopens if <=2ch, leaving a zombie SDLAudioP15 thread spinning at 97%
//    CPU. Hooking SDL_OpenAudioDeviceStream opens 2ch Stereo on the very first
//    try (with this->channels_ = 2 for ReXGlue's clean 5.1->2.0 fold-down) and
//    skips destroy+reopen completely.

struct RawPosixCondVec {
  void** begin;
  void** end;
  void** cap;
};

using WaitMultipleResult = std::pair<rex::thread::WaitResult, size_t>;
using PosixWaitMultipleFn = WaitMultipleResult (*)(RawPosixCondVec*, bool, int64_t);
using RexWaitFn = rex::thread::WaitResult (*)(rex::thread::WaitHandle*, bool, int64_t);
using RexWaitMultipleFn = WaitMultipleResult (*)(rex::thread::WaitHandle**, size_t, bool, bool, int64_t);
using RexAlertableSleepFn = rex::thread::SleepResult (*)(int64_t);
using RexMaybeYieldFn = void (*)();
using ResolveIndirectFn = PPCFunc* (*)(uint32_t);
using QueueUserCallbackFn = void (*)(void*, void*);
using CvNotifyFn = void (*)(void*);
using SDLOpenAudioDeviceStreamFn = SDL_AudioStream* (*)(SDL_AudioDeviceID, const SDL_AudioSpec*, SDL_AudioStreamCallback, void*);
using SDLGetAudioDeviceFormatFn = bool (*)(SDL_AudioDeviceID, SDL_AudioSpec*, int*);
using SDLPutAudioStreamDataFn = bool (*)(SDL_AudioStream*, const void*, int);
using SDLPushEventFn = bool (*)(SDL_Event*);
using RexSleepUsFn = void (*)(int64_t);
using CreateGuestOutputPaintPipelineFn = VkPipeline (*)(void*, int32_t, VkRenderPass);
using XmaWriteRegisterFn = void (*)(void*, uint32_t, uint32_t);
using XmaContextEnableFn = void (*)(void*);
using XmaContextWorkFn = bool (*)(void*);
using HardwareConcurrencyFn = unsigned int (*)();
using TimerQueueQueueTimerFn = std::weak_ptr<void> (*)(void*, std::shared_ptr<void>);
using DisruptorWaitUntilPublishedTimedFn = size_t (*)(
    void*, size_t, size_t, const std::atomic<size_t>* const*,
    const std::chrono::steady_clock::time_point&);
using GpuExecuteInterruptFn = void (*)(void*, void*, uint32_t, uint64_t*, size_t);
using Open2Fn = int (*)(const char*, int);
using CloseFn = int (*)(int);
using PreadChkFn = ssize_t (*)(int, void*, size_t, off_t, size_t);
using PwriteChkFn = ssize_t (*)(int, const void*, size_t, off_t, size_t);

static PosixWaitMultipleFn g_real_posix_wait_multiple = nullptr;
static RexWaitFn g_real_rex_wait = nullptr;
static RexWaitMultipleFn g_real_rex_wait_multiple = nullptr;
static RexAlertableSleepFn g_real_alertable_sleep = nullptr;
static RexMaybeYieldFn g_real_maybe_yield = nullptr;
static RexMaybeYieldFn g_real_gpu_maybe_yield = nullptr;
static RexSleepUsFn g_real_gpu_sleep = nullptr;
static CreateGuestOutputPaintPipelineFn g_real_create_guest_output_paint_pipeline = nullptr;
static XmaWriteRegisterFn g_real_xma_write_register = nullptr;
static XmaContextEnableFn g_real_xma_context_enable = nullptr;
static XmaContextWorkFn g_real_xma_context_work = nullptr;
static HardwareConcurrencyFn g_real_hardware_concurrency = nullptr;
static TimerQueueQueueTimerFn g_real_timer_queue_queue_timer = nullptr;
static DisruptorWaitUntilPublishedTimedFn g_real_disruptor_wait_timed = nullptr;
static GpuExecuteInterruptFn g_real_gpu_execute_interrupt = nullptr;
static SDLPushEventFn g_real_sdl_push_event = nullptr;
static Open2Fn g_real_open_2 = nullptr;
static CloseFn g_real_close = nullptr;
static PreadChkFn g_real_pread_chk = nullptr;
static PwriteChkFn g_real_pwrite_chk = nullptr;

// Android v1.0.29 SDK fixes:
// 1. Bionic fopen("a+b") starts at EOF (unlike glibc/MSVC) -> rewind() in rex::filesystem::OpenFile
//    so ReXGlue's Xenos shader & pipeline storage actually loads on subsequent sessions.
// 2. Async-signal-safe lock-free page protection shadow for rex::memory::Protect/QueryProtect
//    so GPU write-watch faults never open/parse /proc/self/maps (~2,000+ VMAs on Android 15).
// 3. Dedicated 2nd Vulkan present queue (queue[1]) created inside VulkanDevice::CreateIfSupported
//    so vkQueuePresentKHR blocking in Android BufferQueue never holds queues[0]->mutex and never
//    serializes GPU Commands's vkQueueSubmit.
using RexOpenFileFn = FILE* (*)(const std::filesystem::path&, const std::string_view);
using RexAllocFixedFn = void* (*)(void*, size_t, rex::memory::AllocationType, rex::memory::PageAccess);
using RexDeallocFixedFn = bool (*)(void*, size_t, rex::memory::DeallocationType);
using RexProtectFn = bool (*)(void*, size_t, rex::memory::PageAccess, rex::memory::PageAccess*);
using RexQueryProtectFn = bool (*)(void*, size_t&, rex::memory::PageAccess&);
using RexMapFileViewFn = void* (*)(rex::memory::FileMappingHandle, void*, size_t, rex::memory::PageAccess, size_t);
using RexUnmapFileViewFn = bool (*)(rex::memory::FileMappingHandle, void*, size_t);
using VulkanDeviceCreateIfSupportedFn = std::unique_ptr<rex::ui::vulkan::VulkanDevice>(*)(
    const rex::ui::vulkan::VulkanInstance*, VkPhysicalDevice, bool, bool);

static RexOpenFileFn g_real_rex_open_file = nullptr;
static RexAllocFixedFn g_real_rex_alloc_fixed = nullptr;
static RexDeallocFixedFn g_real_rex_dealloc_fixed = nullptr;
static RexProtectFn g_real_rex_protect = nullptr;
static RexQueryProtectFn g_real_rex_query_protect = nullptr;
static RexMapFileViewFn g_real_rex_map_file_view = nullptr;
static RexUnmapFileViewFn g_real_rex_unmap_file_view = nullptr;
static VulkanDeviceCreateIfSupportedFn g_real_vk_device_create_if_supported = nullptr;

// Android v1.0.29 TU2/runtime stability GOT & vtable fixes (issues #4 & #11):
// 1. Null-object guards on KeWaitForSingleObject / KeWaitForMultipleObjects /
//    NtWaitForMultipleObjectsEx (TU2 can pass null wait object pointers -> SIGSEGV).
// 2. XLiveBaseApp::DispatchMessageSync case 0x0005000E (XUserFindUsers): return
//    X_E_SUCCESS with zero count so TU2 does not dereference null on failure.
// 3. XGetLanguage honors user_language cvar instead of hardcoded English (1).
using ImpPpcFn = void (*)(PPCContext&, uint8_t*);
using XLiveBaseDispatchSyncFn = uint32_t (*)(void*, uint32_t, uint32_t, uint32_t);

static ImpPpcFn g_real_imp_xget_language = nullptr;
static ImpPpcFn g_real_imp_ke_wait_single = nullptr;
static ImpPpcFn g_real_imp_ke_wait_multiple = nullptr;
static ImpPpcFn g_real_imp_nt_wait_multiple_ex = nullptr;
static XLiveBaseDispatchSyncFn g_real_xlivebase_dispatch_sync = nullptr;
static XLiveBaseDispatchSyncFn g_real_xgi_dispatch_sync = nullptr;

static std::atomic<uint32_t> g_null_wait_guard_hits{0};
static std::atomic<uint32_t> g_xuser_find_users_hits{0};
static std::atomic<uint32_t> g_xsession_leave_hits{0};
static std::atomic<bool> g_fault_handler_installed{false};
static char g_fault_log_path[512] = {};

static bool GuestWaitRangeReadable(uint32_t address, uint32_t size, bool write = false) noexcept {
  if (!address || !size || size - 1u > UINT32_MAX - address) return false;
  auto* mem = rex::system::kernel_memory();
  if (!mem) return false;
  auto* heap = mem->LookupHeap(address);
  if (!heap) return false;
  const auto access = heap->QueryRangeAccess(address, address + size - 1u);
  if (write) {
    return access == rex::memory::PageAccess::kReadWrite ||
           access == rex::memory::PageAccess::kExecuteReadWrite;
  }
  return (static_cast<uint32_t>(access) &
          static_cast<uint32_t>(rex::memory::PageAccess::kReadOnly)) != 0;
}

static uint32_t LoadGuestBe32(const uint8_t* base, uint32_t address) noexcept {
  uint32_t raw = 0;
  std::memcpy(&raw, base + address, sizeof(raw));
  return __builtin_bswap32(raw);
}

static void HookedImpXGetLanguage(PPCContext& ctx, uint8_t* /*base*/) {
  uint32_t lang = 1u;
  try {
    const uint32_t configured = rex::cvar::Query<uint32_t>("user_language");
    if (configured > 0u && configured < 13u) {
      lang = configured;
    }
  } catch (...) {
    lang = 1u;
  }
  ctx.r3.u64 = lang;
}

static void HookedImpKeWaitForSingleObject(PPCContext& ctx, uint8_t* base) {
  if (ctx.r3.u32 == 0u || !GuestWaitRangeReadable(ctx.r3.u32, 4u)) {
    const uint32_t n = g_null_wait_guard_hits.fetch_add(1, std::memory_order_relaxed) + 1u;
    if (n <= 16u) {
      __android_log_print(ANDROID_LOG_WARN, "DantesWaitGuard",
                          "Blocked null/unreadable KeWaitForSingleObject #%u (obj=0x%08X lr=0x%08X)",
                          n, ctx.r3.u32, static_cast<uint32_t>(ctx.lr));
    }
    if (n == 1u) {
      dantes::WriteBootDiagnosticLine(fmt::format(
          "WaitGuard: blocked null KeWaitForSingleObject obj=0x{:08X} lr=0x{:08X}",
          ctx.r3.u32, static_cast<uint32_t>(ctx.lr)));
    }
    ctx.r3.u64 = 0xC000000Du;  // X_STATUS_INVALID_PARAMETER
    return;
  }
  if (g_real_imp_ke_wait_single) {
    g_real_imp_ke_wait_single(ctx, base);
  } else {
    ctx.r3.u64 = 0xC000000Du;
  }
}

static void HookedImpKeWaitForMultipleObjects(PPCContext& ctx, uint8_t* base) {
  const uint32_t count = ctx.r3.u32;
  const uint32_t objects_ea = ctx.r4.u32;
  if (count > 0u) {
    bool bad = (count > 64u || objects_ea == 0u || !base ||
                !GuestWaitRangeReadable(objects_ea, count * 4u));
    uint32_t bad_idx = 0u;
    uint32_t bad_obj = 0u;
    if (!bad) {
      for (uint32_t i = 0; i < count; ++i) {
        const uint32_t obj_ea = LoadGuestBe32(base, objects_ea + i * 4u);
        if (obj_ea == 0u || !GuestWaitRangeReadable(obj_ea, 4u)) {
          bad = true;
          bad_idx = i;
          bad_obj = obj_ea;
          break;
        }
      }
    }
    if (bad) {
      const uint32_t n = g_null_wait_guard_hits.fetch_add(1, std::memory_order_relaxed) + 1u;
      if (n <= 16u) {
        __android_log_print(ANDROID_LOG_WARN, "DantesWaitGuard",
                            "Blocked invalid KeWaitForMultipleObjects #%u (count=%u arr=0x%08X idx=%u obj=0x%08X lr=0x%08X)",
                            n, count, objects_ea, bad_idx, bad_obj, static_cast<uint32_t>(ctx.lr));
      }
      if (n == 1u) {
        dantes::WriteBootDiagnosticLine(fmt::format(
            "WaitGuard: blocked KeWaitForMultipleObjects count={} arr=0x{:08X} idx={} obj=0x{:08X} lr=0x{:08X}",
            count, objects_ea, bad_idx, bad_obj, static_cast<uint32_t>(ctx.lr)));
      }
      ctx.r3.u64 = 0xC000000Du;  // X_STATUS_INVALID_PARAMETER
      return;
    }
  }
  if (g_real_imp_ke_wait_multiple) {
    g_real_imp_ke_wait_multiple(ctx, base);
  } else {
    ctx.r3.u64 = 0xC000000Du;
  }
}

static void HookedImpNtWaitForMultipleObjectsEx(PPCContext& ctx, uint8_t* base) {
  const uint32_t count = ctx.r3.u32;
  const uint32_t handles_ea = ctx.r4.u32;
  if (count > 0u && (count > 64u || handles_ea == 0u ||
                     !GuestWaitRangeReadable(handles_ea, count * 4u))) {
    const uint32_t n = g_null_wait_guard_hits.fetch_add(1, std::memory_order_relaxed) + 1u;
    if (n <= 16u) {
      __android_log_print(ANDROID_LOG_WARN, "DantesWaitGuard",
                          "Blocked invalid NtWaitForMultipleObjectsEx #%u (count=%u arr=0x%08X lr=0x%08X)",
                          n, count, handles_ea, static_cast<uint32_t>(ctx.lr));
    }
    ctx.r3.u64 = 0xC000000Du;  // X_STATUS_INVALID_PARAMETER
    return;
  }
  if (g_real_imp_nt_wait_multiple_ex) {
    g_real_imp_nt_wait_multiple_ex(ctx, base);
  } else {
    ctx.r3.u64 = 0xC000000Du;
  }
}

static void LogUnhandledXamAppMessage(const char* app_name,
                                      uint32_t message,
                                      uint32_t buffer_length) noexcept {
  static std::mutex mu;
  static std::array<uint64_t, 12> seen{};
  static size_t seen_count = 0;
  const uint64_t key =
      (static_cast<uint64_t>(app_name && app_name[1] == 'G' ? 1u : 0u) << 32) | message;
  std::lock_guard<std::mutex> lock(mu);
  for (size_t i = 0; i < seen_count; ++i) {
    if (seen[i] == key) return;
  }
  if (seen_count >= seen.size()) return;
  seen[seen_count++] = key;
  __android_log_print(ANDROID_LOG_INFO, "DantesXLive",
                      "%s: unhandled msg=0x%08X len=%u -> X_E_FAIL",
                      app_name ? app_name : "XApp", message, buffer_length);
  dantes::WriteBootDiagnosticLine(fmt::format("{}: unhandled msg=0x{:08X} len={}",
                                              app_name ? app_name : "XApp", message,
                                              buffer_length));
}

static uint32_t HookedXLiveBaseDispatchMessageSync(void* self,
                                                   uint32_t message,
                                                   uint32_t buffer_ptr,
                                                   uint32_t buffer_length) {
  if (message == 0x0005000Eu) {
    // XUserFindUsers (upstream xlivebase_app.cpp patch): return X_E_SUCCESS
    // with zero results; TU2 dereferences a null pointer on failure.
    if (buffer_ptr != 0u && buffer_length >= 4u &&
        GuestWaitRangeReadable(buffer_ptr, 4u, true)) {
      if (auto* mem = rex::system::kernel_memory()) {
        if (auto* dst = mem->TranslateVirtual<uint32_t*>(buffer_ptr)) {
          *dst = 0u;
        }
      }
    }
    const uint32_t n = g_xuser_find_users_hits.fetch_add(1, std::memory_order_relaxed) + 1u;
    if (n <= 4u) {
      __android_log_print(ANDROID_LOG_INFO, "DantesXLive",
                          "Handled XUserFindUsers (0x0005000E) #%u buf=0x%08X len=%u -> X_E_SUCCESS",
                          n, buffer_ptr, buffer_length);
      if (n == 1u) {
        dantes::WriteBootDiagnosticLine("XLiveBase: handled XUserFindUsers (0x0005000E) -> OK");
      }
    }
    return 0u;  // X_E_SUCCESS
  }
  const uint32_t res = g_real_xlivebase_dispatch_sync
                           ? g_real_xlivebase_dispatch_sync(self, message, buffer_ptr, buffer_length)
                           : 0x80004005u;  // X_E_FAIL
  if (res == 0x80004005u) {
    LogUnhandledXamAppMessage("XLiveBase", message, buffer_length);
  }
  return res;
}

static uint32_t HookedXgiAppDispatchMessageSync(void* self,
                                                uint32_t message,
                                                uint32_t buffer_ptr,
                                                uint32_t buffer_length) {
  if (message == 0x000B0013u) {
    // XGISessionLeaveLocal / XGISessionLeaveRemote (omitted in ReXGlue v0.10.0 xgi_app.cpp,
    // called by TU2 Trials of St. Lucia sub_828969E0 / sub_82664F40 on arena exit):
    // mirrors XGISessionJoin (0x000B0012) and XSessionEnd (0x000B0015) by returning X_E_SUCCESS.
    const uint32_t n = g_xsession_leave_hits.fetch_add(1, std::memory_order_relaxed) + 1u;
    if (n <= 4u) {
      __android_log_print(ANDROID_LOG_INFO, "DantesXLive",
                          "Handled XGISessionLeave (0x000B0013) #%u buf=0x%08X len=%u -> X_E_SUCCESS",
                          n, buffer_ptr, buffer_length);
      if (n == 1u) {
        dantes::WriteBootDiagnosticLine("XGI: handled XSessionLeave (0x000B0013) -> OK");
      }
    }
    return 0u;  // X_E_SUCCESS
  }
  const uint32_t res = g_real_xgi_dispatch_sync
                           ? g_real_xgi_dispatch_sync(self, message, buffer_ptr, buffer_length)
                           : 0x80004005u;  // X_E_FAIL
  if (res == 0x80004005u) {
    LogUnhandledXamAppMessage("XGI", message, buffer_length);
  }
  return res;
}

// Installed AFTER MMIOHandler via rex::arch::ExceptionHandler::Install().
// Never runs for handled GPU write-watch faults (0 ns normal overhead).
// When MMIOHandler returns false on an unhandled SIGSEGV/SIGILL, prebuilt
// librexruntimerd.so returns from its signal handler without restoring SIG_DFL,
// re-executing the faulting instruction forever (0 FPS silent hang). We log
// the exact host/guest context to last_boot.log + logcat and restore SIG_DFL so
// Android terminates cleanly with a real tombstone and last_abnormal_exit.log.
static bool AndroidUnhandledFaultHandler(rex::arch::Exception* ex, void* /*data*/) {
  static std::atomic<int> s_reports{0};
  const int rep = s_reports.fetch_add(1, std::memory_order_relaxed);
  if (rep < 3 && ex) {
    uint64_t pc = 0;
    uint64_t lr = 0;
    const auto* tc = ex->thread_context();
#if defined(__aarch64__)
    if (tc) {
      pc = tc->pc;
      lr = tc->x[30];
    }
#endif
    auto fmt_sym = [](uint64_t addr, char* out, size_t out_sz) {
      Dl_info info{};
      if (addr && dladdr(reinterpret_cast<void*>(addr), &info) && info.dli_fname) {
        const char* base_name = strrchr(info.dli_fname, '/');
        base_name = base_name ? base_name + 1 : info.dli_fname;
        const unsigned long long off =
            static_cast<unsigned long long>(addr - reinterpret_cast<uintptr_t>(info.dli_fbase));
        snprintf(out, out_sz, "%s+0x%llx%s%s", base_name, off,
                 info.dli_sname ? " " : "", info.dli_sname ? info.dli_sname : "");
      } else {
        snprintf(out, out_sz, "0x%llx", static_cast<unsigned long long>(addr));
      }
    };
    char pc_buf[192];
    char lr_buf[192];
    fmt_sym(pc, pc_buf, sizeof(pc_buf));
    fmt_sym(lr & 0x7FFFFFFFFFULL, lr_buf, sizeof(lr_buf));

    char guest_buf[256] = "guest=none";
    if (auto* ts = rex::runtime::ThreadState::Get()) {
      if (const auto* gctx = ts->context()) {
        snprintf(guest_buf, sizeof(guest_buf),
                 "guest lr=0x%08X ctr=0x%08X sp=0x%08X r3=0x%08X r4=0x%08X r5=0x%08X r6=0x%08X r31=0x%08X",
                 static_cast<uint32_t>(gctx->lr), gctx->ctr.u32, gctx->r1.u32,
                 gctx->r3.u32, gctx->r4.u32, gctx->r5.u32, gctx->r6.u32, gctx->r31.u32);
      }
    }

    const int code = static_cast<int>(ex->code());
    const int op = static_cast<int>(ex->access_violation_operation());
    const unsigned long long fault_addr = static_cast<unsigned long long>(ex->fault_address());
    __android_log_print(ANDROID_LOG_ERROR, "DantesFault",
                        "UNHANDLED FAULT code=%d op=%d addr=0x%016llX pc=%s lr=%s %s",
                        code, op, fault_addr, pc_buf, lr_buf, guest_buf);

    if (g_fault_log_path[0] != '\0') {
      int fd = ::open(g_fault_log_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
      if (fd >= 0) {
        char line[768];
        int n = snprintf(line, sizeof(line),
                         "UNHANDLED FAULT code=%d op=%d addr=0x%016llX pc=%s lr=%s %s\n",
                         code, op, fault_addr, pc_buf, lr_buf, guest_buf);
        if (n > 0) {
          const size_t to_write =
              static_cast<size_t>(n) < sizeof(line) ? static_cast<size_t>(n) : sizeof(line) - 1;
          (void)::write(fd, line, to_write);
        }
        ::close(fd);
      }
    }
  }

  // Restore SIG_DFL so re-executing the faulting instruction generates a clean
  // crash/tombstone instead of hanging forever at 0 FPS / 100% CPU.
  struct sigaction sa{};
  sa.sa_handler = SIG_DFL;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGSEGV, &sa, nullptr);
  sigaction(SIGILL, &sa, nullptr);
  return false;
}

static void AndroidAbortSignalHandler(int sig, siginfo_t* info, void* uctx_raw) {
  static std::atomic<int> s_abort_reports{0};
  const int rep = s_abort_reports.fetch_add(1, std::memory_order_relaxed);
  if (rep == 0) {
    uint64_t pc = 0;
    uint64_t lr = 0;
#if defined(__aarch64__)
    if (uctx_raw) {
      const auto* uc = static_cast<const ucontext_t*>(uctx_raw);
      pc = static_cast<uint64_t>(uc->uc_mcontext.pc);
      lr = static_cast<uint64_t>(uc->uc_mcontext.regs[30]);
    }
#else
    (void)uctx_raw;
#endif
    auto fmt_sym = [](uint64_t addr, char* out, size_t out_sz) {
      Dl_info dl{};
      if (addr && dladdr(reinterpret_cast<void*>(addr), &dl) && dl.dli_fname) {
        const char* base_name = strrchr(dl.dli_fname, '/');
        base_name = base_name ? base_name + 1 : dl.dli_fname;
        const unsigned long long off =
            static_cast<unsigned long long>(addr - reinterpret_cast<uintptr_t>(dl.dli_fbase));
        snprintf(out, out_sz, "%s+0x%llx%s%s", base_name, off,
                 dl.dli_sname ? " " : "", dl.dli_sname ? dl.dli_sname : "");
      } else {
        snprintf(out, out_sz, "0x%llx", static_cast<unsigned long long>(addr));
      }
    };
    char pc_buf[192];
    char lr_buf[192];
    fmt_sym(pc, pc_buf, sizeof(pc_buf));
    fmt_sym(lr & 0x7FFFFFFFFFULL, lr_buf, sizeof(lr_buf));

    char guest_buf[256] = "guest=none";
    if (auto* ts = rex::runtime::ThreadState::Get()) {
      if (const auto* gctx = ts->context()) {
        snprintf(guest_buf, sizeof(guest_buf),
                 "guest lr=0x%08X ctr=0x%08X sp=0x%08X r3=0x%08X r4=0x%08X r31=0x%08X",
                 static_cast<uint32_t>(gctx->lr), gctx->ctr.u32, gctx->r1.u32,
                 gctx->r3.u32, gctx->r4.u32, gctx->r31.u32);
      }
    }
    const int si_code = info ? info->si_code : 0;
    const pid_t tid = static_cast<pid_t>(syscall(SYS_gettid));
    __android_log_print(ANDROID_LOG_ERROR, "DantesFault",
                        "UNHANDLED SIGABRT sig=%d si_code=%d tid=%d pc=%s lr=%s %s",
                        sig, si_code, static_cast<int>(tid), pc_buf, lr_buf, guest_buf);

    if (g_fault_log_path[0] != '\0') {
      int fd = ::open(g_fault_log_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
      if (fd >= 0) {
        char line[768];
        int n = snprintf(line, sizeof(line),
                         "UNHANDLED SIGABRT sig=%d si_code=%d tid=%d pc=%s lr=%s %s\n",
                         sig, si_code, static_cast<int>(tid), pc_buf, lr_buf, guest_buf);
        if (n > 0) {
          const size_t to_write =
              static_cast<size_t>(n) < sizeof(line) ? static_cast<size_t>(n) : sizeof(line) - 1;
          (void)::write(fd, line, to_write);
        }
        ::close(fd);
      }
    }
  }

  struct sigaction sa{};
  sa.sa_handler = SIG_DFL;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGABRT, &sa, nullptr);
  raise(SIGABRT);
}

// Dedicated 2nd Vulkan queue state for non-blocking Android BufferQueue presentation.
static_assert(sizeof(rex::ui::vulkan::VulkanDevice::QueueFamily) == 0x20,
              "VulkanDevice::QueueFamily ABI mismatch with librexruntimerd.so");
static_assert(offsetof(rex::ui::vulkan::VulkanDevice::Queue, queue) == 0x28,
              "VulkanDevice::Queue ABI mismatch with librexruntimerd.so");
static std::mutex g_vk_create_dev_mutex;
static const rex::ui::vulkan::VulkanInstance* g_vk_creating_inst = nullptr;
static PFN_vkCreateDevice g_real_inst_create_device = nullptr;
static PFN_vkEnumerateDeviceExtensionProperties g_real_inst_enum_dev_exts = nullptr;
static std::atomic<uint32_t> g_vk_device_create_attempts{0};
static std::atomic<int32_t> g_vk_last_create_device_result{0};
static std::string g_vk_last_init_detail;
static std::atomic<uint32_t> g_xenos_frame_draws{0};
static std::atomic<int> g_hud_scene_mode{0};
static VkDevice g_vk_present_queue_2_device = VK_NULL_HANDLE;
static uint32_t g_vk_present_queue_2_family = UINT32_MAX;
static VkQueue g_vk_present_queue_2 = VK_NULL_HANDLE;
static VkQueue g_vk_gfx_queue_0 = VK_NULL_HANDLE;
static std::recursive_mutex* g_vk_gfx_queue_0_mutex = nullptr;
static std::mutex g_vk_present_queue_2_mutex;
static std::atomic<uint64_t> g_vk_present_queue_2_presents{0};
static std::atomic<uint64_t> g_vk_present_queue_0_presents{0};
static std::atomic<uint64_t> g_vk_openfile_rewinds{0};
static std::atomic<uint64_t> g_vk_cmdpool_transient_stripped{0};
static std::atomic<uint64_t> g_shadow_hits{0};
static std::atomic<uint64_t> g_shadow_misses{0};
static std::atomic<VkPipelineStageFlags> g_vk_extra_shader_stages{0};

// Async-signal-safe lock-free page protection shadow for large guest memory arenas (>= 16 MiB).
// Read/written inside SIGSEGV write-watch handlers with zero locks and zero heap allocations.
// Memory::Initialize() maps 9 guest views (view[2]=16 MiB, view[5..8]=four 512 MiB physical/GPU
// views; total ~1.12 MiB shadow). Use 64 slots so probing retries never starve physical views.
static constexpr uint8_t kShadowUnknown = 0xFFu;
static constexpr uint32_t kMaxShadowArenas = 64u;
static constexpr size_t kMinShadowArenaBytes = 16u * 1024u * 1024u;
struct ShadowArena {
  std::atomic<uintptr_t> begin{0};
  std::atomic<uintptr_t> end{0};
  std::atomic<bool> active{false};
  size_t page_size = 4096;
  std::atomic<uint8_t>* pages = nullptr;
};
static ShadowArena g_shadow_arenas[kMaxShadowArenas]{};
static std::atomic<uint32_t> g_shadow_arena_count{0};
static std::atomic<uint32_t> g_shadow_miss_logs{0};
static std::mutex g_shadow_register_mutex;

static inline bool ShadowClipArena(const ShadowArena& a,
                                   uintptr_t base,
                                   size_t length,
                                   size_t& first,
                                   size_t& last) noexcept {
  if (!a.active.load(std::memory_order_acquire) || !a.pages || length == 0 ||
      base > UINTPTR_MAX - length) {
    return false;
  }
  const uintptr_t ab = a.begin.load(std::memory_order_relaxed);
  const uintptr_t ae = a.end.load(std::memory_order_relaxed);
  uintptr_t b = base;
  uintptr_t e = base + length;
  if (e <= ab || b >= ae) return false;
  if (b < ab) b = ab;
  if (e > ae) e = ae;
  first = (b - ab) / a.page_size;
  last = (e - ab + a.page_size - 1u) / a.page_size;
  const size_t max_pages = (ae - ab) / a.page_size;
  if (last > max_pages) last = max_pages;
  return first < last;
}

static inline void ShadowSet(void* base, size_t length, uint8_t value) noexcept {
  const uint32_t count = g_shadow_arena_count.load(std::memory_order_acquire);
  const uintptr_t addr = reinterpret_cast<uintptr_t>(base);
  for (uint32_t idx = 0; idx < count; ++idx) {
    const ShadowArena& a = g_shadow_arenas[idx];
    size_t first = 0, last = 0;
    if (!ShadowClipArena(a, addr, length, first, last)) continue;
    for (size_t i = first; i < last; ++i) {
      a.pages[i].store(value, std::memory_order_relaxed);
    }
  }
}

static inline void ShadowFillUnknown(void* base, size_t length, uint8_t value) noexcept {
  const uint32_t count = g_shadow_arena_count.load(std::memory_order_acquire);
  const uintptr_t addr = reinterpret_cast<uintptr_t>(base);
  for (uint32_t idx = 0; idx < count; ++idx) {
    const ShadowArena& a = g_shadow_arenas[idx];
    size_t first = 0, last = 0;
    if (!ShadowClipArena(a, addr, length, first, last)) continue;
    for (size_t i = first; i < last; ++i) {
      uint8_t expected = kShadowUnknown;
      a.pages[i].compare_exchange_strong(expected, value, std::memory_order_relaxed);
    }
  }
}

static inline bool ShadowGet(void* address, rex::memory::PageAccess& access, size_t* run) noexcept {
  const uint32_t count = g_shadow_arena_count.load(std::memory_order_acquire);
  const uintptr_t addr = reinterpret_cast<uintptr_t>(address);
  for (uint32_t idx = 0; idx < count; ++idx) {
    const ShadowArena& a = g_shadow_arenas[idx];
    if (!a.active.load(std::memory_order_acquire) || !a.pages) continue;
    const uintptr_t ab = a.begin.load(std::memory_order_relaxed);
    const uintptr_t ae = a.end.load(std::memory_order_relaxed);
    if (addr < ab || addr >= ae) continue;
    const size_t i = (addr - ab) / a.page_size;
    const uint8_t v = a.pages[i].load(std::memory_order_relaxed);
    if (v == kShadowUnknown) return false;
    access = static_cast<rex::memory::PageAccess>(v);
    if (run) {
      const size_t total_pages = (ae - ab) / a.page_size;
      size_t j = i + 1u;
      const size_t cap = std::min(total_pages, i + 256u);
      while (j < cap && a.pages[j].load(std::memory_order_relaxed) == v) ++j;
      *run = ab + j * a.page_size - addr;
    }
    return true;
  }
  return false;
}

static inline void ShadowDeactivate(void* base, size_t length) noexcept {
  if (!base || length < kMinShadowArenaBytes) return;
  const uintptr_t b = reinterpret_cast<uintptr_t>(base);
  if (b > UINTPTR_MAX - length) return;
  const uintptr_t e = b + length;
  const uint32_t count = g_shadow_arena_count.load(std::memory_order_acquire);
  for (uint32_t idx = 0; idx < count; ++idx) {
    ShadowArena& a = g_shadow_arenas[idx];
    const uintptr_t ab = a.begin.load(std::memory_order_relaxed);
    const uintptr_t ae = a.end.load(std::memory_order_relaxed);
    if (a.active.load(std::memory_order_relaxed) && b <= ab && e >= ae) {
      a.active.store(false, std::memory_order_release);
    }
  }
}

static void MaybeRegisterShadowArena(void* base, size_t length, uint8_t init_value) {
  if (!base || length < kMinShadowArenaBytes) return;
  const uintptr_t b = reinterpret_cast<uintptr_t>(base);
  if (b > UINTPTR_MAX - length) return;
  const uintptr_t e = b + length;
  std::lock_guard<std::mutex> lk(g_shadow_register_mutex);
  const size_t pg = static_cast<size_t>(sysconf(_SC_PAGESIZE));
  if (pg == 0 || (pg & (pg - 1u)) != 0) return;
  const uintptr_t aligned_b = b & ~(pg - 1u);
  const uintptr_t aligned_e = (e + pg - 1u) & ~(pg - 1u);
  const size_t num_pages = (aligned_e - aligned_b) / pg;
  if (num_pages == 0 || num_pages > (2u * 1024u * 1024u)) return;  // Cap at 8 GiB / 2 MiB shadow
  const uint32_t cur = g_shadow_arena_count.load(std::memory_order_relaxed);
  for (uint32_t idx = 0; idx < cur; ++idx) {
    ShadowArena& a = g_shadow_arenas[idx];
    const uintptr_t ab = a.begin.load(std::memory_order_relaxed);
    const uintptr_t ae = a.end.load(std::memory_order_relaxed);
    if (a.pages && aligned_b >= ab && aligned_e <= ae) {
      if (a.active.load(std::memory_order_relaxed)) {
        ShadowSet(base, length, init_value);
        return;
      }
      if (aligned_b == ab && aligned_e == ae) {
        for (size_t i = 0; i < num_pages; ++i) {
          a.pages[i].store(init_value, std::memory_order_relaxed);
        }
        a.active.store(true, std::memory_order_release);
        __android_log_print(ANDROID_LOG_INFO, "DantesMemShadow",
                            "Reactivated protection shadow #%u: [%p..%p) (%zu pages, init=%u)",
                            idx, reinterpret_cast<void*>(aligned_b),
                            reinterpret_cast<void*>(aligned_e), num_pages,
                            static_cast<unsigned>(init_value));
        return;
      }
    }
  }
  if (cur >= kMaxShadowArenas) {
    __android_log_print(ANDROID_LOG_WARN, "DantesMemShadow",
                        "Shadow arena table FULL (%u); dropped [%p..%p)",
                        cur, reinterpret_cast<void*>(aligned_b),
                        reinterpret_cast<void*>(aligned_e));
    return;
  }
  auto* table = new (std::nothrow) std::atomic<uint8_t>[num_pages];
  if (!table) return;
  for (size_t i = 0; i < num_pages; ++i) {
    table[i].store(init_value, std::memory_order_relaxed);
  }
  g_shadow_arenas[cur].begin.store(aligned_b, std::memory_order_relaxed);
  g_shadow_arenas[cur].end.store(aligned_e, std::memory_order_relaxed);
  g_shadow_arenas[cur].page_size = pg;
  g_shadow_arenas[cur].pages = table;
  g_shadow_arenas[cur].active.store(true, std::memory_order_release);
  g_shadow_arena_count.store(cur + 1u, std::memory_order_release);
  __android_log_print(ANDROID_LOG_INFO, "DantesMemShadow",
                      "Registered lock-free protection shadow #%u: [%p..%p) (%zu pages, init=%u)",
                      cur, reinterpret_cast<void*>(aligned_b), reinterpret_cast<void*>(aligned_e),
                      num_pages, static_cast<unsigned>(init_value));
}

static FILE* HookedRexOpenFile(const std::filesystem::path& path, const std::string_view mode) {
  FILE* f = g_real_rex_open_file ? g_real_rex_open_file(path, mode) : nullptr;
  if (f && mode.find('a') != std::string_view::npos) {
    // Bionic starts "a+" streams at EOF instead of offset 0 like glibc/MSVC.
    // Rewind so VulkanPipelineCache reads existing Xenos shader/pipeline storage headers.
    ::rewind(f);
    const uint64_t n = g_vk_openfile_rewinds.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= 8) {
      __android_log_print(ANDROID_LOG_INFO, "DantesVkCache",
                          "Rewound Bionic 'a+' OpenFile #%llu: %s (mode=%.*s)",
                          static_cast<unsigned long long>(n), path.c_str(),
                          static_cast<int>(mode.size()), mode.data());
    }
  }
  return f;
}

// Older kernels can treat MAP_FIXED_NOREPLACE as a hint. Never report
// success for a different address: the guest heap will fill the original
// range, which may still contain guard pages from a released thread.
static std::atomic<uintptr_t> g_stack_view{0};
static void* HookedRexAllocFixed(void* base_address,
                                 size_t length,
                                 rex::memory::AllocationType allocation_type,
                                 rex::memory::PageAccess access) {
  const uintptr_t view = g_stack_view.load(std::memory_order_acquire);
  const uintptr_t addr = reinterpret_cast<uintptr_t>(base_address);
  if (view && addr >= view + 0x30000000u && addr < view + 0x3F000000u &&
      length && length <= view + 0x3F000000u - addr &&
      ((addr | length) & 0xFFFFu) == 0 &&
      allocation_type == rex::memory::AllocationType::kCommit &&
      access == rex::memory::PageAccess::kReadWrite) {
    // The 64 KiB stack heap is already reserved by MapFileView. Recommit
    // only this allocation. XThread sets both guards again after Fill.
    if (::mprotect(base_address, length, PROT_READ | PROT_WRITE) != 0) return nullptr;
    ShadowSet(base_address, length, static_cast<uint8_t>(access));
    return base_address;
  }
  void* res = g_real_rex_alloc_fixed
                  ? g_real_rex_alloc_fixed(base_address, length, allocation_type, access)
                  : nullptr;
  if (base_address && res && res != base_address) {
    ::munmap(res, length);
    // On those kernels this also happens for non-stack guest pages. Only
    // change access inside a live reservation that we already track.
    if (allocation_type != rex::memory::AllocationType::kCommit || !g_real_rex_protect)
      return nullptr;
    bool mapped = false;
    const auto count = g_shadow_arena_count.load(std::memory_order_acquire);
    for (uint32_t i = 0; i < count; ++i) {
      const auto& arena = g_shadow_arenas[i];
      if (!arena.active.load(std::memory_order_acquire)) continue;
      const uintptr_t end = arena.end.load(std::memory_order_relaxed);
      if (addr >= arena.begin.load(std::memory_order_relaxed) && addr < end &&
          length <= end - addr) { mapped = true; break; }
    }
    if (!mapped || !g_real_rex_protect(base_address, length, access, nullptr)) return nullptr;
    res = base_address;
  }
  if (res) {
    const uint8_t val = (allocation_type == rex::memory::AllocationType::kReserve)
                            ? static_cast<uint8_t>(rex::memory::PageAccess::kNoAccess)
                            : static_cast<uint8_t>(access);
    if (length >= kMinShadowArenaBytes) {
      MaybeRegisterShadowArena(res, length, val);
    } else {
      ShadowSet(res, length, val);
    }
  }
  return res;
}

static bool HookedRexDeallocFixed(void* base_address,
                                  size_t length,
                                  rex::memory::DeallocationType deallocation_type) {
  if (deallocation_type == rex::memory::DeallocationType::kRelease) {
    ShadowSet(base_address, length, kShadowUnknown);
    ShadowDeactivate(base_address, length);
  }
  const bool ok = g_real_rex_dealloc_fixed
                      ? g_real_rex_dealloc_fixed(base_address, length, deallocation_type)
                      : false;
  if (ok && deallocation_type == rex::memory::DeallocationType::kDecommit) {
    ShadowSet(base_address, length, static_cast<uint8_t>(rex::memory::PageAccess::kNoAccess));
  }
  return ok;
}

static bool HookedRexProtect(void* base_address,
                             size_t length,
                             rex::memory::PageAccess access,
                             rex::memory::PageAccess* out_old_access) {
  if (!g_real_rex_protect) return false;
  if (out_old_access) {
    rex::memory::PageAccess old_acc = rex::memory::PageAccess::kNoAccess;
    if (ShadowGet(base_address, old_acc, nullptr)) {
      *out_old_access = old_acc;
      out_old_access = nullptr;  // Bypass /proc/self/maps scan in librexruntimerd.so!
      g_shadow_hits.fetch_add(1, std::memory_order_relaxed);
    } else {
      g_shadow_misses.fetch_add(1, std::memory_order_relaxed);
      const uint32_t m = g_shadow_miss_logs.fetch_add(1, std::memory_order_relaxed);
      if (m < 4u) {
        __android_log_print(ANDROID_LOG_INFO, "DantesMemShadow",
                            "Protect miss #%u: addr=%p len=%zu arenas=%u",
                            m, base_address, length,
                            g_shadow_arena_count.load(std::memory_order_relaxed));
      }
    }
  }
  // Ordering eliminates concurrent write-watch races:
  // - Tightening (kNoAccess / kReadOnly / kExecuteReadOnly): publish tighter state
  //   BEFORE mprotect so a concurrent fault never sees stale kReadWrite.
  // - Loosening (kReadWrite / kExecuteReadWrite): publish looser state AFTER
  //   mprotect succeeds so a concurrent fault never skips unprotection early.
  const bool tightening = (access == rex::memory::PageAccess::kNoAccess ||
                           access == rex::memory::PageAccess::kReadOnly ||
                           access == rex::memory::PageAccess::kExecuteReadOnly);
  if (tightening) {
    ShadowSet(base_address, length, static_cast<uint8_t>(access));
  }
  const bool ok = g_real_rex_protect(base_address, length, access, out_old_access);
  if (tightening) {
    if (!ok) {
      ShadowSet(base_address, length, kShadowUnknown);
    }
  } else {
    ShadowSet(base_address, length, ok ? static_cast<uint8_t>(access) : kShadowUnknown);
  }
  return ok;
}

static bool HookedRexQueryProtect(void* base_address,
                                  size_t& length,
                                  rex::memory::PageAccess& access_out) {
  static thread_local uintptr_t t_last_page = 0;
  static thread_local uint32_t t_page_repeats = 0;
  const uintptr_t cur_page = reinterpret_cast<uintptr_t>(base_address) & ~uintptr_t(4095);
  if (cur_page == t_last_page) {
    if (t_page_repeats < 1000u) ++t_page_repeats;
  } else {
    t_last_page = cur_page;
    t_page_repeats = 1u;
  }

  // If the same page faults/queries >= 3 times consecutively, never trust a
  // potentially stale shadow entry — refresh directly from the kernel (/proc/self/maps)
  // so a shadow mismatch can never cause an infinite 0-FPS re-fault loop.
  if (t_page_repeats < 3u) {
    size_t run = 0;
    if (ShadowGet(base_address, access_out, &run)) {
      length = run;
      g_shadow_hits.fetch_add(1, std::memory_order_relaxed);
      return true;
    }
  }
  g_shadow_misses.fetch_add(1, std::memory_order_relaxed);
  const uint32_t m = g_shadow_miss_logs.fetch_add(1, std::memory_order_relaxed);
  if (m < 4u) {
    __android_log_print(ANDROID_LOG_INFO, "DantesMemShadow",
                        "QueryProtect kernel refresh #%u: addr=%p repeats=%u arenas=%u",
                        m, base_address, t_page_repeats,
                        g_shadow_arena_count.load(std::memory_order_relaxed));
  }
  if (!g_real_rex_query_protect) return false;
  const bool ok = g_real_rex_query_protect(base_address, length, access_out);
  if (ok && length > 0) {
    if (t_page_repeats >= 3u) {
      ShadowSet(base_address, std::min<size_t>(length, 4096u), static_cast<uint8_t>(access_out));
    } else {
      ShadowFillUnknown(base_address, length, static_cast<uint8_t>(access_out));
    }
  }
  return ok;
}

static void* HookedRexMapFileView(rex::memory::FileMappingHandle handle,
                                  void* base_address,
                                  size_t length,
                                  rex::memory::PageAccess access,
                                  size_t file_offset) {
  void* res = g_real_rex_map_file_view
                  ? g_real_rex_map_file_view(handle, base_address, length, access, file_offset)
                  : nullptr;
  if (res && res == base_address && file_offset == 0x40000000u && length == 0x3F000000u) {
    g_stack_view.store(reinterpret_cast<uintptr_t>(res), std::memory_order_release);
  }
  if (res) {
    const uint8_t val = static_cast<uint8_t>(access);
    if (length >= kMinShadowArenaBytes) {
      MaybeRegisterShadowArena(res, length, val);
    } else {
      ShadowSet(res, length, val);
    }
  }
  return res;
}

static bool HookedRexUnmapFileView(rex::memory::FileMappingHandle handle,
                                   void* base_address,
                                   size_t length) {
  uintptr_t expected = reinterpret_cast<uintptr_t>(base_address);
  g_stack_view.compare_exchange_strong(expected, 0, std::memory_order_acq_rel);
  ShadowSet(base_address, length, kShadowUnknown);
  ShadowDeactivate(base_address, length);
  return g_real_rex_unmap_file_view ? g_real_rex_unmap_file_view(handle, base_address, length)
                                    : false;
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkCreateDeviceForSecondQueue(
    VkPhysicalDevice physicalDevice,
    const VkDeviceCreateInfo* pCreateInfo,
    const VkAllocationCallbacks* pAllocator,
    VkDevice* pDevice) {
  if (!g_real_inst_create_device) return VK_ERROR_INITIALIZATION_FAILED;
  const auto* inst = g_vk_creating_inst;
  if (inst && pCreateInfo && pCreateInfo->queueCreateInfoCount > 0 &&
      pCreateInfo->pQueueCreateInfos && pDevice) {
    const auto& ifn = inst->functions();
    if (ifn.vkGetPhysicalDeviceQueueFamilyProperties) {
      uint32_t fam_count = 0;
      ifn.vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &fam_count, nullptr);
      if (fam_count > 0 && fam_count <= 32u) {
        std::vector<VkQueueFamilyProperties> fam_props(fam_count);
        ifn.vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &fam_count, fam_props.data());
        std::vector<VkDeviceQueueCreateInfo> qcis(
            pCreateInfo->pQueueCreateInfos,
            pCreateInfo->pQueueCreateInfos + pCreateInfo->queueCreateInfoCount);
        static const float kTwoQueuePriorities[2] = {1.0f, 1.0f};
        uint32_t patched_fam = UINT32_MAX;
        for (auto& qci : qcis) {
          if (qci.queueFamilyIndex < fam_count &&
              (fam_props[qci.queueFamilyIndex].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0 &&
              qci.queueCount == 1u &&
              fam_props[qci.queueFamilyIndex].queueCount >= 2u) {
            qci.queueCount = 2u;
            qci.pQueuePriorities = kTwoQueuePriorities;
            patched_fam = qci.queueFamilyIndex;
            break;
          }
        }
        if (patched_fam != UINT32_MAX) {
          VkDeviceCreateInfo patched_ci = *pCreateInfo;
          patched_ci.pQueueCreateInfos = qcis.data();
          VkResult res = g_real_inst_create_device(physicalDevice, &patched_ci, pAllocator, pDevice);
          if (res == VK_SUCCESS && *pDevice != VK_NULL_HANDLE) {
            PFN_vkGetDeviceQueue pfn_get_q = nullptr;
            if (ifn.vkGetDeviceProcAddr) {
              pfn_get_q = reinterpret_cast<PFN_vkGetDeviceQueue>(
                  ifn.vkGetDeviceProcAddr(*pDevice, "vkGetDeviceQueue"));
            }
            if (!pfn_get_q && ifn.vkGetInstanceProcAddr && inst->instance() != VK_NULL_HANDLE) {
              pfn_get_q = reinterpret_cast<PFN_vkGetDeviceQueue>(
                  ifn.vkGetInstanceProcAddr(inst->instance(), "vkGetDeviceQueue"));
            }
            if (pfn_get_q) {
              VkQueue q0 = VK_NULL_HANDLE;
              VkQueue q1 = VK_NULL_HANDLE;
              pfn_get_q(*pDevice, patched_fam, 0u, &q0);
              pfn_get_q(*pDevice, patched_fam, 1u, &q1);
              if (q1 != VK_NULL_HANDLE && q1 != q0) {
                g_vk_present_queue_2_device = *pDevice;
                g_vk_present_queue_2_family = patched_fam;
                g_vk_present_queue_2 = q1;
                __android_log_print(ANDROID_LOG_INFO, "DantesVkQueue",
                                    "Allocated dedicated 2nd Vulkan present queue[1]=%p (q0=%p) on family=%u (hw queueCount=%u)",
                                    reinterpret_cast<void*>(q1), reinterpret_cast<void*>(q0),
                                    patched_fam, fam_props[patched_fam].queueCount);
              } else if (q1 != VK_NULL_HANDLE && q1 == q0) {
                __android_log_print(ANDROID_LOG_WARN, "DantesVkQueue",
                                    "Driver aliased queue[1]==queue[0] (%p) on family=%u; staying on single-queue safe path",
                                    reinterpret_cast<void*>(q1), patched_fam);
              }
            }
            g_vk_last_create_device_result.store(static_cast<int32_t>(res),
                                                 std::memory_order_relaxed);
            return res;
          }
          __android_log_print(ANDROID_LOG_WARN, "DantesVkQueue",
                              "2-queue vkCreateDevice returned %d; falling back to 1-queue device",
                              static_cast<int>(res));
        }
      }
    }
  }
  VkResult fallback_res =
      g_real_inst_create_device(physicalDevice, pCreateInfo, pAllocator, pDevice);
  g_vk_last_create_device_result.store(static_cast<int32_t>(fallback_res),
                                       std::memory_order_relaxed);
  return fallback_res;
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkEnumerateDeviceExtPropsSafe(
    VkPhysicalDevice physicalDevice,
    const char* pLayerName,
    uint32_t* pPropertyCount,
    VkExtensionProperties* pProperties) {
  if (!g_real_inst_enum_dev_exts) return VK_ERROR_INITIALIZATION_FAILED;
  VkResult res = g_real_inst_enum_dev_exts(physicalDevice, pLayerName, pPropertyCount, pProperties);
  // Some Android 15/16 Vulkan loaders append implicit layer extensions between the count
  // query and the array fill, causing VK_INCOMPLETE. Vulkan guarantees *pPropertyCount entries
  // were written to pProperties; treating VK_INCOMPLETE as VK_SUCCESS prevents a spurious
  // 0xC0000001 failure in VulkanDevice::CreateIfSupported.
  if (pProperties != nullptr && res == VK_INCOMPLETE && pPropertyCount && *pPropertyCount > 0) {
    __android_log_print(ANDROID_LOG_WARN, "DantesVkInit",
                        "vkEnumerateDeviceExtensionProperties returned VK_INCOMPLETE (%u filled); continuing",
                        *pPropertyCount);
    return VK_SUCCESS;
  }
  return res;
}

static std::string ProbeVulkanInstanceFailureDiagnostic() {
  void* lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
  if (!lib) {
    const char* err = dlerror();
    return std::string("dlopen(libvulkan.so) failed: ") + (err ? err : "unknown");
  }
  auto pfn_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib, "vkGetInstanceProcAddr"));
  if (!pfn_gipa) {
    dlclose(lib);
    return "vkGetInstanceProcAddr missing in libvulkan.so";
  }
  auto pfn_create_inst =
      reinterpret_cast<PFN_vkCreateInstance>(pfn_gipa(VK_NULL_HANDLE, "vkCreateInstance"));
  if (!pfn_create_inst) {
    dlclose(lib);
    return "vkCreateInstance symbol missing";
  }
  VkApplicationInfo app_info{};
  app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app_info.pApplicationName = "DantesProbe";
  app_info.apiVersion = VK_API_VERSION_1_1;
  const char* exts[] = {"VK_KHR_surface", "VK_KHR_android_surface"};
  VkInstanceCreateInfo ci{};
  ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  ci.pApplicationInfo = &app_info;
  ci.enabledExtensionCount = 2;
  ci.ppEnabledExtensionNames = exts;
  VkInstance inst = VK_NULL_HANDLE;
  VkResult res = pfn_create_inst(&ci, nullptr, &inst);
  if (res != VK_SUCCESS || inst == VK_NULL_HANDLE) {
    // Retry with Vulkan 1.0 + zero extensions to distinguish loader vs surface extension issues.
    app_info.apiVersion = VK_API_VERSION_1_0;
    ci.enabledExtensionCount = 0;
    ci.ppEnabledExtensionNames = nullptr;
    VkResult res_bare = pfn_create_inst(&ci, nullptr, &inst);
    if (res_bare == VK_SUCCESS && inst != VK_NULL_HANDLE) {
      auto pfn_destroy =
          reinterpret_cast<PFN_vkDestroyInstance>(pfn_gipa(inst, "vkDestroyInstance"));
      if (pfn_destroy) pfn_destroy(inst, nullptr);
    }
    dlclose(lib);
    return fmt::format("vkCreateInstance(1.1+surface)={} bare(1.0)={}",
                       static_cast<int>(res), static_cast<int>(res_bare));
  }
  auto pfn_enum_pd = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(
      pfn_gipa(inst, "vkEnumeratePhysicalDevices"));
  auto pfn_destroy =
      reinterpret_cast<PFN_vkDestroyInstance>(pfn_gipa(inst, "vkDestroyInstance"));
  uint32_t dev_count = 0;
  VkResult pd_res = pfn_enum_pd ? pfn_enum_pd(inst, &dev_count, nullptr) : VK_ERROR_FEATURE_NOT_PRESENT;
  if (pfn_destroy) pfn_destroy(inst, nullptr);
  dlclose(lib);
  return fmt::format("vkEnumeratePhysicalDevices res={} count={}",
                     static_cast<int>(pd_res), dev_count);
}

static std::unique_ptr<rex::ui::vulkan::VulkanDevice> HookedVulkanDeviceCreateIfSupported(
    const rex::ui::vulkan::VulkanInstance* vulkan_instance,
    VkPhysicalDevice physical_device,
    bool with_gpu_emulation,
    bool with_swapchain) {
  if (!g_real_vk_device_create_if_supported) return nullptr;
  std::lock_guard<std::mutex> lk(g_vk_create_dev_mutex);
  g_vk_device_create_attempts.fetch_add(1, std::memory_order_relaxed);
  g_vk_last_create_device_result.store(0, std::memory_order_relaxed);
  g_vk_present_queue_2_device = VK_NULL_HANDLE;
  g_vk_present_queue_2_family = UINT32_MAX;
  g_vk_present_queue_2 = VK_NULL_HANDLE;
  g_vk_gfx_queue_0 = VK_NULL_HANDLE;
  g_vk_gfx_queue_0_mutex = nullptr;

  // Defensive guarantee for ARM Mali (e.g. Mali-G615/G57/G68) & mobile Vulkan drivers:
  // never let optional desktop features abort VulkanDevice::CreateIfSupported.
  rex::cvar::SetFlagByName("vulkan_require_geometry_shader", "false");
  rex::cvar::SetFlagByName("vulkan_require_fill_mode_non_solid", "false");
  rex::cvar::SetFlagByName("vulkan_require_vertex_pipeline_stores_and_atomics", "false");

  std::string probe_summary;
  bool hooked_create = false;
  bool hooked_enum_ext = false;
  auto* mut_inst = const_cast<rex::ui::vulkan::VulkanInstance*>(vulkan_instance);
  if (mut_inst) {
    auto& ifn = const_cast<rex::ui::vulkan::VulkanInstance::Functions&>(mut_inst->functions());
    if (physical_device != VK_NULL_HANDLE && ifn.vkGetPhysicalDeviceProperties &&
        ifn.vkGetPhysicalDeviceFeatures) {
      VkPhysicalDeviceProperties props{};
      VkPhysicalDeviceFeatures feats{};
      ifn.vkGetPhysicalDeviceProperties(physical_device, &props);
      ifn.vkGetPhysicalDeviceFeatures(physical_device, &feats);
      uint32_t ext_count = 0;
      bool has_swapchain = false;
      if (ifn.vkEnumerateDeviceExtensionProperties) {
        if (ifn.vkEnumerateDeviceExtensionProperties(physical_device, nullptr, &ext_count,
                                                     nullptr) == VK_SUCCESS &&
            ext_count > 0 && ext_count <= 1024u) {
          std::vector<VkExtensionProperties> exts(ext_count);
          VkResult er = ifn.vkEnumerateDeviceExtensionProperties(physical_device, nullptr,
                                                                 &ext_count, exts.data());
          if (er == VK_SUCCESS || er == VK_INCOMPLETE) {
            for (uint32_t i = 0; i < ext_count; ++i) {
              if (std::strcmp(exts[i].extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0) {
                has_swapchain = true;
                break;
              }
            }
          }
        }
      }
      probe_summary = fmt::format(
          "{} (api {}.{}.{}, vendor 0x{:04X}, indepBlend={}, fragAtom={}, vtxAtom={}, geom={}, "
          "nonSolid={}, bc={}, exts={}, swapchain={})",
          props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion),
          VK_API_VERSION_MINOR(props.apiVersion), VK_API_VERSION_PATCH(props.apiVersion),
          props.vendorID, feats.independentBlend ? 1 : 0, feats.fragmentStoresAndAtomics ? 1 : 0,
          feats.vertexPipelineStoresAndAtomics ? 1 : 0, feats.geometryShader ? 1 : 0,
          feats.fillModeNonSolid ? 1 : 0, feats.textureCompressionBC ? 1 : 0, ext_count,
          has_swapchain ? 1 : 0);
      __android_log_print(ANDROID_LOG_INFO, "DantesVkInit", "Vulkan GPU probe: %s",
                          probe_summary.c_str());
      dantes::WriteBootDiagnosticLine("Vulkan probe: " + probe_summary);
    }

    if (ifn.vkEnumerateDeviceExtensionProperties &&
        ifn.vkEnumerateDeviceExtensionProperties != &HookedVkEnumerateDeviceExtPropsSafe) {
      g_real_inst_enum_dev_exts = ifn.vkEnumerateDeviceExtensionProperties;
      ifn.vkEnumerateDeviceExtensionProperties = &HookedVkEnumerateDeviceExtPropsSafe;
      hooked_enum_ext = true;
    }
    if (with_swapchain && ifn.vkCreateDevice &&
        ifn.vkCreateDevice != &HookedVkCreateDeviceForSecondQueue) {
      g_vk_creating_inst = vulkan_instance;
      g_real_inst_create_device = ifn.vkCreateDevice;
      ifn.vkCreateDevice = &HookedVkCreateDeviceForSecondQueue;
      hooked_create = true;
    }
  }
  auto dev = g_real_vk_device_create_if_supported(vulkan_instance, physical_device,
                                                 with_gpu_emulation, with_swapchain);
  if (hooked_enum_ext && mut_inst) {
    auto& ifn = const_cast<rex::ui::vulkan::VulkanInstance::Functions&>(mut_inst->functions());
    if (ifn.vkEnumerateDeviceExtensionProperties == &HookedVkEnumerateDeviceExtPropsSafe) {
      ifn.vkEnumerateDeviceExtensionProperties = g_real_inst_enum_dev_exts;
    }
    g_real_inst_enum_dev_exts = nullptr;
  }
  if (hooked_create && mut_inst) {
    auto& ifn = const_cast<rex::ui::vulkan::VulkanInstance::Functions&>(mut_inst->functions());
    if (ifn.vkCreateDevice == &HookedVkCreateDeviceForSecondQueue) {
      ifn.vkCreateDevice = g_real_inst_create_device;
    }
    g_vk_creating_inst = nullptr;
    g_real_inst_create_device = nullptr;
  }
  if (!dev) {
    const int32_t create_res = g_vk_last_create_device_result.load(std::memory_order_relaxed);
    g_vk_last_init_detail =
        fmt::format("{} [vkCreateDevice={}]",
                    probe_summary.empty() ? "unknown GPU" : probe_summary, create_res);
    __android_log_print(ANDROID_LOG_ERROR, "DantesVkInit",
                        "VulkanDevice::CreateIfSupported failed: %s",
                        g_vk_last_init_detail.c_str());
    dantes::WriteBootDiagnosticLine("VulkanDevice::CreateIfSupported FAILED: " +
                                    g_vk_last_init_detail);
  }
  if (!dev || dev->device() != g_vk_present_queue_2_device) {
    g_vk_present_queue_2_device = VK_NULL_HANDLE;
    g_vk_present_queue_2_family = UINT32_MAX;
    g_vk_present_queue_2 = VK_NULL_HANDLE;
  }
  return dev;
}
// One waiter per slot. Publishing parked before the final sequence check
// covers a signal racing with registration. FUTEX_WAIT atomically checks
// again before parking. Always re-evaluate the real predicate on return.
struct alignas(8) AndroidWake {
  std::atomic<uint32_t> seq{0};
  std::atomic<uint32_t> parked{0};

  uint32_t snapshot() const noexcept { return seq.load(std::memory_order_acquire); }

  void signal() noexcept {
    seq.fetch_add(1u, std::memory_order_seq_cst);
    if (parked.load(std::memory_order_seq_cst)) {
      syscall(SYS_futex, reinterpret_cast<uint32_t*>(&seq), FUTEX_WAKE_PRIVATE, 1,
              nullptr, nullptr, 0);
    }
  }

  void waitUntil(uint32_t observed, std::chrono::steady_clock::time_point end) noexcept {
    if (snapshot() != observed) return;
    parked.store(1, std::memory_order_seq_cst);
    if (seq.load(std::memory_order_seq_cst) == observed) {
      const int64_t ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
          end - std::chrono::steady_clock::now()).count();
      if (ns > 0) {
        const timespec timeout{static_cast<time_t>(ns / 1000000000LL),
                               static_cast<long>(ns % 1000000000LL)};
        syscall(SYS_futex, reinterpret_cast<uint32_t*>(&seq), FUTEX_WAIT_PRIVATE, observed,
                &timeout, nullptr, 0);
      }
    }
    parked.store(0, std::memory_order_seq_cst);
  }
};
static_assert(std::atomic<uint32_t>::is_always_lock_free);
static AndroidWake g_sdl_wake;
static std::mutex g_timer_queue_mutex;
static std::condition_variable g_timer_queue_cv;
static std::atomic<uint64_t> g_timer_queue_epoch{0};
static std::atomic<int64_t> g_gpu_last_vblank_ns{0};
// Lock-free Linux futex channels for <10 us GPU->Presentation and VBlank->GPU wakeups.
static std::atomic<uint32_t> g_gpu_progress_futex{0};
static std::atomic<uint32_t> g_gpu_fence_waiters{0};
static std::atomic<uint32_t> g_gpu_vblank_futex{0};
static std::atomic<uint32_t> g_gpu_vblank_waiters{0};
static std::atomic<uint64_t> g_prof_gfence_ns{0};
static std::atomic<uint64_t> g_prof_wrm_ns{0};

static inline int64_t ProfNowNs() noexcept {
  struct timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

static inline void NotifyGpuProgressFutex() noexcept {
  g_gpu_progress_futex.fetch_add(1u, std::memory_order_seq_cst);
  if (g_gpu_fence_waiters.load(std::memory_order_seq_cst) > 0u) {
    syscall(SYS_futex, reinterpret_cast<uint32_t*>(&g_gpu_progress_futex),
            FUTEX_WAKE_PRIVATE, INT_MAX, nullptr, nullptr, 0);
  }
}

static inline void WaitGpuProgressFutex(uint32_t seen, int64_t timeout_ns, uint64_t* prof_ns = nullptr) noexcept {
  g_gpu_fence_waiters.fetch_add(1u, std::memory_order_seq_cst);
  const uint32_t cur = g_gpu_progress_futex.load(std::memory_order_seq_cst);
  if (cur == seen) {
    const int64_t t0 = prof_ns ? ProfNowNs() : 0;
    struct timespec req{0, static_cast<long>(timeout_ns)};
    syscall(SYS_futex, reinterpret_cast<uint32_t*>(&g_gpu_progress_futex),
            FUTEX_WAIT_PRIVATE, cur, &req, nullptr, 0);
    if (prof_ns) {
      const int64_t dt = ProfNowNs() - t0;
      if (dt > 0) *prof_ns = static_cast<uint64_t>(dt);
    }
  }
  g_gpu_fence_waiters.fetch_sub(1u, std::memory_order_relaxed);
}

static inline void NotifyGpuVblankFutex() noexcept {
  g_gpu_vblank_futex.fetch_add(1u, std::memory_order_seq_cst);
  if (g_gpu_vblank_waiters.load(std::memory_order_seq_cst) > 0u) {
    syscall(SYS_futex, reinterpret_cast<uint32_t*>(&g_gpu_vblank_futex),
            FUTEX_WAKE_PRIVATE, INT_MAX, nullptr, nullptr, 0);
  }
}

static inline void WaitGpuVblankFutex(uint32_t seen, int64_t timeout_ns) noexcept {
  g_gpu_vblank_waiters.fetch_add(1u, std::memory_order_seq_cst);
  const uint32_t cur = g_gpu_vblank_futex.load(std::memory_order_seq_cst);
  if (cur == seen) {
    struct timespec req{0, static_cast<long>(timeout_ns)};
    syscall(SYS_futex, reinterpret_cast<uint32_t*>(&g_gpu_vblank_futex),
            FUTEX_WAIT_PRIVATE, cur, &req, nullptr, 0);
  }
  g_gpu_vblank_waiters.fetch_sub(1u, std::memory_order_relaxed);
}
static std::atomic<uint64_t> g_xma_spurious_wakes_suppressed{0};
static std::atomic<int64_t> g_xma_last_safety_wake_ns{0};
static std::atomic<uint64_t> g_presenter_pipe_fix_count{0};
static ResolveIndirectFn g_real_resolve_indirect = nullptr;
static std::atomic<PPCFunc*> g_invalid_function_trap_ptr{nullptr};
static std::atomic<uint64_t> g_unresolved_trap_hits{0};
static QueueUserCallbackFn g_real_queue_user_callback = nullptr;
static CvNotifyFn g_real_cv_notify_all = nullptr;
static CvNotifyFn g_real_cv_notify_one = nullptr;
static SDLOpenAudioDeviceStreamFn g_real_sdl_open_audio_device_stream = nullptr;
static SDLGetAudioDeviceFormatFn g_real_sdl_get_audio_device_format = nullptr;
static SDLPutAudioStreamDataFn g_real_sdl_put_audio_stream_data = nullptr;

// Audio callback wrapper state (anti-click fade on underrun + 5s live diagnostics).
static SDL_AudioStreamCallback g_real_sdl_audio_callback = nullptr;
static std::atomic<SDL_AudioStream*> g_active_game_audio_stream{nullptr};
static std::atomic<void*> g_active_audio_driver{nullptr};
static thread_local bool t_in_game_audio_cb = false;
static float g_audio_last_l = 0.0f;
static float g_audio_last_r = 0.0f;
static bool g_audio_faded_out = true;
static std::atomic<bool> g_audio_user_muted{false};
static std::atomic<unsigned> g_audio_depth{0}, g_audio_generation{0};
static std::atomic<uint32_t> g_mix_total{0}, g_mix_silent{0}, g_mix_spaced{0}, g_mix_gt5ms{0}, g_dac_gt5ms{0};
static std::atomic<uint64_t> g_mix_time_ns{0}, g_mix_time_max_ns{0};
static std::atomic<uint64_t> g_lock_time_ns{0}, g_lock_time_max_ns{0};
static std::atomic<uint64_t> g_dac_time_ns{0}, g_dac_time_max_ns{0};
static std::atomic<int64_t> g_last_vk_submit_ns{0}, g_last_vk_present_ns{0};
static thread_local bool t_mixer_producer = false;
static thread_local int64_t t_mix_start_ns = 0;
static thread_local int64_t t_dac_enter_ns = 0;
static dantes::pcm::EmptyRuns g_audio_runs;
static uint64_t g_diag_cb_count = 0;
static uint64_t g_diag_put_frames = 0;
static uint64_t g_diag_underrun_frames = 0;
static size_t g_diag_q_min = SIZE_MAX;
static size_t g_diag_q_max = 0;
static int g_diag_last_req_bytes = 0;
static int64_t g_diag_last_log_ns = 0;
static int64_t g_diag_previous_ns = 0, g_diag_max_gap_ns = 0;
static uint32_t g_diag_late = 0;
static int g_diag_previous_req = 0;
// Single producer (audio) and single consumer (UI). Never block audio for logging.
struct AudioSnapshot {
  double seconds;
  uint64_t callbacks, frames, empty;
  size_t qmin, qmax;
  int request;
  uint32_t late;
  int64_t max_gap_ns;
  unsigned queued_silent, short_gaps, source_zero, source_total, spaced;
  uint64_t mix_ns, mix_max_ns;
  uint32_t mix_gt5ms;
  uint64_t lock_ns, lock_max_ns;
  uint64_t dac_ns, dac_max_ns;
  uint32_t dac_gt5ms;
};
static AudioSnapshot g_audio_snapshot{};
static std::atomic<bool> g_audio_snapshot_ready{false};

static void DrainAudioSnapshot() noexcept {
  if (!g_audio_snapshot_ready.load(std::memory_order_acquire)) return;
  const AudioSnapshot copy = g_audio_snapshot;
  g_audio_snapshot_ready.store(false, std::memory_order_release);
  const double inv_tot = copy.source_total ? (1e-6 / copy.source_total) : 0.0;
  const double avg_mix_ms = static_cast<double>(copy.mix_ns) * inv_tot;
  const double avg_lock_ms = static_cast<double>(copy.lock_ns) * inv_tot;
  const double avg_dac_ms = static_cast<double>(copy.dac_ns) * inv_tot;
  __android_log_print(ANDROID_LOG_INFO, "DantesAudioDiag",
                      "cb/s=%.1f frames/s=%.1f underruns/s=%.1f q=%zu..%zu req=%dB late=%u max_gap=%.1fms "
                      "mix_zero=%u/%u queued_zero=%u short_gaps=%u spaced=%u "
                      "mix=%.2f/%.1fms(gt5=%u) lock=%.2f/%.1fms dac=%.2f/%.1fms(gt5=%u)",
                      copy.callbacks / copy.seconds, copy.frames / copy.seconds, copy.empty / copy.seconds,
                      copy.qmin, copy.qmax, copy.request, copy.late, copy.max_gap_ns * 1e-6,
                      copy.source_zero, copy.source_total, copy.queued_silent,
                      copy.short_gaps, copy.spaced,
                      avg_mix_ms, copy.mix_max_ns * 1e-6, copy.mix_gt5ms,
                      avg_lock_ms, copy.lock_max_ns * 1e-6,
                      avg_dac_ms, copy.dac_max_ns * 1e-6, copy.dac_gt5ms);
}

// Per-waiter targeted notification table (eliminates global notify_all thundering herd).
static constexpr size_t kMaxWaiterSlots = 64;
static constexpr size_t kMaxSlotCvs = 16;

struct alignas(64) WaiterSlot {
  std::atomic<uint32_t> claimed{0};
  std::atomic<uint32_t> alertable{0};
  std::atomic<void*> target_thread_cond{nullptr};
  std::atomic<uint32_t> watched_count{0};
  std::atomic<uint32_t> overflow{0};
  std::atomic<void*> watched_cvs[kMaxSlotCvs]{};
  AndroidWake wake;
  std::atomic<uint64_t> apc_epoch{0};
};

static WaiterSlot g_waiter_slots[kMaxWaiterSlots];
// One bit per waiting slot. Separate cache lines avoid bouncing unrelated buckets.
struct alignas(64) WaitBucket {
  std::atomic<uint64_t> slots{0};
};
static WaitBucket g_cv_buckets[256];
static std::atomic<uint64_t> g_alertable_slot_mask{0};
static std::atomic<uint64_t> g_overflow_slots{0};
static std::atomic<uint64_t> g_global_apc_epoch{0};

// Fallback shared waiter if >64 threads ever wait simultaneously
static std::atomic<uint32_t> g_fallback_waiters{0};
static std::atomic<uint64_t> g_fallback_epoch{0};
static std::mutex g_fallback_mutex;
static std::condition_variable g_fallback_cv;

static thread_local bool t_alertable_active = false;
static thread_local uint64_t t_alertable_apc_epoch = 0;
static thread_local int t_preferred_slot = -1;
static thread_local bool t_stereo_opened_first_try = false;

static inline uint32_t CvBucket(const void* cv) noexcept {
  uintptr_t v = reinterpret_cast<uintptr_t>(cv);
  return static_cast<uint32_t>(((v >> 5) ^ (v >> 13)) & 255u);
}

static inline void* PosixCondCv(void* cond_base) noexcept {
  // Verified from librexruntimerd.so PosixConditionBase::Wait (0x3e4f50)
  // and PosixEvent::Set / PosixSemaphore::Release: cv_ sits at offset +0x08.
  return reinterpret_cast<uint8_t*>(cond_base) + 0x08;
}

static inline std::mutex* PosixCondMutex(void* cond_base) noexcept {
  // Verified from librexruntimerd.so PosixConditionBase::WaitMultiple (0x3e56ec)
  // and PosixConditionBase::Wait (0x3e4eb0): std::mutex sits at offset +0x38.
  return reinterpret_cast<std::mutex*>(reinterpret_cast<uint8_t*>(cond_base) + 0x38);
}

static inline bool PosixCondIsSignaled(void* cond_base) noexcept {
  void** vtable = *reinterpret_cast<void***>(cond_base);
  using Fn = bool (*)(void*);
  return reinterpret_cast<Fn>(vtable[4])(cond_base);  // vtable +0x20
}

static inline void PosixCondConsume(void* cond_base) noexcept {
  void** vtable = *reinterpret_cast<void***>(cond_base);
  using Fn = void (*)(void*);
  reinterpret_cast<Fn>(vtable[5])(cond_base);  // vtable +0x28
}

static inline void* CurrentThreadCond() noexcept {
  // Verified from PosixThread::QueueUserCallback (0x3e8e10):
  // PosixCondition<Thread>* sits at +0x28 from PosixThread* (== Thread*).
  rex::thread::Thread* cur = rex::thread::Thread::GetCurrentThread();
  return cur ? (reinterpret_cast<uint8_t*>(cur) + 0x28) : nullptr;
}

static int ClaimWaiterSlot() noexcept {
  if (t_preferred_slot >= 0 && t_preferred_slot < static_cast<int>(kMaxWaiterSlots)) {
    uint32_t expected = 0;
    if (g_waiter_slots[t_preferred_slot].claimed.compare_exchange_strong(
            expected, 1, std::memory_order_acq_rel, std::memory_order_relaxed)) {
      return t_preferred_slot;
    }
  }
  const size_t start = static_cast<size_t>(gettid()) & (kMaxWaiterSlots - 1);
  for (size_t i = 0; i < kMaxWaiterSlots; ++i) {
    size_t idx = (start + i) & (kMaxWaiterSlots - 1);
    uint32_t expected = 0;
    if (g_waiter_slots[idx].claimed.compare_exchange_strong(
            expected, 1, std::memory_order_acq_rel, std::memory_order_relaxed)) {
      t_preferred_slot = static_cast<int>(idx);
      return static_cast<int>(idx);
    }
  }
  return -1;
}

static inline void SignalWaitersForCv(void* cv) noexcept {
  // Only visit slots watching this bucket, plus waits with an oversized handle set.
  // Keep the exact pointer check below for collisions and slot reuse.
  uint64_t mask = g_cv_buckets[CvBucket(cv)].slots.load(std::memory_order_seq_cst)
                | g_overflow_slots.load(std::memory_order_seq_cst);
  while (mask != 0) {
    int idx = __builtin_ctzll(mask);
    mask &= (mask - 1);
    WaiterSlot& s = g_waiter_slots[idx];
    uint32_t n = s.watched_count.load(std::memory_order_acquire);
    bool match = (s.overflow.load(std::memory_order_acquire) != 0);
    if (!match) {
      if (n > kMaxSlotCvs) n = kMaxSlotCvs;
      for (uint32_t i = 0; i < n; ++i) {
        if (s.watched_cvs[i].load(std::memory_order_relaxed) == cv) {
          match = true;
          break;
        }
      }
    }
    if (match) {
      s.wake.signal();
    }
  }

  if (g_fallback_waiters.load(std::memory_order_acquire) > 0) {
    {
      std::lock_guard<std::mutex> lk(g_fallback_mutex);
      g_fallback_epoch.fetch_add(1, std::memory_order_release);
    }
    g_fallback_cv.notify_all();
  }
}

static inline void SignalAlertableWaitersForThread(void* cond_thread) noexcept {
  uint64_t mask = g_alertable_slot_mask.load(std::memory_order_seq_cst);
  while (mask != 0) {
    int idx = __builtin_ctzll(mask);
    mask &= (mask - 1);
    WaiterSlot& s = g_waiter_slots[idx];
    if (s.alertable.load(std::memory_order_acquire) == 0) continue;
    void* target = s.target_thread_cond.load(std::memory_order_acquire);
    if (target == nullptr || target == cond_thread) {
      s.apc_epoch.fetch_add(1, std::memory_order_release);
      s.wake.signal();
    }
  }
  if (g_fallback_waiters.load(std::memory_order_acquire) > 0) {
    {
      std::lock_guard<std::mutex> lk(g_fallback_mutex);
      g_fallback_epoch.fetch_add(1, std::memory_order_release);
    }
    g_fallback_cv.notify_all();
  }
}

static void HookedCvNotifyAll(void* cv) {
  if (g_real_cv_notify_all) {
    g_real_cv_notify_all(cv);
  }
  SignalWaitersForCv(cv);
}

static void HookedCvNotifyOne(void* cv) {
  if (g_real_cv_notify_one) {
    g_real_cv_notify_one(cv);
  }
  SignalWaitersForCv(cv);
}

static void HookedQueueUserCallback(void* cond_thread, void* callback_fn) {
  if (g_real_queue_user_callback) {
    g_real_queue_user_callback(cond_thread, callback_fn);
  }
  g_global_apc_epoch.fetch_add(1, std::memory_order_seq_cst);
  SignalAlertableWaitersForThread(cond_thread);
}

static void SafeUnresolvedGuestFunctionTrap(PPCContext& ctx, uint8_t* base) {
#if defined(DANTES_TU2_BUILD)
  if (::dantes::TryExecuteTu2UnresolvedThunk(ctx.last_indirect_target, ctx, base)) {
    return;
  }
#else
  if (::dantes::TryExecuteBaseUnresolvedThunk(ctx.last_indirect_target, ctx, base)) {
    return;
  }
#endif
  const uint64_t hit = g_unresolved_trap_hits.fetch_add(1, std::memory_order_relaxed) + 1;
  if (hit <= 32 || (hit % 1000) == 0) {
    __android_log_print(ANDROID_LOG_WARN, "DantesTrap",
                        "Prevented fatal InvalidFunctionTrap #%llu: target=0x%08X lr=0x%08X r3=0x%08X",
                        static_cast<unsigned long long>(hit),
                        ctx.last_indirect_target,
                        static_cast<uint32_t>(ctx.lr),
                        ctx.r3.u32);
  }
  // Return cleanly to caller instead of calling REX_FATAL / abort(), matching desktop SDK patch.
}

static PPCFunc* HookedResolveIndirectFunction(uint32_t guest_address) {
  if (!g_real_resolve_indirect) {
    return &SafeUnresolvedGuestFunctionTrap;
  }
  PPCFunc* trap_ptr = g_invalid_function_trap_ptr.load(std::memory_order_acquire);
  if (!trap_ptr) {
    trap_ptr = g_real_resolve_indirect(0);
    if (trap_ptr) {
      g_invalid_function_trap_ptr.store(trap_ptr, std::memory_order_release);
    }
  }
  PPCFunc* resolved = g_real_resolve_indirect(guest_address);
  if (!resolved || (trap_ptr && resolved == trap_ptr)) {
    return &SafeUnresolvedGuestFunctionTrap;
  }
  return resolved;
}

static void HookedMaybeYield() {
  // Note: rex::thread::MaybeYield() is called by BOTH NtYieldExecution AND kernel
  // spinlocks (KfAcquireSpinLock, ExAcquireReadWriteLock, XObject::WaitMultiple).
  // Use a 1.5 ms continuity window so Android's ~50-100 us nanosleep timer slack
  // never resets the backoff streak back into an infinite sched_yield() burn loop.
  static thread_local int64_t t_last_yield_ns = 0;
  static thread_local uint32_t t_yield_streak = 0;

  struct timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  const int64_t now_ns = static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;

  if (t_last_yield_ns != 0 && (now_ns - t_last_yield_ns) < 1500000LL) {
    if (t_yield_streak < 10000u) ++t_yield_streak;
  } else {
    t_yield_streak = 1u;
    // This is the runtime's generic spinlock/yield path. Only the GPU
    // command worker, submissions and interrupts publish GPU progress.
  }
  t_last_yield_ns = now_ns;

  if (t_yield_streak <= 32u) {
#if defined(__aarch64__) || defined(_M_ARM64)
    asm volatile("yield; yield" ::: "memory");
#endif
    return;
  }
  if (t_yield_streak <= 40u) {
    sched_yield();
    return;
  }
  if (t_yield_streak <= 80u) {
    struct timespec req{0, 100000L};  // 100 us backoff
    nanosleep(&req, nullptr);
    return;
  }

  struct timespec req{0, 400000L};  // 400 us deep backoff (cuts kernel sys CPU ~3x)
  nanosleep(&req, nullptr);
}

static thread_local dantes::timing::GpuSpin t_gpu_spin;
static void HookedGpuMaybeYield() {
  // Dedicated backoff for librexgpu-xenosrd.so:
  // CommandProcessor::WorkerThreadMain spins 501 iterations calling MaybeYield() BEFORE
  // entering event-driven rex::thread::Wait(write_ptr_index_event_, 5ms).
  // Keep iter 1..512 sleep-free so WorkerThreadMain finishes quickly and sleeps event-driven,
  // and do NOT fire spurious NotifyGpuProgressFutex() on idle spins (real GPU work wakes
  // Presentation via HookedVkQueueSubmit and HookedGpuExecuteInterrupt).
  if (t_gpu_spin.sampleClock()) {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    const int64_t now_ns = static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
    (void)t_gpu_spin.sample(now_ns);
  }
  const uint32_t t_yield_streak = t_gpu_spin.advance();

  if (t_yield_streak <= 512u) {
    if ((t_yield_streak & 63u) == 0u) {
      sched_yield();
      return;
    }
#if defined(__aarch64__) || defined(_M_ARM64)
    asm volatile("yield; yield" ::: "memory");
#endif
    return;
  }
  if (t_yield_streak <= 544u) {
    struct timespec req{0, 100000L};  // 100 us backoff for unbounded WAIT_REG_MEM spin
    nanosleep(&req, nullptr);
    return;
  }

  struct timespec req{0, 200000L};  // 200 us cap (matches PR #151; avoids VBlank overshoot)
  nanosleep(&req, nullptr);
}

static unsigned int HookedHardwareConcurrency() noexcept {
  // std::thread::hardware_concurrency() opens /sys/devices/system/cpu/possible on Android
  // Bionic/libc++, triggering kernfs_dop_revalidate (81% kernel time) when called repeatedly
  // by disruptorplus::spin_wait_strategy. Cache the static CPU count once.
  static std::atomic<unsigned int> cached_cpus{0};
  unsigned int cpus = cached_cpus.load(std::memory_order_relaxed);
  if (cpus == 0u) {
    long n = sysconf(_SC_NPROCESSORS_CONF);
    cpus = (n > 0 && n <= 256) ? static_cast<unsigned int>(n) : 8u;
    cached_cpus.store(cpus, std::memory_order_relaxed);
  }
  return cpus;
}

static std::weak_ptr<void> HookedTimerQueueQueueTimer(void* self, std::shared_ptr<void> item) {
  std::weak_ptr<void> result;
  if (g_real_timer_queue_queue_timer) {
    result = g_real_timer_queue_queue_timer(self, std::move(item));
  }
  {
    std::lock_guard<std::mutex> lk(g_timer_queue_mutex);
    g_timer_queue_epoch.fetch_add(1, std::memory_order_release);
  }
  g_timer_queue_cv.notify_one();
  return result;
}

static size_t HookedDisruptorWaitUntilPublishedTimed(
    void* /*self*/,
    size_t sequence,
    size_t count,
    const std::atomic<size_t>* const* sequences,
    const std::chrono::steady_clock::time_point& timeout_time) {
  // Replaces disruptorplus::spin_wait_strategy::wait_until_published's 1,000 Hz polling loop
  // in rex::thread::TimerQueue::TimerThreadMain (previously burning 10-13% of a Big core at
  // nice -10 with kernfs_dop_revalidate sysfs opens) with an event-driven condition_variable
  // wait pinned to LITTLE cores (0..3) at nice 0.
  static thread_local bool t_timer_thread_tuned = false;
  if (!t_timer_thread_tuned) {
    t_timer_thread_tuned = true;
    if (g_real_pthread_setname_np) {
      g_real_pthread_setname_np(pthread_self(), "RexTimerQueue");
    }
    setpriority(PRIO_PROCESS, 0, 0);
    if (sysconf(_SC_NPROCESSORS_CONF) >= 8) {
      cpu_set_t cpuset;
      CPU_ZERO(&cpuset);
      for (int cpu = 0; cpu <= 3; ++cpu) {
        CPU_SET(cpu, &cpuset);
      }
      sched_setaffinity(0, sizeof(cpuset), &cpuset);
    }
  }

  auto read_min_available = [&](size_t& out_avail) noexcept -> bool {
    if (count == 0 || !sequences) {
      out_avail = sequence;
      return true;
    }
    int64_t min_diff =
        static_cast<int64_t>(sequences[0]->load(std::memory_order_acquire) - sequence);
    for (size_t i = 1; i < count && min_diff >= 0; ++i) {
      const int64_t diff =
          static_cast<int64_t>(sequences[i]->load(std::memory_order_acquire) - sequence);
      if (diff < min_diff) {
        min_diff = diff;
      }
    }
    out_avail = sequence + static_cast<size_t>(min_diff);
    return min_diff >= 0;
  };

  size_t avail = sequence;
  if (read_min_available(avail)) {
    return avail;
  }

  for (;;) {
    const uint64_t seen_epoch = g_timer_queue_epoch.load(std::memory_order_acquire);
    if (read_min_available(avail)) {
      return avail;
    }
    const auto now = std::chrono::steady_clock::now();
    if (timeout_time < now) {
      return avail;
    }
    // Cap sleep slice to 25 ms as a low-cost safety net (40 Hz max when completely idle)
    // while waking instantaneously via HookedTimerQueueQueueTimer or at exact timeout_time.
    const auto slice_end = now + std::chrono::milliseconds(25);
    const auto wake_at = (timeout_time < slice_end) ? timeout_time : slice_end;
    std::unique_lock<std::mutex> lk(g_timer_queue_mutex);
    if (g_timer_queue_epoch.load(std::memory_order_acquire) != seen_epoch) {
      continue;
    }
    g_timer_queue_cv.wait_until(lk, wake_at, [&]() {
      return g_timer_queue_epoch.load(std::memory_order_acquire) != seen_epoch;
    });
  }
}

static void HookedGpuExecuteInterrupt(void* dispatcher,
                                      void* thread_state,
                                      uint32_t callback,
                                      uint64_t* args,
                                      size_t arg_count) {
  if (g_real_gpu_execute_interrupt) {
    g_real_gpu_execute_interrupt(dispatcher, thread_state, callback, args, arg_count);
  }
  // Source 0 is the 60 Hz GPU VBlank interrupt: publish its exact monotonic timestamp so
  // GPU VSync sleeps never drift past the VBlank edge and wake GPU Commands WAIT_REG_MEM
  // within ~5 us via lock-free futex. Also wake Presentation fence/swap waiters on any IRQ.
  if (arg_count >= 1 && args && args[0] == 0) {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    const int64_t now_ns = static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
    g_gpu_last_vblank_ns.store(now_ns, std::memory_order_release);
    NotifyGpuVblankFutex();
  }
  NotifyGpuProgressFutex();
}

static void HookedGpuSleep(int64_t microseconds) {
  if (!g_real_gpu_sleep) {
    struct timespec req{microseconds / 1000000LL, (microseconds % 1000000LL) * 1000LL};
    nanosleep(&req, nullptr);
    return;
  }
  if (microseconds == 1000) {
    // 0 = other, 1 = GPU VSync, 2 = GPU Commands
    static thread_local int t_gpu_thread_role = -1;
    if (t_gpu_thread_role < 0) {
      char tname[32]{};
      pthread_getname_np(pthread_self(), tname, sizeof(tname));
      if (strstr(tname, "GPU VSync") != nullptr) {
        t_gpu_thread_role = 1;
      } else if (strstr(tname, "GPU Commands") != nullptr) {
        t_gpu_thread_role = 2;
      } else {
        t_gpu_thread_role = 0;
      }
    }
    if (t_gpu_thread_role == 1) {
      // Phase-lock GPU VSync sleeps to the exact last VBlank ExecuteInterrupt timestamp so
      // coarse sleeps cut wakeup churn ~60% with ZERO drift/overshoot across the 16.67ms edge.
      const int64_t last_vb = g_gpu_last_vblank_ns.load(std::memory_order_acquire);
      if (last_vb > 0) {
        struct timespec ts{};
        clock_gettime(CLOCK_MONOTONIC, &ts);
        const int64_t now_ns = static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
        const int64_t elapsed_ns = now_ns - last_vb;
        if (elapsed_ns >= 0) {
          if (elapsed_ns < 10500000LL) {
            g_real_gpu_sleep(3000);
            return;
          }
          if (elapsed_ns < 13500000LL) {
            g_real_gpu_sleep(1500);
            return;
          }
          if (elapsed_ns < 15600000LL) {
            g_real_gpu_sleep(700);
            return;
          }
          g_real_gpu_sleep(150);
          return;
        }
      }
    } else if (t_gpu_thread_role == 2) {
      // ExecutePacketType3_WAIT_REG_MEM sleeps 1000us (~1.07ms actual). Wait on lock-free
      // g_gpu_vblank_futex so VBlank interrupts wake GPU Commands in ~5us, capped at 200us
      // (matching upstream PR #151) so Android timer slack never pushes intra-frame waits
      // across a VBlank boundary (33.3 -> 50ms cliff).
      const uint32_t seen_vb = g_gpu_vblank_futex.load(std::memory_order_acquire);
      const int64_t t0 = ProfNowNs();
      WaitGpuVblankFutex(seen_vb, 200000LL);
      const int64_t dt = ProfNowNs() - t0;
      if (dt > 0) g_prof_wrm_ns.fetch_add(static_cast<uint64_t>(dt), std::memory_order_relaxed);
      return;
    }
  }
  g_real_gpu_sleep(microseconds);
}

static VkPipeline HookedCreateGuestOutputPaintPipeline(void* presenter,
                                                       int32_t effect,
                                                       VkRenderPass render_pass) {
  if (!g_real_create_guest_output_paint_pipeline) {
    return VK_NULL_HANDLE;
  }
  VkPipeline pipe = g_real_create_guest_output_paint_pipeline(presenter, effect, render_pass);
  if (pipe != VK_NULL_HANDLE && presenter && render_pass != VK_NULL_HANDLE &&
      effect >= 0 && effect < 2) {
    // Fix upstream ReXGlue SDK bug in VulkanPresenter::PaintAndPresentImpl (0x460e64..0x460ecc):
    // PaintAndPresentImpl compares entry.swapchain_format (+0x388 + effect*0x18 + 0x10) against
    // paint_context_.swapchain_render_pass_format (+0x468), and if unequal stalls on
    // AwaitSubmissionCompletion(), destroys the pipeline, and calls CreateGuestOutputPaintPipeline()
    // — but NEVER writes swapchain_render_pass_format into entry.swapchain_format!
    // Updating entry.swapchain_format here eliminates per-frame GPU stalls and pipeline recompiles.
    uint8_t* base = reinterpret_cast<uint8_t*>(presenter);
    VkRenderPass swapchain_rp = *reinterpret_cast<const VkRenderPass*>(base + 0x460);
    if (render_pass == swapchain_rp) {
      uint32_t swapchain_fmt = *reinterpret_cast<const uint32_t*>(base + 0x468);
      if (swapchain_fmt != 0) {
        *reinterpret_cast<uint32_t*>(base + 0x388 + static_cast<size_t>(effect) * 0x18 + 0x10) =
            swapchain_fmt;
        const uint64_t n =
            g_presenter_pipe_fix_count.fetch_add(1, std::memory_order_relaxed) + 1;
        if (n <= 4 || (n % 500) == 0) {
          __android_log_print(ANDROID_LOG_INFO, "DantesVkSwap",
                              "Cached VulkanPresenter swapchain_format=%u for effect=%d (calls=%llu)",
                              swapchain_fmt, effect, static_cast<unsigned long long>(n));
        }
      }
    }
  }
  return pipe;
}

static void HookedXmaWriteRegister(void* decoder, uint32_t addr, uint32_t value) {
  if (!g_real_xma_write_register) return;
  const uint32_t reg = (addr >> 2) & 0x3FFFu;
  // Intercept XMA Context Kick registers [0x650..0x659]:
  // XmaDecoder::WriteRegister already calls XmaContext::Enable() and XmaContext::Work()
  // synchronously (which consumes all available packets and clears is_enabled_ = false),
  // yet unconditionally calls work_event_->Set() 2,800+ times/sec, waking the nice -18
  // XMA Decoder thread to scan 320 empty contexts (4.6 MB) and preempt render/GPU threads.
  if (reg >= 0x650u && reg <= 0x659u && decoder &&
      g_real_xma_context_enable && g_real_xma_context_work) {
    uint8_t* self_bytes = reinterpret_cast<uint8_t*>(decoder);
    const uint32_t mask = __builtin_bswap32(value);
    *reinterpret_cast<uint32_t*>(self_bytes + 0xF0u + static_cast<size_t>(reg) * 4u) = mask;
    if (mask != 0) {
      constexpr size_t kContextsOffset = 0x100F0u;
      constexpr size_t kContextStride = 0x3870u;
      const uint32_t base_idx = (reg - 0x650u) * 32u;

      uint32_t m = mask;
      while (m != 0) {
        const uint32_t bit = static_cast<uint32_t>(__builtin_ctz(m));
        m &= (m - 1u);
        uint8_t* ctx = self_bytes + kContextsOffset +
                       static_cast<size_t>(base_idx + bit) * kContextStride;
        g_real_xma_context_enable(ctx);
      }

      bool need_worker_wake = false;
      m = mask;
      while (m != 0) {
        const uint32_t bit = static_cast<uint32_t>(__builtin_ctz(m));
        m &= (m - 1u);
        uint8_t* ctx = self_bytes + kContextsOffset +
                       static_cast<size_t>(base_idx + bit) * kContextStride;
        if (g_real_xma_context_work(ctx)) {
          auto* comp_ev = *reinterpret_cast<rex::thread::Event**>(ctx + 0x08);
          if (comp_ev) {
            comp_ev->Set();
          }
        }
        // XmaContext::is_enabled_ sits at +0x41 (verified in XmaContext::Work 0x46d844).
        if (reinterpret_cast<std::atomic<uint8_t>*>(ctx + 0x41)
                ->load(std::memory_order_acquire) != 0) {
          need_worker_wake = true;
        }
      }

      // Wake XMA worker immediately if any context remained enabled, or at most once
      // every 10 ms (100 Hz safety sweep) instead of 2,837 Hz.
      if (!need_worker_wake) {
        struct timespec ts{};
        clock_gettime(CLOCK_MONOTONIC, &ts);
        const int64_t now_ns = static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
        int64_t prev_ns = g_xma_last_safety_wake_ns.load(std::memory_order_relaxed);
        if (now_ns - prev_ns >= 10000000LL &&
            g_xma_last_safety_wake_ns.compare_exchange_strong(prev_ns, now_ns,
                                                              std::memory_order_relaxed)) {
          need_worker_wake = true;
        } else {
          g_xma_spurious_wakes_suppressed.fetch_add(1, std::memory_order_relaxed);
        }
      }

      if (need_worker_wake) {
        auto* work_ev = *reinterpret_cast<rex::thread::Event**>(self_bytes + 0x20);
        if (work_ev) {
          work_ev->Set();
        }
      }
    }
    return;
  }
  g_real_xma_write_register(decoder, addr, value);
}

static bool HookedSDLPushEvent(SDL_Event* event) {
  bool ok = g_real_sdl_push_event ? g_real_sdl_push_event(event) : false;
  if (ok) {
    dantes::SignalSdlMainLoop();
  }
  return ok;
}

static rex::thread::SleepResult HookedAlertableSleep(int64_t microseconds) {
  if (!g_real_alertable_sleep) {
    return rex::thread::SleepResult::kSuccess;
  }
  if (microseconds <= 500) {
    return g_real_alertable_sleep(microseconds);
  }

  // Dispatch any already-queued APCs immediately.
  const uint64_t apc_before = g_global_apc_epoch.load(std::memory_order_acquire);
  if (g_real_alertable_sleep(0) == rex::thread::SleepResult::kAlerted) {
    return rex::thread::SleepResult::kAlerted;
  }

  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::microseconds(microseconds);
  const int slot_idx = ClaimWaiterSlot();
  if (slot_idx < 0) {
    return g_real_alertable_sleep(microseconds);
  }

  WaiterSlot& slot = g_waiter_slots[slot_idx];
  slot.watched_count.store(0, std::memory_order_relaxed);
  slot.overflow.store(0, std::memory_order_relaxed);
  slot.target_thread_cond.store(CurrentThreadCond(), std::memory_order_relaxed);
  slot.alertable.store(1, std::memory_order_release);
  g_alertable_slot_mask.fetch_or(1ULL << slot_idx, std::memory_order_seq_cst);

  struct AlertSlotGuard {
    int idx;
    ~AlertSlotGuard() noexcept {
      g_alertable_slot_mask.fetch_and(~(1ULL << idx), std::memory_order_acq_rel);
      g_waiter_slots[idx].alertable.store(0, std::memory_order_release);
      g_waiter_slots[idx].claimed.store(0, std::memory_order_release);
    }
  } guard{slot_idx};

  // Snapshot BEFORE the global check. Keep this baseline until we actually
  // dispatch a callback. Sampling again on loop entry can swallow a racing wake.
  uint64_t seen_apc = slot.apc_epoch.load(std::memory_order_acquire);
  // Catch any APC queued in the brief window before slot registration.
  if (g_global_apc_epoch.load(std::memory_order_acquire) != apc_before) {
    if (g_real_alertable_sleep(0) == rex::thread::SleepResult::kAlerted) {
      return rex::thread::SleepResult::kAlerted;
    }
  }

  for (;;) {
    if (std::chrono::steady_clock::now() >= deadline) {
      return rex::thread::SleepResult::kSuccess;
    }
    const uint32_t wake_seq = slot.wake.snapshot();
    if (slot.apc_epoch.load(std::memory_order_acquire) == seen_apc)
      slot.wake.waitUntil(wake_seq, deadline);

    const uint64_t pending = slot.apc_epoch.load(std::memory_order_acquire);
    if (pending != seen_apc) {
      seen_apc = pending;
      if (g_real_alertable_sleep(0) == rex::thread::SleepResult::kAlerted) {
        return rex::thread::SleepResult::kAlerted;
      }
    }
  }
}

static WaitMultipleResult HookedPosixWaitMultiple(RawPosixCondVec* handles_vec,
                                                  bool wait_all,
                                                  int64_t timeout_ms) {
  if (!handles_vec || handles_vec->begin >= handles_vec->end) {
    return {rex::thread::WaitResult::kSuccess, 0};
  }
  const size_t count = static_cast<size_t>(handles_vec->end - handles_vec->begin);
  if (count == 1 && !t_alertable_active && g_real_posix_wait_multiple) {
    return g_real_posix_wait_multiple(handles_vec, wait_all, timeout_ms);
  }

  void** const handles = handles_vec->begin;
  const bool infinite = (timeout_ms == std::numeric_limits<int64_t>::max());
  const auto deadline = infinite
                            ? std::chrono::steady_clock::time_point::max()
                            : (std::chrono::steady_clock::now() +
                               std::chrono::milliseconds(timeout_ms > 0 ? timeout_ms : 0));

  // Stack buffer for wait_all sorted lock acquisition (zero heap allocs for <=64 handles)
  std::mutex* stack_mutexes[64];
  std::vector<std::mutex*> heap_mutexes;
  std::mutex** sorted_mutexes = nullptr;
  size_t unique_mutex_count = 0;

  if (wait_all && count > 1) {
    if (count <= 64) {
      sorted_mutexes = stack_mutexes;
    } else {
      heap_mutexes.resize(count);
      sorted_mutexes = heap_mutexes.data();
    }
    for (size_t i = 0; i < count; ++i) {
      sorted_mutexes[i] = PosixCondMutex(handles[i]);
    }
    std::sort(sorted_mutexes, sorted_mutexes + count);
    unique_mutex_count = static_cast<size_t>(
        std::unique(sorted_mutexes, sorted_mutexes + count) - sorted_mutexes);
  }

  // Fast first non-blocking poll before touching any waiter registration!
  if (!wait_all || count == 1) {
    for (size_t i = 0; i < count; ++i) {
      void* h = handles[i];
      std::mutex* m = PosixCondMutex(h);
      m->lock();
      if (PosixCondIsSignaled(h)) {
        PosixCondConsume(h);
        m->unlock();
        return {rex::thread::WaitResult::kSuccess, i};
      }
      m->unlock();
    }
  } else {
    for (size_t i = 0; i < unique_mutex_count; ++i) {
      sorted_mutexes[i]->lock();
    }
    bool all_ready = true;
    for (size_t i = 0; i < count; ++i) {
      if (!PosixCondIsSignaled(handles[i])) {
        all_ready = false;
        break;
      }
    }
    if (all_ready) {
      for (size_t i = 0; i < count; ++i) {
        PosixCondConsume(handles[i]);
      }
      for (size_t i = unique_mutex_count; i > 0; --i) {
        sorted_mutexes[i - 1]->unlock();
      }
      return {rex::thread::WaitResult::kSuccess, 0};
    }
    for (size_t i = unique_mutex_count; i > 0; --i) {
      sorted_mutexes[i - 1]->unlock();
    }
  }

  if (t_alertable_active &&
      g_global_apc_epoch.load(std::memory_order_acquire) != t_alertable_apc_epoch) {
    return {rex::thread::WaitResult::kUserCallback, 0};
  }
  if (!infinite && (timeout_ms <= 0 || std::chrono::steady_clock::now() >= deadline)) {
    return {rex::thread::WaitResult::kTimeout, 0};
  }

  // Register a targeted WaiterSlot for the exact set of watched cv pointers.
  const int slot_idx = ClaimWaiterSlot();
  const bool use_slot = (slot_idx >= 0);
  const bool is_overflow = (count > kMaxSlotCvs);
  uint32_t reg_buckets[kMaxSlotCvs];
  uint32_t reg_count = 0;

  if (use_slot) {
    WaiterSlot& s = g_waiter_slots[slot_idx];
    if (!is_overflow) {
      reg_count = static_cast<uint32_t>(count);
      for (uint32_t i = 0; i < reg_count; ++i) {
        void* cv = PosixCondCv(handles[i]);
        s.watched_cvs[i].store(cv, std::memory_order_relaxed);
        reg_buckets[i] = CvBucket(cv);
      }
      s.overflow.store(0, std::memory_order_relaxed);
      s.watched_count.store(reg_count, std::memory_order_release);
      for (uint32_t i = 0; i < reg_count; ++i) {
        g_cv_buckets[reg_buckets[i]].slots.fetch_or(1ULL << slot_idx, std::memory_order_seq_cst);
      }
    } else {
      s.watched_count.store(0, std::memory_order_relaxed);
      s.overflow.store(1, std::memory_order_release);
      g_overflow_slots.fetch_or(1ULL << slot_idx, std::memory_order_seq_cst);
    }

    if (t_alertable_active) {
      s.target_thread_cond.store(CurrentThreadCond(), std::memory_order_relaxed);
      s.alertable.store(1, std::memory_order_release);
      g_alertable_slot_mask.fetch_or(1ULL << slot_idx, std::memory_order_seq_cst);
    } else {
      s.alertable.store(0, std::memory_order_relaxed);
    }
  } else {
    g_fallback_waiters.fetch_add(1, std::memory_order_seq_cst);
  }

  struct SlotCleanupGuard {
    int idx;
    bool use_slot;
    bool is_overflow;
    bool is_alertable;
    uint32_t reg_count;
    uint32_t* reg_buckets;
    ~SlotCleanupGuard() noexcept {
      if (use_slot) {
        if (is_alertable) {
          g_alertable_slot_mask.fetch_and(~(1ULL << idx), std::memory_order_acq_rel);
          g_waiter_slots[idx].alertable.store(0, std::memory_order_release);
        }
        if (!is_overflow) {
          for (uint32_t i = 0; i < reg_count; ++i) {
            g_cv_buckets[reg_buckets[i]].slots.fetch_and(~(1ULL << idx), std::memory_order_acq_rel);
          }
        } else {
          g_overflow_slots.fetch_and(~(1ULL << idx), std::memory_order_acq_rel);
        }
        g_waiter_slots[idx].watched_count.store(0, std::memory_order_release);
        g_waiter_slots[idx].overflow.store(0, std::memory_order_release);
        g_waiter_slots[idx].claimed.store(0, std::memory_order_release);
      } else {
        g_fallback_waiters.fetch_sub(1, std::memory_order_acq_rel);
      }
    }
  } cleanup{slot_idx, use_slot, is_overflow, t_alertable_active, reg_count, reg_buckets};

  // Full barrier before re-checking handles guarantees zero lost wakeups vs SignalWaitersForCv.
  std::atomic_thread_fence(std::memory_order_seq_cst);

  // Anchor the target epoch BEFORE checking the global epoch. Reusing it
  // until we leave the wait also covers a notification between retries.
  const uint64_t seen_apc = (use_slot && t_alertable_active)
      ? g_waiter_slots[slot_idx].apc_epoch.load(std::memory_order_acquire) : 0;
  // Catch any APC queued between HookedRexWaitMultiple probe and slot registration.
  if (t_alertable_active &&
      g_global_apc_epoch.load(std::memory_order_acquire) != t_alertable_apc_epoch) {
    return {rex::thread::WaitResult::kUserCallback, 0};
  }

  for (;;) {
    const uint64_t seen_epoch = use_slot
                                    ? g_waiter_slots[slot_idx].wake.snapshot()
                                    : g_fallback_epoch.load(std::memory_order_acquire);
    if (!wait_all || count == 1) {
      for (size_t i = 0; i < count; ++i) {
        void* h = handles[i];
        std::mutex* m = PosixCondMutex(h);
        m->lock();
        if (PosixCondIsSignaled(h)) {
          PosixCondConsume(h);
          m->unlock();
          return {rex::thread::WaitResult::kSuccess, i};
        }
        m->unlock();
      }
    } else {
      for (size_t i = 0; i < unique_mutex_count; ++i) {
        sorted_mutexes[i]->lock();
      }
      bool all_ready = true;
      for (size_t i = 0; i < count; ++i) {
        if (!PosixCondIsSignaled(handles[i])) {
          all_ready = false;
          break;
        }
      }
      if (all_ready) {
        for (size_t i = 0; i < count; ++i) {
          PosixCondConsume(handles[i]);
        }
        for (size_t i = unique_mutex_count; i > 0; --i) {
          sorted_mutexes[i - 1]->unlock();
        }
        return {rex::thread::WaitResult::kSuccess, 0};
      }
      for (size_t i = unique_mutex_count; i > 0; --i) {
        sorted_mutexes[i - 1]->unlock();
      }
    }

    if (t_alertable_active) {
      if (use_slot) {
        if (g_waiter_slots[slot_idx].apc_epoch.load(std::memory_order_acquire) != seen_apc) {
          return {rex::thread::WaitResult::kUserCallback, 0};
        }
      } else if (g_global_apc_epoch.load(std::memory_order_acquire) != t_alertable_apc_epoch) {
        return {rex::thread::WaitResult::kUserCallback, 0};
      }
    }

    if (!infinite && std::chrono::steady_clock::now() >= deadline) {
      return {rex::thread::WaitResult::kTimeout, 0};
    }

    // Park only this waiter. Keep the bounded safety check and overflow path.
    auto slice_end = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
    auto wake_at = (!infinite && deadline < slice_end) ? deadline : slice_end;
    if (use_slot) {
      WaiterSlot& s = g_waiter_slots[slot_idx];
      s.wake.waitUntil(static_cast<uint32_t>(seen_epoch), wake_at);
      if (t_alertable_active &&
          s.apc_epoch.load(std::memory_order_acquire) != seen_apc) {
        return {rex::thread::WaitResult::kUserCallback, 0};
      }
    } else {
      std::unique_lock<std::mutex> lk(g_fallback_mutex);
      if (g_fallback_epoch.load(std::memory_order_acquire) != seen_epoch) {
        continue;
      }
      g_fallback_cv.wait_until(lk, wake_at, [&]() {
        return g_fallback_epoch.load(std::memory_order_acquire) != seen_epoch;
      });
    }
  }
}

// Smooth live-depth proportional audio pacer targeting steady queue depth q ~= 20..28
// blocks (~107..150 ms out of audio_maxqframes=48). Reading live SDLAudioDriver::frames_queued_
// (+0x50) avoids 10.67 ms stale-depth sawtooth bursts, and smooth proportional period steps
// replace the binary depth<12 -> 0 ms cliff that previously blasted 36 back-to-back blocks
// and drained Dante's streamed voices / .vp6 movie audio into mix_zero silent gaps.
static void PaceAudioProducer() noexcept {
  static thread_local int64_t due_ns = 0;
  static thread_local unsigned carry = 0;
  static thread_local unsigned generation = 0;
  const unsigned current = g_audio_generation.load(std::memory_order_acquire);
  if (generation != current) {
    generation = current;
    due_ns = 0;
    carry = 0;
  }
  const int64_t now_ns = ProfNowNs();
  unsigned depth = g_audio_depth.load(std::memory_order_relaxed);
  void* drv = g_active_audio_driver.load(std::memory_order_acquire);
  if (drv != nullptr) {
    const size_t live_q = __atomic_load_n(
        reinterpret_cast<const size_t*>(reinterpret_cast<const uint8_t*>(drv) + 0x50),
        __ATOMIC_RELAXED);
    depth = (live_q <= 64u) ? static_cast<unsigned>(live_q) : 0u;
  }
  const bool paused = g_adpf.paused.load(std::memory_order_relaxed);
  if (paused || depth < 3u || depth > 64u) {
    due_ns = 0;
    carry = 0;
    t_mix_start_ns = now_ns;
    t_dac_enter_ns = 0;
    return;
  }

  int64_t step_ns = 5333333LL;  // Exact 48 kHz quantum (256 samples = 5.333333 ms)
  if (depth >= 34u) {
    step_ns = 5480000LL;  // Gently trim surplus so we never hit q=47 full-semaphore stall
  } else if (depth >= 28u) {
    step_ns = 5390000LL;
  } else if (depth >= 20u) {
    step_ns = 5333333LL;  // Deadband: exact 48.000 kHz lock
  } else if (depth >= 14u) {
    step_ns = 5150000LL;  // Gentle refill (~+1 block per 150 ms) with zero bursts
  } else if (depth >= 8u) {
    step_ns = 4700000LL;  // Steady recovery while always leaving >=4.7 ms for streams
  } else {
    step_ns = 3500000LL;  // Fast spaced recovery (q = 3..7) without 0 ms burst storm
  }

  if (due_ns == 0 || now_ns - due_ns > 20000000LL || due_ns - now_ns > 20000000LL) {
    due_ns = now_ns;
    carry = 0;
  }
  if (due_ns < now_ns - 2000000LL) {
    due_ns = now_ns - 2000000LL;
  }
  const int64_t wait_ns = due_ns - now_ns;
  due_ns += step_ns;
  if (step_ns == 5333333LL && ++carry == 3u) {
    ++due_ns;
    carry = 0;
  }
  if (wait_ns >= 150000LL) {
    g_mix_spaced.fetch_add(1, std::memory_order_relaxed);
    const int64_t target_ns = now_ns + wait_ns;
    struct timespec target_ts{};
    target_ts.tv_sec = static_cast<time_t>(target_ns / 1000000000LL);
    target_ts.tv_nsec = static_cast<long>(target_ns % 1000000000LL);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &target_ts, nullptr) == EINTR) {
    }
    t_mix_start_ns = ProfNowNs();
    t_dac_enter_ns = 0;
  } else {
    t_mix_start_ns = now_ns;
    t_dac_enter_ns = 0;
  }
}

static WaitMultipleResult HookedRexWaitMultiple(rex::thread::WaitHandle* handles[],
                                                size_t count,
                                                bool wait_all,
                                                bool is_alertable,
                                                int64_t timeout_ms) {
  if (!g_real_rex_wait_multiple) {
    return {rex::thread::WaitResult::kFailed, 0};
  }
  if (!is_alertable) {
    return g_real_rex_wait_multiple(handles, count, wait_all, false, timeout_ms);
  }

  // A non-blocking poll already dispatches queued APCs. Do not probe twice.
  if (timeout_ms == 0) return g_real_rex_wait_multiple(handles, count, wait_all, true, 0);
  const bool audio_wait = (count == 9 && timeout_ms == 500 && !wait_all && t_mixer_producer);
  auto finish = [audio_wait](WaitMultipleResult result) {
    // Eight audio clients followed by the shutdown event. Never delay shutdown.
    if (audio_wait && result.first == rex::thread::WaitResult::kSuccess && result.second < 8) {
      PaceAudioProducer();
    }
    return result;
  };
  const bool infinite = (timeout_ms == std::numeric_limits<int64_t>::max());
  const auto deadline = infinite
                            ? std::chrono::steady_clock::time_point::max()
                            : (std::chrono::steady_clock::now() +
                               std::chrono::milliseconds(timeout_ms > 0 ? timeout_ms : 0));

  for (;;) {
    // Snapshot global APC epoch BEFORE probe so any racing APC is never missed.
    const uint64_t apc_before = g_global_apc_epoch.load(std::memory_order_acquire);

    // 1. Dispatch any already-queued user callbacks on this thread (0ms alertable probe).
    auto probe = g_real_rex_wait_multiple(handles, count, wait_all, true, 0);
    if (probe.first != rex::thread::WaitResult::kTimeout) {
      return finish(probe);
    }

    int64_t rem_ms = 0;
    if (infinite) {
      rem_ms = std::numeric_limits<int64_t>::max();
    } else if (timeout_ms > 0) {
      auto now = std::chrono::steady_clock::now();
      if (now < deadline) {
        rem_ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
        if (rem_ms <= 0) rem_ms = 1;
      }
    }

    const bool prev_active = t_alertable_active;
    const uint64_t prev_epoch = t_alertable_apc_epoch;
    t_alertable_active = true;
    t_alertable_apc_epoch = apc_before;
    auto res = g_real_rex_wait_multiple(handles, count, wait_all, false, rem_ms);
    t_alertable_active = prev_active;
    t_alertable_apc_epoch = prev_epoch;

    if (res.first == rex::thread::WaitResult::kUserCallback) {
      continue;
    }
    return finish(res);
  }
}

static rex::thread::WaitResult HookedRexWait(rex::thread::WaitHandle* handle,
                                             bool is_alertable,
                                             int64_t timeout_ms) {
  // WorkerThreadMain performs 501 polls, then uses an alertable 5 ms wait.
  // A short wake is still a boundary. Never carry its backoff into new work.
  if (is_alertable && timeout_ms == 5) t_gpu_spin.restart();
  if (!g_real_rex_wait) {
    return rex::thread::WaitResult::kFailed;
  }
  if (!is_alertable) {
    return g_real_rex_wait(handle, false, timeout_ms);
  }
  return HookedRexWaitMultiple(&handle, 1, false, true, timeout_ms).first;
}

static void HookedSDLAudioCallback(void* userdata,
                                   SDL_AudioStream* stream,
                                   int additional_amount,
                                   int total_amount) {
  static thread_local bool t_audio_cb_prio_set = false;
  if (!t_audio_cb_prio_set) {
    t_audio_cb_prio_set = true;
    setpriority(PRIO_PROCESS, 0, -18);
  }
  static thread_local unsigned generation = 0;
  const unsigned current = g_audio_generation.load(std::memory_order_acquire);
  if (current != generation) {
    generation = current;
    // A new AudioTrack must never use the previous track's trailing sample.
    g_audio_last_l = g_audio_last_r = 0;
    g_audio_faded_out = true;
    g_audio_runs = {};
  }
  g_diag_cb_count++;
  g_diag_last_req_bytes = additional_amount;
  t_in_game_audio_cb = true;
  if (g_real_sdl_audio_callback) {
    g_real_sdl_audio_callback(userdata, stream, additional_amount, total_amount);
  }
  t_in_game_audio_cb = false;

  struct timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  const int64_t now_ns = static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
  if (g_diag_previous_ns && g_diag_previous_req > 0) {
    const int64_t gap = now_ns - g_diag_previous_ns;
    const int64_t budget = static_cast<int64_t>(g_diag_previous_req) * 1000000000LL / (48000 * 8);
    if (gap > budget + 5000000LL) ++g_diag_late;
    if (gap > g_diag_max_gap_ns) g_diag_max_gap_ns = gap;
  }
  g_diag_previous_req = additional_amount;
  g_diag_previous_ns = now_ns;
  if (g_diag_last_log_ns == 0) {
    g_diag_last_log_ns = now_ns;
  } else if (now_ns - g_diag_last_log_ns >= 5000000000LL) {
    const double secs = static_cast<double>(now_ns - g_diag_last_log_ns) * 1e-9;
    const size_t qmin = (g_diag_q_min == SIZE_MAX) ? 0 : g_diag_q_min;
    if (!g_audio_snapshot_ready.load(std::memory_order_acquire)) {
      g_audio_snapshot = {secs, g_diag_cb_count, g_diag_put_frames, g_diag_underrun_frames,
                          qmin, g_diag_q_max, g_diag_last_req_bytes, g_diag_late, g_diag_max_gap_ns,
                          g_audio_runs.queued_silent, g_audio_runs.transitions,
                          g_mix_silent.exchange(0, std::memory_order_relaxed),
                          g_mix_total.exchange(0, std::memory_order_relaxed),
                          g_mix_spaced.exchange(0, std::memory_order_relaxed),
                          g_mix_time_ns.exchange(0, std::memory_order_relaxed),
                          g_mix_time_max_ns.exchange(0, std::memory_order_relaxed),
                          g_mix_gt5ms.exchange(0, std::memory_order_relaxed),
                          g_lock_time_ns.exchange(0, std::memory_order_relaxed),
                          g_lock_time_max_ns.exchange(0, std::memory_order_relaxed),
                          g_dac_time_ns.exchange(0, std::memory_order_relaxed),
                          g_dac_time_max_ns.exchange(0, std::memory_order_relaxed),
                          g_dac_gt5ms.exchange(0, std::memory_order_relaxed)};
      g_audio_snapshot_ready.store(true, std::memory_order_release);
    }
    g_audio_runs.resetCounters();
    g_diag_late = 0;
    g_diag_max_gap_ns = 0;
    g_diag_cb_count = 0;
    g_diag_put_frames = 0;
    g_diag_underrun_frames = 0;
    g_diag_q_min = SIZE_MAX;
    g_diag_q_max = 0;
    g_diag_last_log_ns = now_ns;
  }
}

static bool HookedSDLPutAudioStreamData(SDL_AudioStream* stream, const void* buf, int len) {
  if (!g_real_sdl_put_audio_stream_data) {
    return false;
  }
  // Only inspect stereo 256-sample float frames (2048 B) emitted by SDLAudioDriver::SDLCallback.
  // SDLAudioDriver::frames_mutex_ is already held by SDLCallback during this call.
  if (t_in_game_audio_cb && stream == g_active_game_audio_stream.load(std::memory_order_relaxed) &&
      buf && len == 2048) {
    g_diag_put_frames++;
    void* drv = g_active_audio_driver.load(std::memory_order_acquire);
    size_t q_after = 1;
    if (drv != nullptr) {
      q_after = *reinterpret_cast<const size_t*>(reinterpret_cast<const uint8_t*>(drv) + 0x50);
      if (q_after < g_diag_q_min) g_diag_q_min = q_after;
      if (q_after > g_diag_q_max) g_diag_q_max = q_after;
    }

    const bool user_muted = g_audio_user_muted.load(std::memory_order_relaxed);
    const float* in = reinterpret_cast<const float*>(buf);
    bool all_zero = user_muted;
    if (!all_zero) {
      all_zero = true;
      for (int i = 0; i < 512; i += 4) {
        if (in[i] != 0.0f || in[i + 1] != 0.0f || in[i + 2] != 0.0f || in[i + 3] != 0.0f) {
          all_zero = false;
          break;
        }
      }
    }

    g_audio_depth.store(q_after <= 64 ? static_cast<unsigned>(q_after) : 0u, std::memory_order_relaxed);
    if (!user_muted) {
      g_audio_runs.push(all_zero, drv != nullptr && q_after != 0);
    }
    constexpr int kRampSamples = 64;  // 1.33 ms @ 48 kHz
    static const float kSilentFrame[512]{};
    if (all_zero) {
      if (!user_muted && q_after == 0) {
        g_diag_underrun_frames++;
      }
      if (!g_audio_faded_out && (std::fabs(g_audio_last_l) + std::fabs(g_audio_last_r) >= 1e-4f)) {
        // Smooth 1.33 ms fade-out from last sample to 0 (eliminates hard vertical click).
        float smoothed[512]{};
        for (int i = 0; i < kRampSamples; ++i) {
          const float g = static_cast<float>(kRampSamples - 1 - i) / static_cast<float>(kRampSamples);
          smoothed[i * 2] = g_audio_last_l * g;
          smoothed[i * 2 + 1] = g_audio_last_r * g;
        }
        g_audio_last_l = 0.0f;
        g_audio_last_r = 0.0f;
        g_audio_faded_out = true;
        return g_real_sdl_put_audio_stream_data(stream, smoothed, len);
      }
      g_audio_last_l = 0.0f;
      g_audio_last_r = 0.0f;
      g_audio_faded_out = true;
      return g_real_sdl_put_audio_stream_data(stream, user_muted ? kSilentFrame : buf, len);
    }

    if (g_audio_faded_out) {
      // Smooth 1.33 ms fade-in when audio resumes after silence/underrun.
      float smoothed[512];
      std::memcpy(smoothed, in, sizeof(smoothed));
      for (int i = 0; i < kRampSamples; ++i) {
        const float g = static_cast<float>(i + 1) / static_cast<float>(kRampSamples);
        smoothed[i * 2] *= g;
        smoothed[i * 2 + 1] *= g;
      }
      g_audio_last_l = smoothed[510];
      g_audio_last_r = smoothed[511];
      g_audio_faded_out = false;
      return g_real_sdl_put_audio_stream_data(stream, smoothed, len);
    }

    // Healthy continuous audio: 100% untouched zero-copy passthrough.
    g_audio_last_l = in[510];
    g_audio_last_r = in[511];
  }
  return g_real_sdl_put_audio_stream_data(stream, buf, len);
}

static SDL_AudioStream* HookedSDLOpenAudioDeviceStream(SDL_AudioDeviceID devid,
                                                       const SDL_AudioSpec* spec,
                                                       SDL_AudioStreamCallback callback,
                                                       void* userdata) {
  if (!g_real_sdl_open_audio_device_stream) {
    return nullptr;
  }
  SDL_AudioStreamCallback effective_cb = callback;
  if (callback && userdata) {
    g_audio_depth.store(0, std::memory_order_relaxed);
    g_audio_generation.fetch_add(1, std::memory_order_release);
    g_real_sdl_audio_callback = callback;
    effective_cb = &HookedSDLAudioCallback;
  }
  void* validated_drv =
      (userdata && IsPointerMapped(userdata) &&
       IsPointerMapped(reinterpret_cast<const uint8_t*>(userdata) + 0x50))
          ? userdata
          : nullptr;
  if (spec && spec->channels > 2) {
    SDL_AudioSpec stereo_spec = *spec;
    stereo_spec.channels = 2;
    // Update SDLAudioDriver::sdl_device_channels_ (verified at +0x21 in SDLAudioDriver::Initialize 0x4729f4)
    // so SDLCallback immediately uses ReXGlue's built-in 5.1 -> 2.0 stereo fold-down without
    // destroying and reopening the audio device (which caused zombie SDLAudioP15 97% CPU spin).
    if (validated_drv) {
      uint8_t* ch_field = reinterpret_cast<uint8_t*>(validated_drv) + 0x21;
      if (*ch_field == static_cast<uint8_t>(spec->channels)) {
        *ch_field = 2;
      }
    }
    SDL_AudioStream* stream =
        g_real_sdl_open_audio_device_stream(devid, &stereo_spec, effective_cb, userdata);
    if (stream) {
      g_active_audio_driver.store(validated_drv, std::memory_order_release);
      g_active_game_audio_stream.store(stream, std::memory_order_release);
      t_stereo_opened_first_try = true;
      const char* drv = SDL_GetCurrentAudioDriver();
      __android_log_print(ANDROID_LOG_INFO, "AudioStereoFix",
                          "Opened native 2-ch Stereo directly via '%s' (requested %d ch @ %d Hz, zero reopen)",
                          drv ? drv : "?", spec->channels, spec->freq);
      return stream;
    }
  }
  t_stereo_opened_first_try = false;
  SDL_AudioStream* stream =
      g_real_sdl_open_audio_device_stream(devid, spec, effective_cb, userdata);
  if (stream && callback && userdata) {
    g_active_audio_driver.store(validated_drv, std::memory_order_release);
    g_active_game_audio_stream.store(stream, std::memory_order_release);
  }
  return stream;
}

static bool HookedSDLGetAudioDeviceFormat(SDL_AudioDeviceID devid,
                                          SDL_AudioSpec* spec,
                                          int* sample_frames) {
  bool ok = g_real_sdl_get_audio_device_format
                ? g_real_sdl_get_audio_device_format(devid, spec, sample_frames)
                : false;
  if (ok && spec) {
    if (t_stereo_opened_first_try) {
      // Already opened 2ch stereo directly with channels_=2; report >2 once so
      // SDLAudioDriver::Initialize skips the redundant SDL_DestroyAudioStream + reopen path.
      t_stereo_opened_first_try = false;
      spec->channels = 6;
    } else if (spec->channels > 2) {
      __android_log_print(ANDROID_LOG_INFO, "AudioStereoFix",
                          "Fallback: forcing 2-ch Stereo fold-down (device reported %d ch @ %d Hz)",
                          spec->channels, spec->freq);
      spec->channels = 2;
    }
  }
  return ok;
}

// =============================================================================
// Phase 4: Multi-Stream Read-Ahead Cache for Android FUSE Asset Streaming
// =============================================================================
// Dante's Inferno stores 5.6 GB of .vp6 cinematics, NPC dialogue audio, facial
// animations, and level assets inside two large read-only .viv archives (3.03 GB
// & 2.57 GB). PosixFileHandle::Read calls __pread_chk directly on Android FUSE,
// paying full MediaProvider/FUSE round-trips on every 16-64 KB streaming chunk.
// Keying a 16-slot x 512 KB (8 MB) LRU block cache by (st_dev, st_ino, block_idx)
// serves concurrent EARS video/dialogue + TextureWorker streams from RAM with
// zero blocking I/O held under mutex and zero byte/endianness modifications.
static constexpr int kFuseMaxTrackedFds = 1024;
static constexpr size_t kFuseBlockSize = 512 * 1024;  // 512 KB aligned FUSE fetch
static constexpr size_t kFuseCacheSlots = 16;         // 8 MB max (16 concurrent streams)
static constexpr off_t kFuseMinAssetBytes = 1LL << 20;  // Only cache large assets >= 1 MB

struct FuseFdMeta {
  bool active = false;
  dev_t dev = 0;
  ino_t ino = 0;
  off_t file_size = 0;
  uint64_t gen = 0;
};

struct FuseBlockSlot {
  std::unique_ptr<uint8_t[]> data;
  dev_t dev = 0;
  ino_t ino = 0;
  uint64_t block_idx = 0;
  size_t valid_bytes = 0;
  uint64_t lru_tick = 0;
  uint32_t pin_count = 0;
  bool valid = false;
};

static std::mutex g_fuse_cache_mutex;
static FuseFdMeta g_fuse_fds[kFuseMaxTrackedFds];
static FuseBlockSlot g_fuse_blocks[kFuseCacheSlots];
static uint64_t g_fuse_fd_gen = 0;
static uint64_t g_fuse_lru_tick = 0;
static std::atomic<uint64_t> g_fuse_hits{0};
static std::atomic<uint64_t> g_fuse_misses{0};
static std::atomic<uint64_t> g_fuse_retries{0};
static std::atomic<uint64_t> g_fuse_io_errors{0};
static std::atomic<uint64_t> g_fuse_bytes_ram{0};
static std::atomic<int64_t> g_fuse_last_log_ns{0};

static bool IsCacheableReadOnlyAssetPath(const char* path) noexcept {
  if (!path || !*path) return false;
  // Strictly exclude saves, user data, shader caches, logs, configs, and kernel pseudo-fs.
  if (strstr(path, "/user_data") != nullptr ||
      strstr(path, "/shader_cache") != nullptr ||
      strstr(path, "/cache/") != nullptr ||
      strstr(path, "/logs/") != nullptr ||
      strstr(path, "/proc/") != nullptr ||
      strstr(path, "/sys/") != nullptr ||
      strstr(path, "/dev/") != nullptr ||
      strstr(path, ".toml") != nullptr ||
      strstr(path, ".sav") != nullptr ||
      strstr(path, ".bin") != nullptr) {
    return false;
  }
  return true;
}

static void MaybeLogFuseCacheStats() noexcept {
  const uint64_t hits = g_fuse_hits.load(std::memory_order_relaxed);
  const uint64_t misses = g_fuse_misses.load(std::memory_order_relaxed);
  const uint64_t total = hits + misses;
  if (total < 128u || (total & 255u) != 0u) return;

  struct timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  const int64_t now_ns = static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
  int64_t prev = g_fuse_last_log_ns.load(std::memory_order_relaxed);
  if (now_ns - prev < 15000000000LL) return;
  if (!g_fuse_last_log_ns.compare_exchange_strong(prev, now_ns, std::memory_order_acq_rel)) {
    return;
  }
  const double hit_pct = (total > 0) ? (100.0 * static_cast<double>(hits) / static_cast<double>(total)) : 0.0;
  const double served_mb = static_cast<double>(g_fuse_bytes_ram.load(std::memory_order_relaxed)) / (1024.0 * 1024.0);
  __android_log_print(ANDROID_LOG_INFO, "DantesFuseCache",
                      "hits=%llu misses=%llu hit_rate=%.1f%% served_from_ram=%.1fMB",
                      static_cast<unsigned long long>(hits),
                      static_cast<unsigned long long>(misses),
                      hit_pct, served_mb);
}

static int HookedRuntimeOpen2(const char* path, int flags) {
  if (!g_real_open_2) {
    errno = ENOSYS;
    return -1;
  }
  const int fd = g_real_open_2(path, flags);
  if (fd >= 0 && fd < kFuseMaxTrackedFds) {
    const bool ro_only = ((flags & O_ACCMODE) == O_RDONLY) &&
                         ((flags & (O_CREAT | O_TRUNC | O_APPEND)) == 0);
    bool eligible = false;
    struct stat st{};
    if (ro_only && IsCacheableReadOnlyAssetPath(path) &&
        fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size >= kFuseMinAssetBytes) {
      eligible = true;
      (void)posix_fadvise(fd, 0, 0, POSIX_FADV_SEQUENTIAL);
    }
    {
      std::lock_guard<std::mutex> lk(g_fuse_cache_mutex);
      FuseFdMeta& m = g_fuse_fds[fd];
      if (eligible) {
        m.active = true;
        m.dev = st.st_dev;
        m.ino = st.st_ino;
        m.file_size = st.st_size;
        m.gen = ++g_fuse_fd_gen;
      } else {
        m.active = false;
        m.dev = 0;
        m.ino = 0;
        m.file_size = 0;
        m.gen = ++g_fuse_fd_gen;
      }
    }
    if (eligible) {
      __android_log_print(ANDROID_LOG_INFO, "DantesFuseCache",
                          "Tracking read-only asset fd=%d size=%.1fMB ino=%llu path=%s",
                          fd, static_cast<double>(st.st_size) / (1024.0 * 1024.0),
                          static_cast<unsigned long long>(st.st_ino), path);
    }
  }
  return fd;
}

static int HookedRuntimeClose(int fd) {
  if (fd >= 0 && fd < kFuseMaxTrackedFds) {
    // Invalidate metadata BEFORE closing so a concurrently recycled FD can never inherit it.
    std::lock_guard<std::mutex> lk(g_fuse_cache_mutex);
    FuseFdMeta& m = g_fuse_fds[fd];
    m.active = false;
    m.dev = 0;
    m.ino = 0;
    m.file_size = 0;
    m.gen = ++g_fuse_fd_gen;
  }
  return g_real_close ? g_real_close(fd) : close(fd);
}

static ssize_t HookedRuntimePwriteChk(int fd, const void* buf, size_t count,
                                      off_t offset, size_t buf_size) {
  // Belt-and-suspenders: if anything ever writes to a cached (dev, ino), purge its blocks.
  if (fd >= 0) {
    struct stat st{};
    if (fstat(fd, &st) == 0) {
      std::lock_guard<std::mutex> lk(g_fuse_cache_mutex);
      if (fd < kFuseMaxTrackedFds) {
        g_fuse_fds[fd].active = false;
        g_fuse_fds[fd].gen = ++g_fuse_fd_gen;
      }
      for (size_t i = 0; i < kFuseCacheSlots; ++i) {
        if (g_fuse_blocks[i].valid &&
            g_fuse_blocks[i].dev == st.st_dev &&
            g_fuse_blocks[i].ino == st.st_ino &&
            g_fuse_blocks[i].pin_count == 0) {
          g_fuse_blocks[i].valid = false;
        }
      }
    }
  }
  return g_real_pwrite_chk ? g_real_pwrite_chk(fd, buf, count, offset, buf_size) : -1;
}

static ssize_t HookedRuntimePreadChk(int fd, void* buf, size_t count,
                                     off_t offset, size_t buf_size) {
  if (!g_real_pread_chk) {
    errno = ENOSYS;
    return -1;
  }
  // Pass through zero-length, huge direct reads (>= 512 KB), invalid args, or fortify mismatches.
  if (!buf || count == 0 || offset < 0 ||
      fd < 0 || fd >= kFuseMaxTrackedFds ||
      count >= kFuseBlockSize ||
      (buf_size != static_cast<size_t>(-1) && count > buf_size)) {
    return g_real_pread_chk(fd, buf, count, offset, buf_size);
  }

  FuseFdMeta meta{};
  static thread_local std::unique_ptr<uint8_t[]> t_fuse_stage;
  uint8_t* dst = reinterpret_cast<uint8_t*>(buf);
  size_t remaining = count;
  off_t cur_off = offset;
  size_t total_read = 0;

  while (remaining && (!total_read || cur_off < meta.file_size)) {
    const uint64_t blk_idx = static_cast<uint64_t>(cur_off) / kFuseBlockSize;
    const size_t blk_off = static_cast<size_t>(static_cast<uint64_t>(cur_off) % kFuseBlockSize);
    const size_t want = std::min(remaining, kFuseBlockSize - blk_off);

    // 1. Fast lookup under short metadata lock (~50 ns); copy happens outside the lock.
    int hit_idx = -1;
    const uint8_t* hit_src = nullptr;
    size_t hit_valid_bytes = 0;
    {
      // Snapshot the descriptor and pin the first block under the same lock.
      // No caller-buffer access, allocation or filesystem I/O under this lock.
      std::unique_lock<std::mutex> lk(g_fuse_cache_mutex);
      if (!total_read) {
        meta = g_fuse_fds[fd];
        if (!meta.active || offset >= meta.file_size) {
          lk.unlock();
          return g_real_pread_chk(fd, buf, count, offset, buf_size);
        }
      }
      for (size_t i = 0; i < kFuseCacheSlots; ++i) {
        FuseBlockSlot& s = g_fuse_blocks[i];
        if (s.valid && s.dev == meta.dev && s.ino == meta.ino && s.block_idx == blk_idx) {
          s.lru_tick = ++g_fuse_lru_tick;
          ++s.pin_count;
          hit_idx = static_cast<int>(i);
          hit_src = s.data.get();
          hit_valid_bytes = s.valid_bytes;
          break;
        }
      }
    }

    if (hit_idx >= 0) {
      const size_t avail = (blk_off < hit_valid_bytes) ? std::min(want, hit_valid_bytes - blk_off) : 0;
      if (avail > 0) {
        std::memcpy(dst, hit_src + blk_off, avail);
      }
      {
        std::lock_guard<std::mutex> lk(g_fuse_cache_mutex);
        --g_fuse_blocks[hit_idx].pin_count;
      }
      g_fuse_hits.fetch_add(1, std::memory_order_relaxed);
      g_fuse_bytes_ram.fetch_add(avail, std::memory_order_relaxed);
      total_read += avail;
      dst += avail;
      cur_off += static_cast<off_t>(avail);
      remaining -= avail;
      if (avail < want) {
        break;  // Reached EOF inside cached block
      }
      continue;
    }

    // 2. Cache miss: perform aligned 512 KB FUSE read COMPLETELY OUTSIDE any mutex.
    if (!t_fuse_stage) {
      t_fuse_stage.reset(new (std::nothrow) uint8_t[kFuseBlockSize]);
      if (!t_fuse_stage) {
        ssize_t direct;
        do {
          direct = g_real_pread_chk(fd, dst, remaining, cur_off, remaining);
        } while (direct < 0 && errno == EINTR);
        if (direct <= 0) return total_read ? static_cast<ssize_t>(total_read) : direct;
        return static_cast<ssize_t>(total_read) + direct;
      }
    }
    const off_t blk_base = static_cast<off_t>(blk_idx * kFuseBlockSize);
    const size_t expected = std::min<size_t>(kFuseBlockSize, meta.file_size - blk_base);
    size_t filled = 0;
    while (filled < expected) {
      const ssize_t r = g_real_pread_chk(fd,
                                         t_fuse_stage.get() + filled,
                                         expected - filled,
                                         blk_base + static_cast<off_t>(filled),
                                         static_cast<size_t>(-1));
      if (r < 0 && errno == EINTR) continue;
      if (r <= 0) {
        // A short read in the speculative tail must not poison the LRU or turn
        // the requested range into EOF. Retry just the caller's original bytes.
        g_fuse_retries.fetch_add(1, std::memory_order_relaxed);
        ssize_t direct;
        do {
          direct = g_real_pread_chk(fd, dst, remaining, cur_off, remaining);
        } while (direct < 0 && errno == EINTR);
        if (direct <= 0) {
          g_fuse_io_errors.fetch_add(1, std::memory_order_relaxed);
          return total_read ? static_cast<ssize_t>(total_read) : direct;
        }
        return static_cast<ssize_t>(total_read) + direct;
      }
      filled += static_cast<size_t>(r);
    }

    g_fuse_misses.fetch_add(1, std::memory_order_relaxed);
    const size_t avail = (blk_off < filled) ? std::min(want, filled - blk_off) : 0;
    if (avail > 0) {
      std::memcpy(dst, t_fuse_stage.get() + blk_off, avail);
    }
    total_read += avail;
    dst += avail;
    cur_off += static_cast<off_t>(avail);
    remaining -= avail;

    // 3. Publish the filled block via O(1) zero-copy pointer swap into LRU slot.
    if (filled > 0) {
      std::lock_guard<std::mutex> lk(g_fuse_cache_mutex);
      const FuseFdMeta& cur_meta = g_fuse_fds[fd];
      if (cur_meta.active && cur_meta.gen == meta.gen) {
        bool already_cached = false;
        int victim = -1;
        uint64_t oldest_tick = UINT64_MAX;
        for (size_t i = 0; i < kFuseCacheSlots; ++i) {
          const FuseBlockSlot& s = g_fuse_blocks[i];
          if (s.valid && s.dev == meta.dev && s.ino == meta.ino && s.block_idx == blk_idx) {
            already_cached = true;
            break;
          }
          if (s.pin_count != 0) continue;
          if (!s.valid) {
            victim = static_cast<int>(i);
            oldest_tick = 0;
          } else if (s.lru_tick < oldest_tick) {
            oldest_tick = s.lru_tick;
            victim = static_cast<int>(i);
          }
        }
        if (!already_cached && victim >= 0) {
          FuseBlockSlot& slot = g_fuse_blocks[victim];
          // A previously empty slot leaves a null TLS buffer. Allocate lazily
          // on the next miss, outside the lock, instead of on every first fill.
          slot.data.swap(t_fuse_stage);
          slot.dev = meta.dev;
          slot.ino = meta.ino;
          slot.block_idx = blk_idx;
          slot.valid_bytes = filled;
          slot.lru_tick = ++g_fuse_lru_tick;
          slot.valid = true;
        }
      }
    }

    if (avail < want) {
      break;  // Reached EOF
    }
  }

  MaybeLogFuseCacheStats();
  return static_cast<ssize_t>(total_read);
}

static bool PatchGotSlot(void* target_addr, void* new_func, void** old_func) {
  if (!target_addr) return false;
  uintptr_t page_size = sysconf(_SC_PAGESIZE);
  uintptr_t addr = (uintptr_t)target_addr;
  uintptr_t page_start = addr & ~(page_size - 1);
  uintptr_t page_end = (addr + sizeof(void*) - 1) & ~(page_size - 1);
  size_t len = page_end - page_start + page_size;

  if (mprotect((void*)page_start, len, PROT_READ | PROT_WRITE) != 0) {
    __android_log_print(ANDROID_LOG_ERROR, "BionicPthreadFix", "mprotect RW failed: %s", strerror(errno));
    return false;
  }

  if (old_func && !*old_func) {
    *old_func = *(void**)target_addr;
  }
  *(void**)target_addr = new_func;
  return true;
}

struct LibraryGotSlots {
  void** got_pthread_create = nullptr;
  void** got_pthread_join = nullptr;
  void** got_pthread_detach = nullptr;
  void** got_pthread_setname_np = nullptr;
  void** got_wait_multiple = nullptr;
  void** got_rex_wait = nullptr;
  void** got_rex_wait_multiple = nullptr;
  void** got_alertable_sleep = nullptr;
  void** got_maybe_yield = nullptr;
  void** got_resolve_indirect = nullptr;
  void** got_queue_user_callback = nullptr;
  void** got_cv_notify_all = nullptr;
  void** got_cv_notify_one = nullptr;
  void** got_sdl_open_audio_device_stream = nullptr;
  void** got_sdl_get_audio_device_format = nullptr;
  void** got_sdl_put_audio_stream_data = nullptr;
  void** got_sdl_push_event = nullptr;
  void** got_rex_sleep = nullptr;
  void** got_create_guest_output_paint_pipeline = nullptr;
  void** got_xma_write_register = nullptr;
  void** got_xma_context_enable = nullptr;
  void** got_xma_context_work = nullptr;
  void** got_hardware_concurrency = nullptr;
  void** got_timer_queue_queue_timer = nullptr;
  void** got_disruptor_wait_timed = nullptr;
  void** got_gpu_execute_interrupt = nullptr;
  void** got_open_2 = nullptr;
  void** got_close = nullptr;
  void** got_pread_chk = nullptr;
  void** got_pwrite_chk = nullptr;
  void** got_rex_open_file = nullptr;
  void** got_rex_alloc_fixed = nullptr;
  void** got_rex_dealloc_fixed = nullptr;
  void** got_rex_protect = nullptr;
  void** got_rex_query_protect = nullptr;
  void** got_rex_map_file_view = nullptr;
  void** got_rex_unmap_file_view = nullptr;
  void** got_vk_device_create_if_supported = nullptr;
  void** got_htg_xget_language = nullptr;
  void** got_htg_ke_wait_single = nullptr;
  void** got_htg_ke_wait_multiple = nullptr;
  void** got_htg_nt_wait_multiple_ex = nullptr;
  void** vtbl_xlivebase_dispatch_sync = nullptr;
  void** vtbl_xgi_dispatch_sync = nullptr;
};

static void ScanLibraryGot(const struct dl_phdr_info* info, LibraryGotSlots& out_slots) {
  ElfW(Addr) base = info->dlpi_addr;
  const ElfW(Phdr)* dynamic_phdr = nullptr;
  for (int i = 0; i < info->dlpi_phnum; ++i) {
    if (info->dlpi_phdr[i].p_type == PT_DYNAMIC) {
      dynamic_phdr = &info->dlpi_phdr[i];
      break;
    }
  }
  if (!dynamic_phdr) return;

  const ElfW(Dyn)* dyn = reinterpret_cast<const ElfW(Dyn)*>(base + dynamic_phdr->p_vaddr);
  const ElfW(Rela)* jmprel = nullptr;
  size_t pltrelsz = 0;
  const ElfW(Rela)* rela = nullptr;
  size_t relasz = 0;
  const ElfW(Sym)* symtab = nullptr;
  const char* strtab = nullptr;

  for (; dyn->d_tag != DT_NULL; ++dyn) {
    switch (dyn->d_tag) {
      case DT_JMPREL:
        jmprel = reinterpret_cast<const ElfW(Rela)*>(
            dyn->d_un.d_ptr < base ? base + dyn->d_un.d_ptr : dyn->d_un.d_ptr);
        break;
      case DT_PLTRELSZ:
        pltrelsz = dyn->d_un.d_val;
        break;
      case DT_RELA:
        rela = reinterpret_cast<const ElfW(Rela)*>(
            dyn->d_un.d_ptr < base ? base + dyn->d_un.d_ptr : dyn->d_un.d_ptr);
        break;
      case DT_RELASZ:
        relasz = dyn->d_un.d_val;
        break;
      case DT_SYMTAB:
        symtab = reinterpret_cast<const ElfW(Sym)*>(
            dyn->d_un.d_ptr < base ? base + dyn->d_un.d_ptr : dyn->d_un.d_ptr);
        break;
      case DT_STRTAB:
        strtab = reinterpret_cast<const char*>(
            dyn->d_un.d_ptr < base ? base + dyn->d_un.d_ptr : dyn->d_un.d_ptr);
        break;
    }
  }

  auto scan_relas = [&](const ElfW(Rela)* r, size_t sz) {
    if (!r || !symtab || !strtab) return;
    size_t count = sz / sizeof(ElfW(Rela));
    for (size_t i = 0; i < count; ++i) {
      uint32_t sym_idx = ELF64_R_SYM(r[i].r_info);
      const char* sym_name = strtab + symtab[sym_idx].st_name;
      void** slot = reinterpret_cast<void**>(base + r[i].r_offset);
      if (strcmp(sym_name, "pthread_create") == 0 && !out_slots.got_pthread_create) {
        out_slots.got_pthread_create = slot;
      } else if (strcmp(sym_name, "pthread_join") == 0 && !out_slots.got_pthread_join) {
        out_slots.got_pthread_join = slot;
      } else if (strcmp(sym_name, "pthread_detach") == 0 && !out_slots.got_pthread_detach) {
        out_slots.got_pthread_detach = slot;
      } else if (strcmp(sym_name, "pthread_setname_np") == 0 && !out_slots.got_pthread_setname_np) {
        out_slots.got_pthread_setname_np = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex6thread18PosixConditionBase12WaitMultipleEONSt6__ndk16vectorIPS1_NS2_9allocatorIS4_EEEEbNS2_6chrono8durationIxNS2_5ratioILl1ELl1000EEEEE") == 0 &&
                 !out_slots.got_wait_multiple) {
        out_slots.got_wait_multiple = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex6thread4WaitEPNS0_10WaitHandleEbNSt6__ndk16chrono8durationIxNS3_5ratioILl1ELl1000EEEEE") == 0 &&
                 !out_slots.got_rex_wait) {
        out_slots.got_rex_wait = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex6thread12WaitMultipleEPPNS0_10WaitHandleEmbbNSt6__ndk16chrono8durationIxNS4_5ratioILl1ELl1000EEEEE") == 0 &&
                 !out_slots.got_rex_wait_multiple) {
        out_slots.got_rex_wait_multiple = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex6thread14AlertableSleepENSt6__ndk16chrono8durationIxNS1_5ratioILl1ELl1000000EEEEE") == 0 &&
                 !out_slots.got_alertable_sleep) {
        out_slots.got_alertable_sleep = slot;
      } else if (strcmp(sym_name, "_ZN3rex6thread10MaybeYieldEv") == 0 &&
                 !out_slots.got_maybe_yield) {
        out_slots.got_maybe_yield = slot;
      } else if (strcmp(sym_name, "_ZN3rex7runtime23ResolveIndirectFunctionEj") == 0 &&
                 !out_slots.got_resolve_indirect) {
        out_slots.got_resolve_indirect = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex6thread14PosixConditionINS0_6ThreadEE17QueueUserCallbackENSt6__ndk18functionIFvvEEE") == 0 &&
                 !out_slots.got_queue_user_callback) {
        out_slots.got_queue_user_callback = slot;
      } else if (strcmp(sym_name, "_ZNSt6__ndk118condition_variable10notify_allEv") == 0 &&
                 !out_slots.got_cv_notify_all) {
        out_slots.got_cv_notify_all = slot;
      } else if (strcmp(sym_name, "_ZNSt6__ndk118condition_variable10notify_oneEv") == 0 &&
                 !out_slots.got_cv_notify_one) {
        out_slots.got_cv_notify_one = slot;
      } else if (strcmp(sym_name, "SDL_OpenAudioDeviceStream") == 0 &&
                 !out_slots.got_sdl_open_audio_device_stream) {
        out_slots.got_sdl_open_audio_device_stream = slot;
      } else if (strcmp(sym_name, "SDL_GetAudioDeviceFormat") == 0 &&
                 !out_slots.got_sdl_get_audio_device_format) {
        out_slots.got_sdl_get_audio_device_format = slot;
      } else if (strcmp(sym_name, "SDL_PutAudioStreamData") == 0 &&
                 !out_slots.got_sdl_put_audio_stream_data) {
        out_slots.got_sdl_put_audio_stream_data = slot;
      } else if (strcmp(sym_name, "SDL_PushEvent") == 0 &&
                 !out_slots.got_sdl_push_event) {
        out_slots.got_sdl_push_event = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex6thread5SleepENSt6__ndk16chrono8durationIxNS1_5ratioILl1ELl1000000EEEEE") == 0 &&
                 !out_slots.got_rex_sleep) {
        out_slots.got_rex_sleep = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex2ui6vulkan15VulkanPresenter30CreateGuestOutputPaintPipelineENS0_9Presenter22GuestOutputPaintEffectEP14VkRenderPass_T") == 0 &&
                 !out_slots.got_create_guest_output_paint_pipeline) {
        out_slots.got_create_guest_output_paint_pipeline = slot;
      } else if (strcmp(sym_name, "_ZN3rex5audio10XmaDecoder13WriteRegisterEjj") == 0 &&
                 !out_slots.got_xma_write_register) {
        out_slots.got_xma_write_register = slot;
      } else if (strcmp(sym_name, "_ZN3rex5audio10XmaContext6EnableEv") == 0 &&
                 !out_slots.got_xma_context_enable) {
        out_slots.got_xma_context_enable = slot;
      } else if (strcmp(sym_name, "_ZN3rex5audio10XmaContext4WorkEv") == 0 &&
                 !out_slots.got_xma_context_work) {
        out_slots.got_xma_context_work = slot;
      } else if (strcmp(sym_name, "_ZNSt6__ndk16thread20hardware_concurrencyEv") == 0 &&
                 !out_slots.got_hardware_concurrency) {
        out_slots.got_hardware_concurrency = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex6thread10TimerQueue10QueueTimerENSt6__ndk110shared_ptrINS0_18TimerQueueWaitItemEEE") == 0 &&
                 !out_slots.got_timer_queue_queue_timer) {
        out_slots.got_timer_queue_queue_timer = slot;
      } else if (strcmp(sym_name,
                        "_ZN13disruptorplus18spin_wait_strategy20wait_until_publishedINSt6__ndk16chrono12steady_clockENS3_8durationIxNS2_5ratioILl1ELl1000000000EEEEEEEmmmPKPKNS2_6atomicImEERKNS3_10time_pointIT_T0_EE") == 0 &&
                 !out_slots.got_disruptor_wait_timed) {
        out_slots.got_disruptor_wait_timed = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex7runtime18FunctionDispatcher16ExecuteInterruptEPNS0_11ThreadStateEjPmm") == 0 &&
                 !out_slots.got_gpu_execute_interrupt) {
        out_slots.got_gpu_execute_interrupt = slot;
      } else if (strcmp(sym_name, "__open_2") == 0 && !out_slots.got_open_2) {
        out_slots.got_open_2 = slot;
      } else if (strcmp(sym_name, "close") == 0 && !out_slots.got_close) {
        out_slots.got_close = slot;
      } else if (strcmp(sym_name, "__pread_chk") == 0 && !out_slots.got_pread_chk) {
        out_slots.got_pread_chk = slot;
      } else if (strcmp(sym_name, "__pwrite_chk") == 0 && !out_slots.got_pwrite_chk) {
        out_slots.got_pwrite_chk = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex10filesystem8OpenFileERKNSt6__ndk14__fs10filesystem4pathENS1_17basic_string_viewIcNS1_11char_traitsIcEEEE") == 0 &&
                 !out_slots.got_rex_open_file) {
        out_slots.got_rex_open_file = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex6memory10AllocFixedEPvmNS0_14AllocationTypeENS0_10PageAccessE") == 0 &&
                 !out_slots.got_rex_alloc_fixed) {
        out_slots.got_rex_alloc_fixed = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex6memory12DeallocFixedEPvmNS0_16DeallocationTypeE") == 0 &&
                 !out_slots.got_rex_dealloc_fixed) {
        out_slots.got_rex_dealloc_fixed = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex6memory7ProtectEPvmNS0_10PageAccessEPS2_") == 0 &&
                 !out_slots.got_rex_protect) {
        out_slots.got_rex_protect = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex6memory12QueryProtectEPvRmRNS0_10PageAccessE") == 0 &&
                 !out_slots.got_rex_query_protect) {
        out_slots.got_rex_query_protect = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex6memory11MapFileViewElPvmNS0_10PageAccessEm") == 0 &&
                 !out_slots.got_rex_map_file_view) {
        out_slots.got_rex_map_file_view = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex6memory13UnmapFileViewElPvm") == 0 &&
                 !out_slots.got_rex_unmap_file_view) {
        out_slots.got_rex_unmap_file_view = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex2ui6vulkan12VulkanDevice17CreateIfSupportedEPKNS1_14VulkanInstanceEP18VkPhysicalDevice_Tbb") == 0 &&
                 !out_slots.got_vk_device_create_if_supported) {
        out_slots.got_vk_device_create_if_supported = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex3ppc19HostToGuestFunctionITnDaXadL_ZNS_6kernel3xam18XGetLanguage_entryEvEEEEvR10PPCContextPh") == 0 &&
                 !out_slots.got_htg_xget_language) {
        out_slots.got_htg_xget_language = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex3ppc19HostToGuestFunctionITnDaXadL_ZNS_6kernel8xboxkrnl27KeWaitForSingleObject_entryENS_9MappedPtrIvEEjjjNS4_INS_12endian_storeImLNSt6__ndk16endianE64206EEEEEEEEEvR10PPCContextPh") == 0 &&
                 !out_slots.got_htg_ke_wait_single) {
        out_slots.got_htg_ke_wait_single = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex3ppc19HostToGuestFunctionITnDaXadL_ZNS_6kernel8xboxkrnl30KeWaitForMultipleObjects_entryEjNS_9MappedPtrINS_12endian_storeIjLNSt6__ndk16endianE64206EEEEEjjjjNS4_INS5_ImLS7_64206EEEEENS4_IvEEEEEEvR10PPCContextPh") == 0 &&
                 !out_slots.got_htg_ke_wait_multiple) {
        out_slots.got_htg_ke_wait_multiple = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex3ppc19HostToGuestFunctionITnDaXadL_ZNS_6kernel8xboxkrnl32NtWaitForMultipleObjectsEx_entryEjNS_9MappedPtrINS_12endian_storeIjLNSt6__ndk16endianE64206EEEEEjjjNS4_INS5_ImLS7_64206EEEEEEEEEvR10PPCContextPh") == 0 &&
                 !out_slots.got_htg_nt_wait_multiple_ex) {
        out_slots.got_htg_nt_wait_multiple_ex = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex6kernel3xam4apps12XLiveBaseApp19DispatchMessageSyncEjjj") == 0 &&
                 !out_slots.vtbl_xlivebase_dispatch_sync) {
        out_slots.vtbl_xlivebase_dispatch_sync = slot;
      } else if (strcmp(sym_name,
                        "_ZN3rex6kernel3xam4apps6XgiApp19DispatchMessageSyncEjjj") == 0 &&
                 !out_slots.vtbl_xgi_dispatch_sync) {
        out_slots.vtbl_xgi_dispatch_sync = slot;
      }
    }
  };

  scan_relas(jmprel, pltrelsz);
  scan_relas(rela, relasz);
}

// Runtime-gated bypass of Xenos host Vulkan rendering when renderer=dante (DiligentCore) is active.
// Allows Xenos CommandProcessor to keep processing fences, interrupts, register writes, and sync
// while skipping 100% of Xenos Vulkan draws, resolves, shader loads, queue submits, and swaps.
static std::atomic<bool> g_xenos_host_rendering_disabled{false};

using XenosIssueSwapFn = void (*)(void*, uint32_t, uint32_t, uint32_t);
using XenosOnPrimaryBufferEndFn = void (*)(void*);
using XenosLoadShaderFn = void* (*)(void*, uint32_t, uint32_t, const uint32_t*, uint32_t);
using XenosIssueDrawFn = bool (*)(void*, uint32_t, uint32_t, void*, bool);
using XenosIssueCopyFn = bool (*)(void*);

static XenosIssueSwapFn g_real_xenos_issue_swap = nullptr;
static XenosOnPrimaryBufferEndFn g_real_xenos_on_primary_buffer_end = nullptr;
static XenosLoadShaderFn g_real_xenos_load_shader = nullptr;
static XenosIssueDrawFn g_real_xenos_issue_draw = nullptr;
static XenosIssueCopyFn g_real_xenos_issue_copy = nullptr;

// These callbacks run on the emulated command processor thread. The SDK owns
// the processor, its register file and the memory mapping for the whole run.
static std::atomic<rex::graphics::GraphicsSystem*> g_movie_graphics{nullptr};
static dantes::menu::SmokeGuard g_xenos_smoke;
static uint32_t g_movie_draws = 0, g_movie_copies = 0;

static bool XenosMenuVideo(void* self, uint32_t indices) noexcept {
  namespace rg = rex::graphics;
  auto* gfx = g_movie_graphics.load(std::memory_order_acquire);
  if (!gfx || gfx->command_processor() != self) return false;
  const auto& regs = *gfx->register_file();
  const auto mode = regs.Get<rg::reg::RB_MODECONTROL>().edram_mode;
  if (mode == rg::xenos::EdramMode::kCopy) {
    ++g_movie_copies;
    return false;  // Resolves always go through the original command processor.
  }
  ++g_movie_draws;
  if (indices < 3 || indices > 384 || mode != rg::xenos::EdramMode::kColorDepth)
    return false;
  const auto* ps = gfx->command_processor()->active_pixel_shader();
  if (!ps || !ps->is_ucode_analyzed() || ps->memexport_eM_written()) return false;
  // Unused fetch slots may retain the last video for an entire level. Consult
  // only the active pixel shader, even when a stale binding looks like smoke.
  for (const auto& binding : ps->texture_bindings()) {
    if (binding.fetch_constant >= 32) continue;
    const auto texture = regs.GetTextureFetch(binding.fetch_constant);
    if (!dantes::menu::IsLuma(texture) || !gfx->memory()) continue;
    if (indices > 12) {
      bool chroma = false;
      for (const auto& b : ps->texture_bindings()) {
        if (b.fetch_constant < 32 &&
            dantes::menu::IsChroma(regs.GetTextureFetch(b.fetch_constant))) {
          chroma = true;
          break;
        }
      }
      if (!chroma) continue;
    }
    if (dantes::menu::ShouldOmit(g_xenos_smoke, texture, gfx->memory()->physical_membase()))
      return true;
  }
  return false;
}


static void HookedXenosIssueSwap(void* self, uint32_t front_ptr, uint32_t front_w, uint32_t front_h) {
  if (g_xenos_host_rendering_disabled.load(std::memory_order_relaxed)) return;
  dantes::menu::Finish(g_xenos_smoke, "xenos", g_movie_draws, g_movie_copies);
  g_movie_draws = g_movie_copies = 0;
  if (g_real_xenos_issue_swap) g_real_xenos_issue_swap(self, front_ptr, front_w, front_h);
}

static void HookedXenosOnPrimaryBufferEnd(void* self) {
  if (g_xenos_host_rendering_disabled.load(std::memory_order_relaxed)) return;
  if (g_real_xenos_on_primary_buffer_end) g_real_xenos_on_primary_buffer_end(self);
}

static void* HookedXenosLoadShader(void* self, uint32_t shader_type, uint32_t guest_addr,
                                   const uint32_t* host_addr, uint32_t dword_count) {
  if (g_xenos_host_rendering_disabled.load(std::memory_order_relaxed)) return nullptr;
  return g_real_xenos_load_shader
             ? g_real_xenos_load_shader(self, shader_type, guest_addr, host_addr, dword_count)
             : nullptr;
}

static bool HookedXenosIssueDraw(void* self, uint32_t prim_type, uint32_t index_count,
                                 void* index_buffer_info, bool major_mode_explicit) {
  if (g_xenos_host_rendering_disabled.load(std::memory_order_relaxed)) return true;
  if (XenosMenuVideo(self, index_count)) return true;
  return g_real_xenos_issue_draw
             ? g_real_xenos_issue_draw(self, prim_type, index_count, index_buffer_info,
                                       major_mode_explicit)
             : false;
}

static bool HookedXenosIssueCopy(void* self) {
  if (g_xenos_host_rendering_disabled.load(std::memory_order_relaxed)) return true;
  return g_real_xenos_issue_copy ? g_real_xenos_issue_copy(self) : false;
}

static int DlIteratePatchGpuCallback(struct dl_phdr_info* info, size_t, void*) {
  if (!info->dlpi_name) return 0;
  if (strstr(info->dlpi_name, "librexgpu-xenos") == nullptr) return 0;

  LibraryGotSlots slots{};
  ScanLibraryGot(info, slots);
  if (slots.got_cv_notify_all) {
    PatchGotSlot(slots.got_cv_notify_all, (void*)&HookedCvNotifyAll, (void**)&g_real_cv_notify_all);
  }
  if (slots.got_cv_notify_one) {
    PatchGotSlot(slots.got_cv_notify_one, (void*)&HookedCvNotifyOne, (void**)&g_real_cv_notify_one);
  }
  if (slots.got_maybe_yield) {
    PatchGotSlot(slots.got_maybe_yield, (void*)&HookedGpuMaybeYield, (void**)&g_real_gpu_maybe_yield);
  }
  if (!slots.got_rex_sleep) {
    slots.got_rex_sleep = reinterpret_cast<void**>(info->dlpi_addr + 0x453a28);
  }
  if (slots.got_rex_sleep) {
    PatchGotSlot(slots.got_rex_sleep, (void*)&HookedGpuSleep, (void**)&g_real_gpu_sleep);
  }
  if (!slots.got_gpu_execute_interrupt) {
    slots.got_gpu_execute_interrupt = reinterpret_cast<void**>(info->dlpi_addr + 0x4539e8);
  }
  if (slots.got_gpu_execute_interrupt) {
    PatchGotSlot(slots.got_gpu_execute_interrupt,
                 (void*)&HookedGpuExecuteInterrupt,
                 (void**)&g_real_gpu_execute_interrupt);
  }
  if (slots.got_rex_wait) {
    PatchGotSlot(slots.got_rex_wait, (void*)&HookedRexWait, (void**)&g_real_rex_wait);
  }
  if (slots.got_rex_wait_multiple) {
    PatchGotSlot(slots.got_rex_wait_multiple, (void*)&HookedRexWaitMultiple, (void**)&g_real_rex_wait_multiple);
  }
  if (!slots.got_rex_open_file) {
    slots.got_rex_open_file = reinterpret_cast<void**>(info->dlpi_addr + 0x453930);
  }
  if (slots.got_rex_open_file) {
    PatchGotSlot(slots.got_rex_open_file, (void*)&HookedRexOpenFile, (void**)&g_real_rex_open_file);
  }

  // Patch VulkanCommandProcessor vtable slots in librexgpu-xenosrd.so (only after verifying
  // all 5 exact function pointers match this prebuilt binary).
  bool vtable_patched = false;
  if (strstr(info->dlpi_name, "librexgpu-xenosrd.so") != nullptr) {
    const uintptr_t base = static_cast<uintptr_t>(info->dlpi_addr);
    void** slot_swap = reinterpret_cast<void**>(base + 0x44a778);
    void** slot_pbe = reinterpret_cast<void**>(base + 0x44a7d8);
    void** slot_load = reinterpret_cast<void**>(base + 0x44a7e8);
    void** slot_draw = reinterpret_cast<void**>(base + 0x44a7f0);
    void** slot_copy = reinterpret_cast<void**>(base + 0x44a7f8);
    const void* exp_swap = reinterpret_cast<const void*>(base + 0x2d03a8);
    const void* exp_pbe = reinterpret_cast<const void*>(base + 0x2d4988);
    const void* exp_load = reinterpret_cast<const void*>(base + 0x2d49ec);
    const void* exp_draw = reinterpret_cast<const void*>(base + 0x2d49fc);
    const void* exp_copy = reinterpret_cast<const void*>(base + 0x2d99e4);
    if (*slot_swap == exp_swap && *slot_pbe == exp_pbe && *slot_load == exp_load &&
        *slot_draw == exp_draw && *slot_copy == exp_copy) {
      PatchGotSlot(slot_swap, (void*)&HookedXenosIssueSwap, (void**)&g_real_xenos_issue_swap);
      PatchGotSlot(slot_pbe, (void*)&HookedXenosOnPrimaryBufferEnd,
                   (void**)&g_real_xenos_on_primary_buffer_end);
      PatchGotSlot(slot_load, (void*)&HookedXenosLoadShader, (void**)&g_real_xenos_load_shader);
      PatchGotSlot(slot_draw, (void*)&HookedXenosIssueDraw, (void**)&g_real_xenos_issue_draw);
      PatchGotSlot(slot_copy, (void*)&HookedXenosIssueCopy, (void**)&g_real_xenos_issue_copy);
      vtable_patched = true;
    } else {
      __android_log_print(ANDROID_LOG_WARN, "DantesNative",
                          "VulkanCommandProcessor vtable signature mismatch — skipping Xenos bypass "
                          "(swap=%p/%p draw=%p/%p copy=%p/%p)",
                          *slot_swap, exp_swap, *slot_draw, exp_draw, *slot_copy, exp_copy);
    }
  }
  __android_log_print(ANDROID_LOG_INFO, "BionicPthreadFix",
                      "Patched %s GOT v13 (notify=%p/%p, wait=%p/%p, yield=%p, sleep=%p, irq=%p, openf=%p, xenos_vtable=%d)",
                      info->dlpi_name, slots.got_cv_notify_all, slots.got_cv_notify_one,
                      slots.got_rex_wait, slots.got_rex_wait_multiple, slots.got_maybe_yield,
                      slots.got_rex_sleep, slots.got_gpu_execute_interrupt, slots.got_rex_open_file,
                      vtable_patched ? 1 : 0);
  return 0;
}

static int DlIteratePatchCallback(struct dl_phdr_info* info, size_t, void*) {
  if (!info->dlpi_name) return 0;

  bool is_rexruntime = strstr(info->dlpi_name, "librexruntimerd.so") != nullptr;
  bool is_downpour = strstr(info->dlpi_name, "libdantes_inferno.so") != nullptr ||
                     strstr(info->dlpi_name, "libdantes_inferno_tu2.so") != nullptr;

  if (is_rexruntime || is_downpour) {
    LibraryGotSlots slots{};
    ScanLibraryGot(info, slots);

    if (is_rexruntime) {
      // Fallback to verified ELF relocations if dynamic scan did not locate all slots
      if (!slots.got_pthread_create) slots.got_pthread_create = reinterpret_cast<void**>(info->dlpi_addr + 0x85d728);
      if (!slots.got_pthread_join) slots.got_pthread_join = reinterpret_cast<void**>(info->dlpi_addr + 0x85de68);
      if (!slots.got_pthread_detach) slots.got_pthread_detach = reinterpret_cast<void**>(info->dlpi_addr + 0x866c88);
      if (!slots.got_pthread_setname_np) slots.got_pthread_setname_np = reinterpret_cast<void**>(info->dlpi_addr + 0x85de28);
      if (!slots.got_wait_multiple) slots.got_wait_multiple = reinterpret_cast<void**>(info->dlpi_addr + 0x85dde0);
      if (!slots.got_rex_wait) slots.got_rex_wait = reinterpret_cast<void**>(info->dlpi_addr + 0x85ddb0);
      if (!slots.got_rex_wait_multiple) slots.got_rex_wait_multiple = reinterpret_cast<void**>(info->dlpi_addr + 0x85ddd8);
      if (!slots.got_alertable_sleep) slots.got_alertable_sleep = reinterpret_cast<void**>(info->dlpi_addr + 0x85dd70);
      if (!slots.got_maybe_yield) slots.got_maybe_yield = reinterpret_cast<void**>(info->dlpi_addr + 0x85dd50);
      if (!slots.got_queue_user_callback) slots.got_queue_user_callback = reinterpret_cast<void**>(info->dlpi_addr + 0x85deb0);
      if (!slots.got_cv_notify_all) slots.got_cv_notify_all = reinterpret_cast<void**>(info->dlpi_addr + 0x85de20);
      if (!slots.got_cv_notify_one) slots.got_cv_notify_one = reinterpret_cast<void**>(info->dlpi_addr + 0x864c98);
      if (!slots.got_sdl_open_audio_device_stream) slots.got_sdl_open_audio_device_stream = reinterpret_cast<void**>(info->dlpi_addr + 0x85f598);
      if (!slots.got_sdl_get_audio_device_format) slots.got_sdl_get_audio_device_format = reinterpret_cast<void**>(info->dlpi_addr + 0x85f5a8);
      if (!slots.got_sdl_put_audio_stream_data) slots.got_sdl_put_audio_stream_data = reinterpret_cast<void**>(info->dlpi_addr + 0x85f5d0);
      if (!slots.got_sdl_push_event) slots.got_sdl_push_event = reinterpret_cast<void**>(info->dlpi_addr + 0x85e7a8);
      if (!slots.got_create_guest_output_paint_pipeline) slots.got_create_guest_output_paint_pipeline = reinterpret_cast<void**>(info->dlpi_addr + 0x85f300);
      if (!slots.got_xma_write_register) slots.got_xma_write_register = reinterpret_cast<void**>(info->dlpi_addr + 0x85f510);
      if (!slots.got_hardware_concurrency) slots.got_hardware_concurrency = reinterpret_cast<void**>(info->dlpi_addr + 0x85d820);
      if (!slots.got_timer_queue_queue_timer) slots.got_timer_queue_queue_timer = reinterpret_cast<void**>(info->dlpi_addr + 0x85d890);
      if (!slots.got_disruptor_wait_timed) slots.got_disruptor_wait_timed = reinterpret_cast<void**>(info->dlpi_addr + 0x85d8e0);
      if (!slots.got_close) slots.got_close = reinterpret_cast<void**>(info->dlpi_addr + 0x85db50);
      if (!slots.got_open_2) slots.got_open_2 = reinterpret_cast<void**>(info->dlpi_addr + 0x85db60);
      if (!slots.got_pread_chk) slots.got_pread_chk = reinterpret_cast<void**>(info->dlpi_addr + 0x85dbb8);
      if (!slots.got_pwrite_chk) slots.got_pwrite_chk = reinterpret_cast<void**>(info->dlpi_addr + 0x85dbc0);
      if (!slots.got_rex_open_file) slots.got_rex_open_file = reinterpret_cast<void**>(info->dlpi_addr + 0x85d500);
      if (!slots.got_rex_alloc_fixed) slots.got_rex_alloc_fixed = reinterpret_cast<void**>(info->dlpi_addr + 0x85dc68);
      if (!slots.got_rex_dealloc_fixed) slots.got_rex_dealloc_fixed = reinterpret_cast<void**>(info->dlpi_addr + 0x85dc80);
      if (!slots.got_rex_protect) slots.got_rex_protect = reinterpret_cast<void**>(info->dlpi_addr + 0x85dc90);
      if (!slots.got_rex_query_protect) slots.got_rex_query_protect = reinterpret_cast<void**>(info->dlpi_addr + 0x85dca8);
      if (!slots.got_rex_map_file_view) slots.got_rex_map_file_view = reinterpret_cast<void**>(info->dlpi_addr + 0x85dcd0);
      if (!slots.got_rex_unmap_file_view) slots.got_rex_unmap_file_view = reinterpret_cast<void**>(info->dlpi_addr + 0x85dce0);
      if (!slots.got_vk_device_create_if_supported) {
        slots.got_vk_device_create_if_supported = reinterpret_cast<void**>(info->dlpi_addr + 0x85ec60);
      }
      if (!slots.got_htg_xget_language) {
        slots.got_htg_xget_language = reinterpret_cast<void**>(info->dlpi_addr + 0x8628c8);
      }
      if (!slots.got_htg_ke_wait_single) {
        slots.got_htg_ke_wait_single = reinterpret_cast<void**>(info->dlpi_addr + 0x863f70);
      }
      if (!slots.got_htg_ke_wait_multiple) {
        slots.got_htg_ke_wait_multiple = reinterpret_cast<void**>(info->dlpi_addr + 0x863f80);
      }
      if (!slots.got_htg_nt_wait_multiple_ex) {
        slots.got_htg_nt_wait_multiple_ex = reinterpret_cast<void**>(info->dlpi_addr + 0x863f88);
      }
      if (!slots.vtbl_xlivebase_dispatch_sync) {
        void** cand = reinterpret_cast<void**>(info->dlpi_addr + 0x8378f8);
        if (*cand == reinterpret_cast<void*>(info->dlpi_addr + 0x63dc18)) {
          slots.vtbl_xlivebase_dispatch_sync = cand;
        }
      }
      if (!slots.vtbl_xgi_dispatch_sync) {
        void** cand = reinterpret_cast<void**>(info->dlpi_addr + 0x8378b8);
        if (*cand == reinterpret_cast<void*>(info->dlpi_addr + 0x639d58)) {
          slots.vtbl_xgi_dispatch_sync = cand;
        }
      }

      if (!g_real_xma_context_enable) {
        g_real_xma_context_enable = reinterpret_cast<XmaContextEnableFn>(
            slots.got_xma_context_enable ? *slots.got_xma_context_enable
                                         : dlsym(RTLD_DEFAULT, "_ZN3rex5audio10XmaContext6EnableEv"));
      }
      if (!g_real_xma_context_work) {
        g_real_xma_context_work = reinterpret_cast<XmaContextWorkFn>(
            slots.got_xma_context_work ? *slots.got_xma_context_work
                                       : dlsym(RTLD_DEFAULT, "_ZN3rex5audio10XmaContext4WorkEv"));
      }

      PatchGotSlot(slots.got_pthread_create, (void*)&HookedPthreadCreate, (void**)&g_real_pthread_create);
      PatchGotSlot(slots.got_pthread_join, (void*)&HookedPthreadJoin, (void**)&g_real_pthread_join);
      PatchGotSlot(slots.got_pthread_detach, (void*)&HookedPthreadDetach, (void**)&g_real_pthread_detach);
      PatchGotSlot(slots.got_pthread_setname_np, (void*)&HookedPthreadSetNameNp, (void**)&g_real_pthread_setname_np);
      PatchGotSlot(slots.got_cv_notify_all, (void*)&HookedCvNotifyAll, (void**)&g_real_cv_notify_all);
      PatchGotSlot(slots.got_cv_notify_one, (void*)&HookedCvNotifyOne, (void**)&g_real_cv_notify_one);
      PatchGotSlot(slots.got_queue_user_callback, (void*)&HookedQueueUserCallback, (void**)&g_real_queue_user_callback);
      PatchGotSlot(slots.got_wait_multiple, (void*)&HookedPosixWaitMultiple, (void**)&g_real_posix_wait_multiple);
      PatchGotSlot(slots.got_rex_wait, (void*)&HookedRexWait, (void**)&g_real_rex_wait);
      PatchGotSlot(slots.got_rex_wait_multiple, (void*)&HookedRexWaitMultiple, (void**)&g_real_rex_wait_multiple);
      PatchGotSlot(slots.got_alertable_sleep, (void*)&HookedAlertableSleep, (void**)&g_real_alertable_sleep);
      PatchGotSlot(slots.got_maybe_yield, (void*)&HookedMaybeYield, (void**)&g_real_maybe_yield);
      PatchGotSlot(slots.got_sdl_open_audio_device_stream, (void*)&HookedSDLOpenAudioDeviceStream, (void**)&g_real_sdl_open_audio_device_stream);
      PatchGotSlot(slots.got_sdl_get_audio_device_format, (void*)&HookedSDLGetAudioDeviceFormat, (void**)&g_real_sdl_get_audio_device_format);
      PatchGotSlot(slots.got_sdl_put_audio_stream_data, (void*)&HookedSDLPutAudioStreamData, (void**)&g_real_sdl_put_audio_stream_data);
      PatchGotSlot(slots.got_sdl_push_event, (void*)&HookedSDLPushEvent, (void**)&g_real_sdl_push_event);
      PatchGotSlot(slots.got_create_guest_output_paint_pipeline,
                   (void*)&HookedCreateGuestOutputPaintPipeline,
                   (void**)&g_real_create_guest_output_paint_pipeline);
      if (g_real_xma_context_enable && g_real_xma_context_work) {
        PatchGotSlot(slots.got_xma_write_register,
                     (void*)&HookedXmaWriteRegister,
                     (void**)&g_real_xma_write_register);
      }
      PatchGotSlot(slots.got_hardware_concurrency,
                   (void*)&HookedHardwareConcurrency,
                   (void**)&g_real_hardware_concurrency);
      PatchGotSlot(slots.got_timer_queue_queue_timer,
                   (void*)&HookedTimerQueueQueueTimer,
                   (void**)&g_real_timer_queue_queue_timer);
      PatchGotSlot(slots.got_disruptor_wait_timed,
                   (void*)&HookedDisruptorWaitUntilPublishedTimed,
                   (void**)&g_real_disruptor_wait_timed);
      PatchGotSlot(slots.got_open_2, (void*)&HookedRuntimeOpen2, (void**)&g_real_open_2);
      PatchGotSlot(slots.got_close, (void*)&HookedRuntimeClose, (void**)&g_real_close);
      PatchGotSlot(slots.got_pread_chk, (void*)&HookedRuntimePreadChk, (void**)&g_real_pread_chk);
      PatchGotSlot(slots.got_pwrite_chk, (void*)&HookedRuntimePwriteChk, (void**)&g_real_pwrite_chk);
      PatchGotSlot(slots.got_rex_open_file, (void*)&HookedRexOpenFile, (void**)&g_real_rex_open_file);
      PatchGotSlot(slots.got_rex_alloc_fixed, (void*)&HookedRexAllocFixed, (void**)&g_real_rex_alloc_fixed);
      PatchGotSlot(slots.got_rex_dealloc_fixed, (void*)&HookedRexDeallocFixed, (void**)&g_real_rex_dealloc_fixed);
      PatchGotSlot(slots.got_rex_protect, (void*)&HookedRexProtect, (void**)&g_real_rex_protect);
      PatchGotSlot(slots.got_rex_query_protect, (void*)&HookedRexQueryProtect, (void**)&g_real_rex_query_protect);
      PatchGotSlot(slots.got_rex_map_file_view, (void*)&HookedRexMapFileView, (void**)&g_real_rex_map_file_view);
      PatchGotSlot(slots.got_rex_unmap_file_view, (void*)&HookedRexUnmapFileView, (void**)&g_real_rex_unmap_file_view);
      PatchGotSlot(slots.got_vk_device_create_if_supported,
                   (void*)&HookedVulkanDeviceCreateIfSupported,
                   (void**)&g_real_vk_device_create_if_supported);
      PatchGotSlot(slots.got_htg_xget_language,
                   (void*)&HookedImpXGetLanguage,
                   (void**)&g_real_imp_xget_language);
      PatchGotSlot(slots.got_htg_ke_wait_single,
                   (void*)&HookedImpKeWaitForSingleObject,
                   (void**)&g_real_imp_ke_wait_single);
      PatchGotSlot(slots.got_htg_ke_wait_multiple,
                   (void*)&HookedImpKeWaitForMultipleObjects,
                   (void**)&g_real_imp_ke_wait_multiple);
      PatchGotSlot(slots.got_htg_nt_wait_multiple_ex,
                   (void*)&HookedImpNtWaitForMultipleObjectsEx,
                   (void**)&g_real_imp_nt_wait_multiple_ex);
      if (slots.vtbl_xlivebase_dispatch_sync) {
        PatchGotSlot(slots.vtbl_xlivebase_dispatch_sync,
                     (void*)&HookedXLiveBaseDispatchMessageSync,
                     (void**)&g_real_xlivebase_dispatch_sync);
      }
      if (slots.vtbl_xgi_dispatch_sync) {
        PatchGotSlot(slots.vtbl_xgi_dispatch_sync,
                     (void*)&HookedXgiAppDispatchMessageSync,
                     (void**)&g_real_xgi_dispatch_sync);
      }
      if (slots.got_resolve_indirect) {
        PatchGotSlot(slots.got_resolve_indirect, (void*)&HookedResolveIndirectFunction,
                     (void**)&g_real_resolve_indirect);
        if (g_real_resolve_indirect && !g_invalid_function_trap_ptr.load(std::memory_order_acquire)) {
          g_invalid_function_trap_ptr.store(g_real_resolve_indirect(0), std::memory_order_release);
        }
      }
      __android_log_print(ANDROID_LOG_INFO, "BionicPthreadFix",
                          "Patched librexruntimerd.so GOT v15 (wait=%p, sleep=%p, yield=%p, qcb=%p, notify=%p/%p, sdl=%p/%p/%p/%p, pipe=%p, xma=%p[%p/%p], tq=%p/%p/%p, fuse=%p/%p/%p/%p, openf=%p, mem=%p/%p, vkdev=%p, imp=%p/%p/%p/%p, xlive=%p, xgi=%p)",
                          slots.got_wait_multiple, slots.got_alertable_sleep, slots.got_maybe_yield,
                          slots.got_queue_user_callback, slots.got_cv_notify_all, slots.got_cv_notify_one,
                          slots.got_sdl_open_audio_device_stream, slots.got_sdl_get_audio_device_format,
                          slots.got_sdl_put_audio_stream_data, slots.got_sdl_push_event,
                          slots.got_create_guest_output_paint_pipeline, slots.got_xma_write_register,
                          reinterpret_cast<void*>(g_real_xma_context_enable),
                          reinterpret_cast<void*>(g_real_xma_context_work),
                          slots.got_hardware_concurrency, slots.got_timer_queue_queue_timer,
                          slots.got_disruptor_wait_timed,
                          slots.got_open_2, slots.got_close, slots.got_pread_chk, slots.got_pwrite_chk,
                          slots.got_rex_open_file, slots.got_rex_protect, slots.got_rex_query_protect,
                          slots.got_vk_device_create_if_supported,
                          slots.got_htg_xget_language, slots.got_htg_ke_wait_single,
                          slots.got_htg_ke_wait_multiple, slots.got_htg_nt_wait_multiple_ex,
                          slots.vtbl_xlivebase_dispatch_sync, slots.vtbl_xgi_dispatch_sync);
    } else if (is_downpour) {
      if (slots.got_pthread_create) {
        PatchGotSlot(slots.got_pthread_create, (void*)&HookedPthreadCreate, (void**)&g_real_pthread_create);
        __android_log_print(ANDROID_LOG_INFO, "BionicPthreadFix",
                            "Patched %s pthread_create GOT slot (%p)", info->dlpi_name, slots.got_pthread_create);
      }
      if (slots.got_pthread_setname_np) {
        PatchGotSlot(slots.got_pthread_setname_np, (void*)&HookedPthreadSetNameNp, (void**)&g_real_pthread_setname_np);
        __android_log_print(ANDROID_LOG_INFO, "BionicPthreadFix",
                            "Patched %s pthread_setname_np GOT slot (%p)", info->dlpi_name, slots.got_pthread_setname_np);
      }
      if (slots.got_resolve_indirect) {
        PatchGotSlot(slots.got_resolve_indirect, (void*)&HookedResolveIndirectFunction,
                     (void**)&g_real_resolve_indirect);
        if (g_real_resolve_indirect && !g_invalid_function_trap_ptr.load(std::memory_order_acquire)) {
          g_invalid_function_trap_ptr.store(g_real_resolve_indirect(0), std::memory_order_release);
        }
        __android_log_print(ANDROID_LOG_INFO, "BionicPthreadFix",
                            "Patched %s ResolveIndirectFunction GOT slot (%p, trap=%p)",
                            info->dlpi_name,
                            slots.got_resolve_indirect,
                            reinterpret_cast<void*>(g_invalid_function_trap_ptr.load(std::memory_order_relaxed)));
      }
    }
  }
  return 0;
}

__attribute__((constructor(101)))
static void InitBionicPthreadFix() {
  if (!g_real_pthread_create) g_real_pthread_create = (int(*)(pthread_t*, const pthread_attr_t*, void*(*)(void*), void*))dlsym(RTLD_DEFAULT, "pthread_create");
  if (!g_real_pthread_join) g_real_pthread_join = (int(*)(pthread_t, void**))dlsym(RTLD_DEFAULT, "pthread_join");
  if (!g_real_pthread_detach) g_real_pthread_detach = (int(*)(pthread_t))dlsym(RTLD_DEFAULT, "pthread_detach");
  if (!g_real_pthread_setname_np) g_real_pthread_setname_np = (int(*)(pthread_t, const char*))dlsym(RTLD_DEFAULT, "pthread_setname_np");

  dl_iterate_phdr(DlIteratePatchCallback, nullptr);
  ConfigurePerformanceThread();
  __android_log_print(ANDROID_LOG_INFO, "BionicPthreadFix", "Bionic pthread hooks initialized successfully and main thread configured for Big.LITTLE performance cores!");
}

// =============================================================================
// Persistent Disk-Backed VkPipelineCache Injection (Android Vulkan)
// =============================================================================
// ReXGlue passes VK_NULL_HANDLE to vkCreateGraphicsPipelines / vkCreateComputePipelines,
// so Qualcomm OEM libvulkan_adreno.so recompiles every SPIR-V shader to Adreno ISA from
// scratch on every launch and every new scene. Intercepting VulkanDevice::Functions
// injects a real disk-backed VkPipelineCache with corrupt-cache recovery and atomic
// persistence on pause and shutdown (.tmp + fsync + rename).

static constexpr size_t kVkCacheMaxBytes = 128u * 1024u * 1024u;

struct PersistentVkPipelineCacheState {
  std::mutex flush_mutex;
  VkDevice device = VK_NULL_HANDLE;
  VkPipelineCache cache = VK_NULL_HANDLE;
  PFN_vkCreatePipelineCache pfn_create_cache = nullptr;
  PFN_vkGetPipelineCacheData pfn_get_cache_data = nullptr;
  PFN_vkDestroyPipelineCache pfn_destroy_cache = nullptr;
  PFN_vkCreateGraphicsPipelines real_create_graphics = nullptr;
  PFN_vkCreateComputePipelines real_create_compute = nullptr;
  PFN_vkQueueSubmit real_queue_submit = nullptr;
  PFN_vkQueuePresentKHR real_queue_present = nullptr;
  PFN_vkAcquireNextImageKHR real_acquire_next_image = nullptr;
  std::filesystem::path cache_file_path;
  std::atomic<uint64_t> pipelines_created{0};
  std::atomic<uint64_t> last_flushed_pipelines{0};
  std::atomic<int64_t> last_compile_ns{0};
  std::atomic<int64_t> last_bg_flush_ns{0};
  std::atomic<bool> bg_flush_running{false};
  std::atomic<uint64_t> present_count{0};
  std::atomic<uint64_t> suboptimal_present_suppressed{0};
  std::atomic<uint64_t> suboptimal_acquire_suppressed{0};
  std::atomic<bool> active{false};
};

static PersistentVkPipelineCacheState g_vk_pipeline_cache;
static std::atomic<uint64_t> g_vk_presents{0}, g_native_presents{0}, g_native_present_failures{0};
static std::atomic<uint32_t> g_vk_errors{0};
static std::atomic<bool> g_present_tracking{false};

// Lightweight lock-free Vulkan & Guest-Sync Stage Profiler + Mid-Pass CopyBuffer Hoister
// / RenderPass Coalescer for Adreno TBDR (eliminates ~200+ artificial GMEM flush/load breaks
// per frame caused by tiny mid-pass SharedMemory::UploadRanges vkCmdCopyBuffer calls).
struct VkStageProfiler {
  PFN_vkCreateSwapchainKHR real_create_swapchain = nullptr;
  PFN_vkCreateCommandPool real_create_cmd_pool = nullptr;
  PFN_vkWaitForFences real_wait_for_fences = nullptr;
  PFN_vkBeginCommandBuffer real_begin_cb = nullptr;
  PFN_vkEndCommandBuffer real_end_cb = nullptr;
  PFN_vkCmdBeginRenderPass real_cmd_begin_rp = nullptr;
  PFN_vkCmdEndRenderPass real_cmd_end_rp = nullptr;
  PFN_vkCmdBindPipeline real_cmd_bind_pipe = nullptr;
  PFN_vkCmdBindDescriptorSets real_cmd_bind_dsets = nullptr;
  PFN_vkCmdBindIndexBuffer real_cmd_bind_idx = nullptr;
  PFN_vkCmdBindVertexBuffers real_cmd_bind_vtx = nullptr;
  PFN_vkCmdPushConstants real_cmd_push_const = nullptr;
  PFN_vkCmdSetViewport real_cmd_set_vp = nullptr;
  PFN_vkCmdSetScissor real_cmd_set_sc = nullptr;
  PFN_vkCmdSetBlendConstants real_cmd_set_blend = nullptr;
  PFN_vkCmdSetDepthBias real_cmd_set_dbias = nullptr;
  PFN_vkCmdSetStencilCompareMask real_cmd_set_st_cmp = nullptr;
  PFN_vkCmdSetStencilReference real_cmd_set_st_ref = nullptr;
  PFN_vkCmdSetStencilWriteMask real_cmd_set_st_wr = nullptr;
  PFN_vkCmdDraw real_cmd_draw = nullptr;
  PFN_vkCmdDrawIndexed real_cmd_draw_indexed = nullptr;
  PFN_vkCmdDispatch real_cmd_dispatch = nullptr;
  PFN_vkCmdCopyBuffer real_cmd_copy_buf = nullptr;
  PFN_vkCmdCopyBufferToImage real_cmd_copy_buf_to_img = nullptr;
  PFN_vkCmdCopyImageToBuffer real_cmd_copy_img_to_buf = nullptr;
  PFN_vkCmdClearAttachments real_cmd_clear_att = nullptr;
  PFN_vkCmdClearColorImage real_cmd_clear_img = nullptr;
  PFN_vkCmdBeginQuery real_cmd_begin_query = nullptr;
  PFN_vkCmdEndQuery real_cmd_end_query = nullptr;
  PFN_vkCmdResetQueryPool real_cmd_reset_qpool = nullptr;
  PFN_vkCmdCopyQueryPoolResults real_cmd_copy_qpool = nullptr;
  PFN_vkCmdPipelineBarrier real_cmd_barrier = nullptr;
  PFN_vkUpdateDescriptorSets real_update_dsets = nullptr;
  PFN_vkFlushMappedMemoryRanges real_flush_mapped = nullptr;
  PFN_vkAllocateMemory real_alloc_mem = nullptr;
  PFN_vkCreateImage real_create_image = nullptr;
  PFN_vkCreateFramebuffer real_create_fb = nullptr;
  PFN_vkCreateRenderPass real_create_rp = nullptr;
  PFN_vkDestroyRenderPass real_destroy_rp = nullptr;

  // Group A: GPU Commands submission & command-buffer timing (isolated cache line).
  alignas(64) std::atomic<uint64_t> submits{0};
  std::atomic<uint64_t> submit_cbs{0};
  std::atomic<uint64_t> submit_ns{0};
  std::atomic<uint64_t> submit_max_ns{0};
  std::atomic<uint64_t> cb_rec_max_ns{0};
  std::atomic<uint64_t> gpu_hw_ns{0};
  std::atomic<uint64_t> gpu_hw_max_ns{0};
  std::atomic<uint64_t> gpu_hw_cbs{0};

  // Group B: Presentation / fence waits (separate thread from GPU Commands).
  alignas(64) std::atomic<uint64_t> wait_calls{0};
  std::atomic<uint64_t> wait_ns{0};
  std::atomic<uint64_t> wait_max_ns{0};

  // Group C: SDLThread swapchain acquire & present counters (isolated cache line).
  alignas(64) std::atomic<uint64_t> acq_calls{0};
  std::atomic<uint64_t> acq_ns{0};
  std::atomic<uint64_t> acq_max_ns{0};
  std::atomic<uint64_t> pres_calls{0};
  std::atomic<uint64_t> pres_ns{0};
  std::atomic<uint64_t> pres_max_ns{0};

  // Group D: Pipeline compile stall counters (rarely written, avoids sharing hot lines).
  alignas(64) std::atomic<uint64_t> compile_calls{0};
  std::atomic<uint64_t> compile_ns{0};
  std::atomic<uint64_t> compile_max_ns{0};
  std::atomic<uint64_t> compile_stalls{0};

  // Group E: GPU Commands command recording & VkCmdBatcher telemetry (isolated cache line).
  alignas(64) std::atomic<uint64_t> raw_rp_count{0};
  std::atomic<uint64_t> rp_count{0};
  std::atomic<uint64_t> rp_merged{0};
  std::atomic<uint64_t> rp_merged_tex{0};
  std::atomic<uint64_t> rp_pixels{0};
  std::atomic<uint64_t> draws{0};
  std::atomic<uint64_t> verts{0};
  std::atomic<uint64_t> dispatches{0};
  std::atomic<uint64_t> workgroups{0};
  std::atomic<uint64_t> raw_copy_bufs{0};
  std::atomic<uint64_t> copy_bufs{0};
  std::atomic<uint64_t> copy_buf_bytes{0};
  std::atomic<uint64_t> copy_imgs{0};
  std::atomic<uint64_t> readbacks{0};
  std::atomic<uint64_t> clears{0};
  std::atomic<uint64_t> barriers{0};
  std::atomic<uint64_t> dsets{0};
  std::atomic<uint64_t> flushes{0};
  std::atomic<uint64_t> allocs{0};
  std::atomic<uint64_t> create_imgs{0};
  std::atomic<uint64_t> create_fbs{0};
  std::atomic<uint64_t> create_rps{0};

  // Coalescer break-reason & health counters.
  std::atomic<uint64_t> brk_fb{0};
  std::atomic<uint64_t> brk_clr{0};
  std::atomic<uint64_t> brk_img{0};
  std::atomic<uint64_t> brk_disp{0};
  std::atomic<uint64_t> brk_cimg{0};
  std::atomic<uint64_t> brk_ovlp{0};
  std::atomic<uint64_t> brk_wbar{0};
  std::atomic<uint64_t> brk_end{0};
  std::atomic<uint64_t> brk_unmeta{0};
  std::atomic<uint64_t> batcher_flushes{0};
  std::atomic<uint64_t> batcher_skipped{0};
  std::atomic<uint64_t> batcher_copies_hoisted{0};
  std::atomic<uint64_t> batcher_copies_merged{0};
  std::atomic<uint64_t> batcher_cb_dst_overflows{0};
};
static VkStageProfiler g_vk_prof;

static inline void ProfUpdateMax(std::atomic<uint64_t>& dst, uint64_t v) noexcept {
  uint64_t cur = dst.load(std::memory_order_relaxed);
  while (v > cur && !dst.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {}
}

// Non-blocking circular hardware GPU timestamp profiler (vkCmdWriteTimestamp).
// Measures actual Adreno GPU execution time per Xenos command buffer with zero stalls.
struct VkGpuTsProfiler {
  static constexpr uint32_t kSlots = 128;
  enum class SlotState : uint8_t { Free, Recording, Recorded, Submitted };
  struct Slot {
    SlotState state = SlotState::Free;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
  };

  std::mutex mutex;
  bool enabled = false;
  VkDevice device = VK_NULL_HANDLE;
  VkQueryPool pool = VK_NULL_HANDLE;
  double period_ns = 0.0;
  uint64_t valid_mask = UINT64_MAX;
  PFN_vkCmdWriteTimestamp pfn_write_ts = nullptr;
  PFN_vkGetQueryPoolResults pfn_get_results = nullptr;
  Slot slots[kSlots]{};
  uint32_t next_alloc = 0;

  void DrainCompletedLocked() noexcept {
    if (!enabled || !pfn_get_results || pool == VK_NULL_HANDLE) return;
    for (uint32_t i = 0; i < kSlots; ++i) {
      if (slots[i].state != SlotState::Submitted) continue;
      uint64_t res[4] = {};
      const VkResult r = pfn_get_results(
          device, pool, i * 2u, 2u, sizeof(res), res, sizeof(uint64_t) * 2u,
          VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
      if (r == VK_SUCCESS && res[1] != 0u && res[3] != 0u) {
        const uint64_t ticks = (res[2] - res[0]) & valid_mask;
        const uint64_t ns = static_cast<uint64_t>(static_cast<double>(ticks) * period_ns);
        if (ns > 0u && ns < 500000000ULL) {
          g_vk_prof.gpu_hw_ns.fetch_add(ns, std::memory_order_relaxed);
          ProfUpdateMax(g_vk_prof.gpu_hw_max_ns, ns);
          g_vk_prof.gpu_hw_cbs.fetch_add(1, std::memory_order_relaxed);
        }
        slots[i].state = SlotState::Free;
        slots[i].cmd = VK_NULL_HANDLE;
      } else if (r < 0) {
        slots[i].state = SlotState::Free;
        slots[i].cmd = VK_NULL_HANDLE;
      }
    }
  }

  int32_t BeginCmd(VkCommandBuffer cmd) noexcept {
    if (!enabled || !pfn_write_ts || !g_vk_prof.real_cmd_reset_qpool ||
        pool == VK_NULL_HANDLE || dantes::IsSdlUiThread()) {
      return -1;
    }
    int32_t chosen = -1;
    {
      std::lock_guard<std::mutex> lk(mutex);
      DrainCompletedLocked();
      for (uint32_t i = 0; i < kSlots; ++i) {
        if ((slots[i].state == SlotState::Recording || slots[i].state == SlotState::Recorded) &&
            slots[i].cmd == cmd) {
          slots[i].state = SlotState::Free;
          slots[i].cmd = VK_NULL_HANDLE;
        }
      }
      for (uint32_t n = 0; n < kSlots; ++n) {
        const uint32_t idx = (next_alloc + n) & (kSlots - 1u);
        if (slots[idx].state == SlotState::Free) {
          slots[idx].state = SlotState::Recording;
          slots[idx].cmd = cmd;
          next_alloc = (idx + 1u) & (kSlots - 1u);
          chosen = static_cast<int32_t>(idx);
          break;
        }
      }
    }
    if (chosen >= 0) {
      const uint32_t q0 = static_cast<uint32_t>(chosen) * 2u;
      g_vk_prof.real_cmd_reset_qpool(cmd, pool, q0, 2u);
      pfn_write_ts(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, pool, q0);
    }
    return chosen;
  }

  void EndCmd(VkCommandBuffer cmd, int32_t& slot) noexcept {
    if (slot < 0) return;
    const int32_t s = slot;
    slot = -1;
    if (!enabled || !pfn_write_ts || pool == VK_NULL_HANDLE) return;
    pfn_write_ts(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool, static_cast<uint32_t>(s) * 2u + 1u);
    std::lock_guard<std::mutex> lk(mutex);
    if (slots[s].state == SlotState::Recording && slots[s].cmd == cmd) {
      slots[s].state = SlotState::Recorded;
    }
  }

  void OnQueueSubmit(uint32_t submitCount, const VkSubmitInfo* pSubmits) noexcept {
    if (!enabled || !pSubmits) return;
    std::lock_guard<std::mutex> lk(mutex);
    for (uint32_t s = 0; s < submitCount; ++s) {
      for (uint32_t c = 0; c < pSubmits[s].commandBufferCount; ++c) {
        const VkCommandBuffer cb = pSubmits[s].pCommandBuffers[c];
        for (uint32_t i = 0; i < kSlots; ++i) {
          if (slots[i].state == SlotState::Recorded && slots[i].cmd == cb) {
            slots[i].state = SlotState::Submitted;
            break;
          }
        }
      }
    }
    DrainCompletedLocked();
  }
};
static VkGpuTsProfiler g_vk_ts;
static std::atomic<bool> g_vk_batcher_disabled{false};

// =============================================================================
// Vulkan Mid-Pass CopyBuffer Hoister & RenderPass Coalescer (Adreno TBDR Fix)
// =============================================================================
// ReXGlue's VulkanSharedMemory::UploadRanges calls SubmitBarriers(true) -> EndRenderPass()
// on every dirty-page draw upload (~11.5 KB each, ~228x/frame in combat), forcing Adreno
// TBDR (both Qualcomm System and Mesa Turnip) to store/reload 2.47 Mpx Color+Depth GMEM
// to/from LPDDR5 ~237 times/frame (~9 GB/frame wasted bandwidth).
//
// v1.0.29 Hardened CopyBuffer-only coalescer:
// - NEVER hoists compute dispatches, CopyBufferToImage, image layout barriers, or compute
//   bindings across RenderPasses (all compute/image/resolve ops flush immediately in exact
//   original Vulkan order to guarantee zero texture/resolve/layout hazards in Hell & cutscenes).
// - Tracks EVERY CopyBuffer dst range across the ENTIRE command buffer (cb_copy_dsts, including
//   copies issued while Idle before RP_1) to prevent hoisting a SharedMemory SSBO overwrite past
//   an earlier upload in the same command buffer. Intervals are merged so lookups stay small.
// - Emits narrowed buffer-only VkBufferMemoryBarrier dependencies (excluding COLOR_ATTACHMENT,
//   DEPTH_STENCIL, ALL_COMMANDS, and MEMORY_READ|WRITE) around hoisted CopyBuffers so Adreno
//   TBDR never flushes/invalidates unrelated GMEM color/depth tiles.
// - Can be bypassed completely via DANTES_DISABLE_VK_BATCHER=1 (Turnip Safe Compatibility Mode).

struct RpAttMeta {
  VkFormat format = VK_FORMAT_UNDEFINED;
  VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
  VkAttachmentLoadOp loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  VkAttachmentStoreOp storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  VkAttachmentLoadOp stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  VkAttachmentStoreOp stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  VkImageLayout initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VkImageLayout finalLayout = VK_IMAGE_LAYOUT_UNDEFINED;
};

struct RpMeta {
  bool valid = false;
  bool hasAnyClear = false;
  uint32_t subpassCount = 0;
  uint32_t attCount = 0;
  RpAttMeta atts[16]{};
};

static std::mutex g_rp_meta_mutex;
static std::unordered_map<VkRenderPass, RpMeta> g_rp_meta_map;
static std::atomic<uint64_t> g_rp_meta_epoch{1};

static bool LookupRpMeta(VkRenderPass rp, RpMeta& out) noexcept {
  if (rp == VK_NULL_HANDLE) return false;
  struct CacheEntry {
    VkRenderPass key = VK_NULL_HANDLE;
    RpMeta meta{};
  };
  static thread_local CacheEntry t_cache[16]{};
  static thread_local uint64_t t_epoch = 0;
  static thread_local uint32_t t_next = 0;
  const uint64_t cur_epoch = g_rp_meta_epoch.load(std::memory_order_acquire);
  if (t_epoch != cur_epoch) {
    for (auto& e : t_cache) e.key = VK_NULL_HANDLE;
    t_epoch = cur_epoch;
  }
  for (const auto& e : t_cache) {
    if (e.key == rp) {
      out = e.meta;
      return out.valid;
    }
  }
  RpMeta found{};
  {
    std::lock_guard<std::mutex> lk(g_rp_meta_mutex);
    auto it = g_rp_meta_map.find(rp);
    if (it != g_rp_meta_map.end()) found = it->second;
  }
  if (found.valid) {
    t_cache[t_next++ & 15u] = {rp, found};
    out = found;
    return true;
  }
  return false;
}

static bool CanMergeRenderPass(const RpMeta& a,
                               const RpMeta& b,
                               const VkRenderPassBeginInfo& bi_a,
                               const VkRenderPassBeginInfo& bi_b,
                               VkSubpassContents contents_a,
                               VkSubpassContents contents_b,
                               bool& out_is_clear_reject) noexcept {
  out_is_clear_reject = false;
  if (bi_a.framebuffer != bi_b.framebuffer ||
      bi_a.renderArea.offset.x != bi_b.renderArea.offset.x ||
      bi_a.renderArea.offset.y != bi_b.renderArea.offset.y ||
      bi_a.renderArea.extent.width != bi_b.renderArea.extent.width ||
      bi_a.renderArea.extent.height != bi_b.renderArea.extent.height ||
      contents_a != VK_SUBPASS_CONTENTS_INLINE ||
      contents_b != VK_SUBPASS_CONTENTS_INLINE ||
      bi_b.pNext != nullptr) {
    return false;
  }
  if (!a.valid || !b.valid || a.subpassCount != 1u || b.subpassCount != 1u ||
      a.attCount == 0u || a.attCount != b.attCount || a.attCount > 16u) {
    return false;
  }
  if (b.hasAnyClear) {
    out_is_clear_reject = true;
    return false;
  }
  for (uint32_t i = 0; i < a.attCount; ++i) {
    const auto& aa = a.atts[i];
    const auto& bb = b.atts[i];
    if (aa.format != bb.format || aa.samples != bb.samples) return false;
    if (aa.finalLayout != bb.initialLayout || aa.finalLayout != bb.finalLayout) return false;
    if (aa.storeOp != bb.storeOp || aa.stencilStoreOp != bb.stencilStoreOp) return false;
  }
  return true;
}

struct BufRange {
  VkBuffer buf;
  uint64_t lo;
  uint64_t hi;
};

static inline bool RangesOverlap(const std::vector<BufRange>& list,
                                 VkBuffer buf,
                                 uint64_t lo,
                                 uint64_t hi) noexcept {
  for (const auto& r : list) {
    if (r.buf == buf && lo < r.hi && r.lo < hi) return true;
  }
  return false;
}

static inline void AddMergedBufRange(std::vector<BufRange>& list,
                                     VkBuffer buf,
                                     uint64_t lo,
                                     uint64_t hi,
                                     size_t max_entries,
                                     bool* overflow_flag = nullptr) noexcept {
  if (hi <= lo) return;
  size_t i = 0;
  while (i < list.size()) {
    BufRange& r = list[i];
    if (r.buf == buf && r.lo <= hi && lo <= r.hi) {
      if (r.lo < lo) lo = r.lo;
      if (r.hi > hi) hi = r.hi;
      list[i] = list.back();
      list.pop_back();
      continue;
    }
    ++i;
  }
  if (max_entries != 0 && list.size() >= max_entries) {
    if (overflow_flag) *overflow_flag = true;
    return;
  }
  list.push_back({buf, lo, hi});
}

static inline void PushUniqueBuffer(std::vector<VkBuffer>& list, VkBuffer buf) noexcept {
  if (buf == VK_NULL_HANDLE) return;
  for (VkBuffer existing : list) {
    if (existing == buf) return;
  }
  list.push_back(buf);
}

struct MergedBarrier {
  bool valid = false;
  VkPipelineStageFlags srcStage = 0;
  VkPipelineStageFlags dstStage = 0;
  VkAccessFlags srcAccess = 0;
  VkAccessFlags dstAccess = 0;

  void add(VkPipelineStageFlags ss,
           VkPipelineStageFlags ds,
           VkAccessFlags sa,
           VkAccessFlags da) noexcept {
    valid = true;
    srcStage |= ss;
    dstStage |= ds;
    srcAccess |= sa;
    dstAccess |= da;
  }

  void clear() noexcept {
    valid = false;
    srcStage = dstStage = 0;
    srcAccess = dstAccess = 0;
  }
};

struct BatchedCopyRef {
  VkBuffer src = VK_NULL_HANDLE;
  VkBuffer dst = VK_NULL_HANDLE;
  uint32_t first_reg = 0;
  uint32_t reg_count = 0;
};

struct PreCopyBatch {
  MergedBarrier before;
  MergedBarrier after;
  std::vector<BatchedCopyRef> copies;
  std::vector<VkBufferCopy> regions;
};

enum class RecOpKind : uint8_t {
  BindPipeline,
  BindDescriptorSets,
  BindIndexBuffer,
  BindVertexBuffers,
  PushConstants,
  SetViewport,
  SetScissor,
  SetBlendConstants,
  SetDepthBias,
  SetStencilCompareMask,
  SetStencilReference,
  SetStencilWriteMask,
  Draw,
  DrawIndexed,
  ClearAttachments,
  BeginQuery,
  EndQuery,
  PipelineBarrier,
  CopyBuffer,
};

struct RecOp {
  RecOpKind kind;
  bool is_gfx_state = false;
  uint32_t u0 = 0, u1 = 0, u2 = 0, u3 = 0;
  int32_t i0 = 0;
  uint32_t off0 = 0, off1 = 0, off2 = 0;
  uint64_t h0 = 0, h1 = 0;
  float f0 = 0.0f, f1 = 0.0f, f2 = 0.0f, f3 = 0.0f;
};

struct VkCmdBatcher {
  enum class State : uint8_t { Idle, InRenderPass, AfterRenderPass };
  static constexpr uint32_t kMaxMergedPerRp = 512;
  static constexpr size_t kMaxArenaBytes = 8u * 1024u * 1024u;
  static constexpr size_t kMaxCbCopyDsts = 4096u;

  State state = State::Idle;
  VkCommandBuffer active_cmd = VK_NULL_HANDLE;
  int32_t ts_slot = -1;  // Command-buffer lifetime timestamp slot (NOT cleared by ResetState!)
  VkRenderPassBeginInfo rp_begin{};
  VkSubpassContents rp_contents = VK_SUBPASS_CONTENTS_INLINE;
  RpMeta rp_meta{};
  uint32_t rp_clear_off = 0;
  uint32_t rp_clear_cnt = 0;
  uint32_t merged_count = 0;

  // Currently bound index buffer (for exact WAR range tracking in DrawIndexed).
  VkBuffer cur_idx_buf = VK_NULL_HANDLE;
  VkDeviceSize cur_idx_offset = 0;
  uint32_t cur_idx_stride = 2;

  // Command-buffer-wide CopyBuffer dst tracking (cleared ONLY on vkBeginCommandBuffer!).
  // Prevents hoisting a later CopyBuffer past an earlier upload to the same SharedMemory slot.
  std::vector<BufRange> cb_copy_dsts;
  bool cb_copy_dsts_overflow = false;

  std::vector<uint8_t> arena;
  std::vector<RecOp> rp_ops;
  std::vector<RecOp> between_ops;

  std::vector<BufRange> rp_idx_reads;
  std::vector<VkBuffer> rp_vtx_bufs;
  std::vector<VkBuffer> between_gfx_vtx_bufs;

  PreCopyBatch pre_batch;
  std::vector<BufRange> pre_copy_dsts;
  std::vector<BufRange> pre_copy_srcs;
  std::vector<BufRange> between_copy_dsts;
  std::vector<BufRange> between_copy_srcs;
  std::vector<VkBufferCopy> flush_regions;
  std::vector<VkBuffer> flush_dst_bufs;
  std::vector<VkBufferMemoryBarrier> flush_buf_barriers;
  int64_t cb_rec_start_ns = 0;

  VkCmdBatcher() {
    cb_copy_dsts.reserve(256u);
    arena.reserve(256u * 1024u);
    rp_ops.reserve(1024u);
    between_ops.reserve(64u);
    rp_idx_reads.reserve(256u);
    rp_vtx_bufs.reserve(16u);
    between_gfx_vtx_bufs.reserve(16u);
    pre_batch.copies.reserve(32u);
    pre_batch.regions.reserve(128u);
    pre_copy_dsts.reserve(128u);
    pre_copy_srcs.reserve(128u);
    between_copy_dsts.reserve(32u);
    between_copy_srcs.reserve(32u);
    flush_regions.reserve(128u);
    flush_dst_bufs.reserve(8u);
    flush_buf_barriers.reserve(8u);
  }

  void RecordCbCopyDst(VkBuffer dst, uint32_t regionCount, const VkBufferCopy* pRegions) noexcept {
    if (cb_copy_dsts_overflow || !pRegions) return;
    for (uint32_t i = 0; i < regionCount; ++i) {
      const uint64_t sz = pRegions[i].size;
      const uint64_t dlo = pRegions[i].dstOffset;
      if (sz > 0 && dlo <= UINT64_MAX - sz) {
        AddMergedBufRange(cb_copy_dsts, dst, dlo, dlo + sz, kMaxCbCopyDsts,
                          &cb_copy_dsts_overflow);
        if (cb_copy_dsts_overflow) {
          g_vk_prof.batcher_cb_dst_overflows.fetch_add(1, std::memory_order_relaxed);
          return;
        }
      }
    }
  }

  uint32_t AllocArena(const void* data, size_t bytes) {
    if (bytes == 0 || !data) return 0;
    const size_t aligned = (arena.size() + 7u) & ~size_t(7u);
    arena.resize(aligned + bytes);
    std::memcpy(arena.data() + aligned, data, bytes);
    return static_cast<uint32_t>(aligned);
  }

  void ClearBetweenFlagsAndLists() noexcept {
    between_ops.clear();
    between_gfx_vtx_bufs.clear();
    between_copy_dsts.clear();
    between_copy_srcs.clear();
  }

  void ResetState() noexcept {
    state = State::Idle;
    active_cmd = VK_NULL_HANDLE;
    rp_clear_off = 0;
    rp_clear_cnt = 0;
    merged_count = 0;
    arena.clear();
    rp_ops.clear();
    ClearBetweenFlagsAndLists();
    rp_idx_reads.clear();
    rp_vtx_bufs.clear();
    pre_batch.before.clear();
    pre_batch.after.clear();
    pre_batch.copies.clear();
    pre_batch.regions.clear();
    pre_copy_dsts.clear();
    pre_copy_srcs.clear();
  }

  static void EmitMergedBarrier(VkCommandBuffer cmd, const MergedBarrier& b) noexcept {
    if (!b.valid) return;
    VkPipelineStageFlags srcStage = b.srcStage ? b.srcStage : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkPipelineStageFlags dstStage = b.dstStage ? b.dstStage : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    g_vk_prof.barriers.fetch_add(1, std::memory_order_relaxed);
    if (b.srcAccess || b.dstAccess) {
      VkMemoryBarrier mb{};
      mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
      mb.srcAccessMask = b.srcAccess;
      mb.dstAccessMask = b.dstAccess;
      g_vk_prof.real_cmd_barrier(cmd, srcStage, dstStage, 0, 1, &mb, 0, nullptr, 0, nullptr);
    } else {
      g_vk_prof.real_cmd_barrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 0, nullptr);
    }
  }

  void ReplayOp(VkCommandBuffer cmd, const RecOp& op) const noexcept {
    const uint8_t* base = arena.data();
    switch (op.kind) {
      case RecOpKind::BindPipeline:
        g_vk_prof.real_cmd_bind_pipe(cmd, static_cast<VkPipelineBindPoint>(op.u0),
                                     reinterpret_cast<VkPipeline>(op.h0));
        break;
      case RecOpKind::BindDescriptorSets:
        g_vk_prof.real_cmd_bind_dsets(
            cmd, static_cast<VkPipelineBindPoint>(op.u0),
            reinterpret_cast<VkPipelineLayout>(op.h0), op.u1, op.u2,
            op.u2 ? reinterpret_cast<const VkDescriptorSet*>(base + op.off0) : nullptr, op.u3,
            op.u3 ? reinterpret_cast<const uint32_t*>(base + op.off1) : nullptr);
        break;
      case RecOpKind::BindIndexBuffer:
        g_vk_prof.real_cmd_bind_idx(cmd, reinterpret_cast<VkBuffer>(op.h0),
                                    static_cast<VkDeviceSize>(op.h1),
                                    static_cast<VkIndexType>(op.u0));
        break;
      case RecOpKind::BindVertexBuffers:
        g_vk_prof.real_cmd_bind_vtx(
            cmd, op.u0, op.u1,
            op.u1 ? reinterpret_cast<const VkBuffer*>(base + op.off0) : nullptr,
            op.u1 ? reinterpret_cast<const VkDeviceSize*>(base + op.off1) : nullptr);
        break;
      case RecOpKind::PushConstants:
        g_vk_prof.real_cmd_push_const(cmd, reinterpret_cast<VkPipelineLayout>(op.h0),
                                      static_cast<VkShaderStageFlags>(op.u0), op.u1, op.u2,
                                      op.u2 ? (base + op.off0) : nullptr);
        break;
      case RecOpKind::SetViewport:
        g_vk_prof.real_cmd_set_vp(
            cmd, op.u0, op.u1,
            op.u1 ? reinterpret_cast<const VkViewport*>(base + op.off0) : nullptr);
        break;
      case RecOpKind::SetScissor:
        g_vk_prof.real_cmd_set_sc(
            cmd, op.u0, op.u1,
            op.u1 ? reinterpret_cast<const VkRect2D*>(base + op.off0) : nullptr);
        break;
      case RecOpKind::SetBlendConstants: {
        const float bc[4] = {op.f0, op.f1, op.f2, op.f3};
        g_vk_prof.real_cmd_set_blend(cmd, bc);
        break;
      }
      case RecOpKind::SetDepthBias:
        g_vk_prof.real_cmd_set_dbias(cmd, op.f0, op.f1, op.f2);
        break;
      case RecOpKind::SetStencilCompareMask:
        g_vk_prof.real_cmd_set_st_cmp(cmd, static_cast<VkStencilFaceFlags>(op.u0), op.u1);
        break;
      case RecOpKind::SetStencilReference:
        g_vk_prof.real_cmd_set_st_ref(cmd, static_cast<VkStencilFaceFlags>(op.u0), op.u1);
        break;
      case RecOpKind::SetStencilWriteMask:
        g_vk_prof.real_cmd_set_st_wr(cmd, static_cast<VkStencilFaceFlags>(op.u0), op.u1);
        break;
      case RecOpKind::Draw:
        g_vk_prof.draws.fetch_add(1, std::memory_order_relaxed);
        g_vk_prof.verts.fetch_add(static_cast<uint64_t>(op.u0) * op.u1, std::memory_order_relaxed);
        g_vk_prof.real_cmd_draw(cmd, op.u0, op.u1, op.u2, op.u3);
        break;
      case RecOpKind::DrawIndexed:
        g_vk_prof.draws.fetch_add(1, std::memory_order_relaxed);
        g_vk_prof.verts.fetch_add(static_cast<uint64_t>(op.u0) * op.u1, std::memory_order_relaxed);
        g_vk_prof.real_cmd_draw_indexed(cmd, op.u0, op.u1, op.u2, op.i0, op.u3);
        break;
      case RecOpKind::ClearAttachments:
        g_vk_prof.clears.fetch_add(1, std::memory_order_relaxed);
        g_vk_prof.real_cmd_clear_att(
            cmd, op.u0,
            op.u0 ? reinterpret_cast<const VkClearAttachment*>(base + op.off0) : nullptr, op.u1,
            op.u1 ? reinterpret_cast<const VkClearRect*>(base + op.off1) : nullptr);
        break;
      case RecOpKind::BeginQuery:
        g_vk_prof.real_cmd_begin_query(cmd, reinterpret_cast<VkQueryPool>(op.h0), op.u0,
                                       static_cast<VkQueryControlFlags>(op.u1));
        break;
      case RecOpKind::EndQuery:
        g_vk_prof.real_cmd_end_query(cmd, reinterpret_cast<VkQueryPool>(op.h0), op.u0);
        break;
      case RecOpKind::PipelineBarrier: {
        const uint32_t mb_cnt = static_cast<uint32_t>(op.h0 & 0xFFFFFFFFu);
        const uint32_t bb_cnt = static_cast<uint32_t>(op.h0 >> 32);
        const uint32_t ib_cnt = static_cast<uint32_t>(op.h1 & 0xFFFFFFFFu);
        g_vk_prof.barriers.fetch_add(1, std::memory_order_relaxed);
        g_vk_prof.real_cmd_barrier(
            cmd, static_cast<VkPipelineStageFlags>(op.u0), static_cast<VkPipelineStageFlags>(op.u1),
            static_cast<VkDependencyFlags>(op.u2), mb_cnt,
            mb_cnt ? reinterpret_cast<const VkMemoryBarrier*>(base + op.off0) : nullptr, bb_cnt,
            bb_cnt ? reinterpret_cast<const VkBufferMemoryBarrier*>(base + op.off1) : nullptr,
            ib_cnt,
            ib_cnt ? reinterpret_cast<const VkImageMemoryBarrier*>(base + op.off2) : nullptr);
        break;
      }
      case RecOpKind::CopyBuffer: {
        const auto* regs = reinterpret_cast<const VkBufferCopy*>(base + op.off0);
        uint64_t bytes = 0;
        for (uint32_t i = 0; i < op.u0; ++i) bytes += regs[i].size;
        g_vk_prof.copy_bufs.fetch_add(1, std::memory_order_relaxed);
        g_vk_prof.copy_buf_bytes.fetch_add(bytes, std::memory_order_relaxed);
        g_vk_prof.real_cmd_copy_buf(cmd, reinterpret_cast<VkBuffer>(op.h0),
                                    reinterpret_cast<VkBuffer>(op.h1), op.u0, regs);
        break;
      }
    }
  }

  void CommitBetweenIntoMerged() {
    const uint8_t* base = arena.data();
    for (const auto& op : between_ops) {
      if (op.is_gfx_state) {
        rp_ops.push_back(op);
      } else if (op.kind == RecOpKind::CopyBuffer) {
        VkBuffer src = reinterpret_cast<VkBuffer>(op.h0);
        VkBuffer dst = reinterpret_cast<VkBuffer>(op.h1);
        const auto* regs = reinterpret_cast<const VkBufferCopy*>(base + op.off0);
        const uint32_t first_reg = static_cast<uint32_t>(pre_batch.regions.size());
        pre_batch.regions.insert(pre_batch.regions.end(), regs, regs + op.u0);
        if (!pre_batch.copies.empty() && pre_batch.copies.back().src == src &&
            pre_batch.copies.back().dst == dst) {
          pre_batch.copies.back().reg_count += op.u0;
        } else {
          pre_batch.copies.push_back({src, dst, first_reg, op.u0});
        }
        g_vk_prof.batcher_copies_hoisted.fetch_add(1, std::memory_order_relaxed);
      } else if (op.kind == RecOpKind::PipelineBarrier) {
        const uint32_t mb_cnt = static_cast<uint32_t>(op.h0 & 0xFFFFFFFFu);
        const uint32_t bb_cnt = static_cast<uint32_t>(op.h0 >> 32);
        VkAccessFlags sa = 0, da = 0;
        if (mb_cnt) {
          const auto* mbs = reinterpret_cast<const VkMemoryBarrier*>(base + op.off0);
          for (uint32_t i = 0; i < mb_cnt; ++i) {
            sa |= mbs[i].srcAccessMask;
            da |= mbs[i].dstAccessMask;
          }
        }
        if (bb_cnt) {
          const auto* bbs = reinterpret_cast<const VkBufferMemoryBarrier*>(base + op.off1);
          for (uint32_t i = 0; i < bb_cnt; ++i) {
            sa |= bbs[i].srcAccessMask;
            da |= bbs[i].dstAccessMask;
          }
        }
        const VkPipelineStageFlags ss = static_cast<VkPipelineStageFlags>(op.u0);
        const VkPipelineStageFlags ds = static_cast<VkPipelineStageFlags>(op.u1);
        bool classified = false;
        if ((ds & VK_PIPELINE_STAGE_TRANSFER_BIT) ||
            (da & (VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT))) {
          pre_batch.before.add(ss, ds, sa, da);
          classified = true;
        }
        if ((ss & VK_PIPELINE_STAGE_TRANSFER_BIT) ||
            (sa & (VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT))) {
          pre_batch.after.add(ss, ds, sa, da);
          classified = true;
        }
        if (!classified) {
          pre_batch.after.add(ss, ds, sa, da);
        }
      }
    }

    for (VkBuffer vb : between_gfx_vtx_bufs) {
      PushUniqueBuffer(rp_vtx_bufs, vb);
    }
    for (const auto& r : between_copy_dsts) {
      AddMergedBufRange(pre_copy_dsts, r.buf, r.lo, r.hi, 0);
      if (!cb_copy_dsts_overflow) {
        AddMergedBufRange(cb_copy_dsts, r.buf, r.lo, r.hi, kMaxCbCopyDsts,
                          &cb_copy_dsts_overflow);
        if (cb_copy_dsts_overflow) {
          g_vk_prof.batcher_cb_dst_overflows.fetch_add(1, std::memory_order_relaxed);
        }
      }
    }
    for (const auto& r : between_copy_srcs) {
      AddMergedBufRange(pre_copy_srcs, r.buf, r.lo, r.hi, 0);
    }

    ClearBetweenFlagsAndLists();
    ++merged_count;
    g_vk_prof.rp_merged.fetch_add(1, std::memory_order_relaxed);
    state = State::InRenderPass;
  }

  void Flush() noexcept {
    if (state == State::Idle) return;
    g_vk_prof.batcher_flushes.fetch_add(1, std::memory_order_relaxed);
    VkCommandBuffer cmd = active_cmd;
    // 1. Emit hoisted pre-renderpass CopyBuffer batch with narrowed buffer-only pipeline
    //    barriers (NO ALL_COMMANDS_BIT and NO MEMORY_READ|WRITE) so Adreno TBDR never
    //    flushes/invalidates unrelated GMEM color/depth tiles.
    if (!pre_batch.copies.empty()) {
      const VkPipelineStageFlags buf_stages =
          VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_INPUT_BIT |
          VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
          VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT |
          g_vk_extra_shader_stages.load(std::memory_order_relaxed);

      if (pre_batch.copies.size() > 1u) {
        std::stable_sort(pre_batch.copies.begin(), pre_batch.copies.end(),
                         [](const BatchedCopyRef& a, const BatchedCopyRef& b) {
                           return a.src < b.src || (a.src == b.src && a.dst < b.dst);
                         });
      }

      flush_dst_bufs.clear();
      flush_buf_barriers.clear();
      for (const auto& bc : pre_batch.copies) {
        const VkBufferCopy* regs = pre_batch.regions.data() + bc.first_reg;
        VkDeviceSize lo = UINT64_MAX;
        VkDeviceSize hi = 0;
        for (uint32_t r = 0; r < bc.reg_count; ++r) {
          if (regs[r].size == 0) continue;
          const VkDeviceSize rlo = regs[r].dstOffset;
          const VkDeviceSize rhi = rlo + regs[r].size;
          if (rlo < lo) lo = rlo;
          if (rhi > hi) hi = rhi;
        }
        if (lo >= hi) continue;
        size_t idx = 0;
        for (; idx < flush_dst_bufs.size(); ++idx) {
          if (flush_dst_bufs[idx] == bc.dst) break;
        }
        if (idx == flush_dst_bufs.size()) {
          flush_dst_bufs.push_back(bc.dst);
          VkBufferMemoryBarrier bb{};
          bb.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
          bb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
          bb.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
          bb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
          bb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
          bb.buffer = bc.dst;
          bb.offset = lo;
          bb.size = hi - lo;
          flush_buf_barriers.push_back(bb);
        } else {
          auto& bb = flush_buf_barriers[idx];
          const VkDeviceSize cur_hi = bb.offset + bb.size;
          if (lo < bb.offset) bb.offset = lo;
          bb.size = (hi > cur_hi ? hi : cur_hi) - bb.offset;
        }
      }
      VkMemoryBarrier pre_mb{};
      uint32_t pre_mb_cnt = 0;
      if (pre_batch.before.valid && (pre_batch.before.srcAccess || pre_batch.before.dstAccess)) {
        pre_mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        pre_mb.srcAccessMask = pre_batch.before.srcAccess;
        pre_mb.dstAccessMask = pre_batch.before.dstAccess;
        pre_mb_cnt = 1u;
      }
      g_vk_prof.barriers.fetch_add(1, std::memory_order_relaxed);
      g_vk_prof.real_cmd_barrier(
          cmd,
          pre_batch.before.srcStage | buf_stages,
          pre_batch.before.dstStage | VK_PIPELINE_STAGE_TRANSFER_BIT,
          0, pre_mb_cnt, pre_mb_cnt ? &pre_mb : nullptr,
          static_cast<uint32_t>(flush_buf_barriers.size()), flush_buf_barriers.data(),
          0, nullptr);

      // Coalesce same-(src, dst) groups and contiguous VkBufferCopy regions (zero heap allocs).
      uint64_t merged_extra = 0;
      uint64_t emitted_copies = 0;
      uint64_t copied_bytes = 0;
      for (size_t i = 0; i < pre_batch.copies.size();) {
        const VkBuffer src = pre_batch.copies[i].src;
        const VkBuffer dst = pre_batch.copies[i].dst;
        flush_regions.clear();
        size_t j = i;
        while (j < pre_batch.copies.size() &&
               pre_batch.copies[j].src == src &&
               pre_batch.copies[j].dst == dst) {
          const auto& ref = pre_batch.copies[j++];
          const VkBufferCopy* regs = pre_batch.regions.data() + ref.first_reg;
          for (uint32_t r = 0; r < ref.reg_count; ++r) {
            copied_bytes += regs[r].size;
            if (!flush_regions.empty() &&
                flush_regions.back().srcOffset + flush_regions.back().size == regs[r].srcOffset &&
                flush_regions.back().dstOffset + flush_regions.back().size == regs[r].dstOffset) {
              flush_regions.back().size += regs[r].size;
              ++merged_extra;
            } else {
              flush_regions.push_back(regs[r]);
            }
          }
        }
        if (j - i > 1u) {
          merged_extra += static_cast<uint64_t>(j - i - 1u);
        }
        g_vk_prof.real_cmd_copy_buf(cmd, src, dst,
                                    static_cast<uint32_t>(flush_regions.size()),
                                    flush_regions.data());
        ++emitted_copies;
        i = j;
      }
      g_vk_prof.copy_bufs.fetch_add(emitted_copies, std::memory_order_relaxed);
      g_vk_prof.copy_buf_bytes.fetch_add(copied_bytes, std::memory_order_relaxed);
      if (merged_extra > 0) {
        g_vk_prof.batcher_copies_merged.fetch_add(merged_extra, std::memory_order_relaxed);
      }

      // Narrowed post-copy visibility barrier (buffer-scoped, exact consumer accesses only).
      constexpr VkAccessFlags kBufConsumerAccess =
          VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_INDEX_READ_BIT |
          VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT |
          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
          VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
      for (auto& bb : flush_buf_barriers) {
        bb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        bb.dstAccessMask = kBufConsumerAccess;
      }
      VkMemoryBarrier post_mb{};
      uint32_t post_mb_cnt = 0;
      if (pre_batch.after.valid && (pre_batch.after.srcAccess || pre_batch.after.dstAccess)) {
        post_mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        post_mb.srcAccessMask = pre_batch.after.srcAccess;
        post_mb.dstAccessMask = pre_batch.after.dstAccess;
        post_mb_cnt = 1u;
      }
      g_vk_prof.barriers.fetch_add(1, std::memory_order_relaxed);
      g_vk_prof.real_cmd_barrier(
          cmd,
          pre_batch.after.srcStage | VK_PIPELINE_STAGE_TRANSFER_BIT,
          pre_batch.after.dstStage | buf_stages,
          0, post_mb_cnt, post_mb_cnt ? &post_mb : nullptr,
          static_cast<uint32_t>(flush_buf_barriers.size()), flush_buf_barriers.data(),
          0, nullptr);
    } else if (pre_batch.before.valid || pre_batch.after.valid) {
      MergedBarrier combined = pre_batch.before;
      if (pre_batch.after.valid) {
        combined.add(pre_batch.after.srcStage, pre_batch.after.dstStage,
                     pre_batch.after.srcAccess, pre_batch.after.dstAccess);
      }
      EmitMergedBarrier(cmd, combined);
    }

    // 2. Emit merged RenderPass once.
    VkRenderPassBeginInfo bi = rp_begin;
    bi.pClearValues =
        rp_clear_cnt ? reinterpret_cast<const VkClearValue*>(arena.data() + rp_clear_off) : nullptr;
    g_vk_prof.rp_count.fetch_add(1, std::memory_order_relaxed);
    const uint64_t px = static_cast<uint64_t>(bi.renderArea.extent.width) *
                        static_cast<uint64_t>(bi.renderArea.extent.height);
    g_vk_prof.rp_pixels.fetch_add(px, std::memory_order_relaxed);
    g_vk_prof.real_cmd_begin_rp(cmd, &bi, rp_contents);

    for (const auto& op : rp_ops) {
      ReplayOp(cmd, op);
    }

    if (state == State::AfterRenderPass) {
      g_vk_prof.real_cmd_end_rp(cmd);
      for (const auto& op : between_ops) {
        ReplayOp(cmd, op);
      }
      if (!cb_copy_dsts_overflow && !between_copy_dsts.empty()) {
        for (const auto& r : between_copy_dsts) {
          AddMergedBufRange(cb_copy_dsts, r.buf, r.lo, r.hi, kMaxCbCopyDsts,
                            &cb_copy_dsts_overflow);
          if (cb_copy_dsts_overflow) {
            g_vk_prof.batcher_cb_dst_overflows.fetch_add(1, std::memory_order_relaxed);
            break;
          }
        }
      }
    }
    ResetState();
  }

  void EnsureIdleOrSameCmd(VkCommandBuffer cmd) noexcept {
    if (state != State::Idle && active_cmd != cmd) {
      Flush();
    }
  }
};

static thread_local VkCmdBatcher t_vk_batcher;

// Android Vulkan surface lifecycle coordination (cleanly tear down VkSurfaceKHR/VkSwapchainKHR
// before Android releases ANativeWindow in onStop/surfaceDestroyed, and recreate cleanly on resume
// so returning from the Launcher/Settings never hits permanent VK_ERROR_SURFACE_LOST_KHR freeze).
static std::mutex g_surface_lifecycle_mutex;
static std::condition_variable g_surface_lifecycle_cv;
static rex::ui::Window* g_active_window = nullptr;
static rex::ui::Presenter* g_active_presenter = nullptr;
static std::atomic<pid_t> g_sdl_ui_tid{0};
static std::atomic<bool> g_surface_attached{false};
static std::atomic<bool> g_surface_detach_requested{false};
static std::atomic<bool> g_surface_reattach_requested{false};

class ScopedAndroidTrace {
 public:
  explicit ScopedAndroidTrace(const char* name) : enabled_(ATrace_isEnabled()) {
    if (enabled_) ATrace_beginSection(name);
  }
  ~ScopedAndroidTrace() {
    if (enabled_) ATrace_endSection();
  }

  ScopedAndroidTrace(const ScopedAndroidTrace&) = delete;
  ScopedAndroidTrace& operator=(const ScopedAndroidTrace&) = delete;

 private:
  const bool enabled_;
};

static void FlushPersistentVkPipelineCacheInternal() {
  if (!g_vk_pipeline_cache.active.load(std::memory_order_acquire)) {
    return;
  }

  std::lock_guard<std::mutex> lock(g_vk_pipeline_cache.flush_mutex);
  if (!g_vk_pipeline_cache.active.load(std::memory_order_relaxed) ||
      g_vk_pipeline_cache.device == VK_NULL_HANDLE ||
      g_vk_pipeline_cache.cache == VK_NULL_HANDLE ||
      !g_vk_pipeline_cache.pfn_get_cache_data ||
      g_vk_pipeline_cache.cache_file_path.empty()) {
    return;
  }

  const uint64_t current_pipelines =
      g_vk_pipeline_cache.pipelines_created.load(std::memory_order_acquire);
  const uint64_t last_flushed =
      g_vk_pipeline_cache.last_flushed_pipelines.load(std::memory_order_relaxed);
  if (current_pipelines <= last_flushed) {
    return;
  }
  ScopedAndroidTrace trace("Dantes Vulkan save pipeline cache");
  std::vector<uint8_t> blob;
  size_t actual_size = 0;
  VkResult res = VK_ERROR_UNKNOWN;
  for (int attempt = 0; attempt < 2; ++attempt) {
    size_t data_size = 0;
    res = g_vk_pipeline_cache.pfn_get_cache_data(
        g_vk_pipeline_cache.device, g_vk_pipeline_cache.cache, &data_size, nullptr);
    if (res != VK_SUCCESS || data_size == 0 || data_size > kVkCacheMaxBytes) {
      if (data_size > 0) {
        __android_log_print(ANDROID_LOG_WARN, "DantesVkCache",
                            "vkGetPipelineCacheData(size) skipped: res=%d size=%zu",
                            static_cast<int>(res), data_size);
      }
      return;
    }

    blob.resize(data_size);
    actual_size = data_size;
    res = g_vk_pipeline_cache.pfn_get_cache_data(
        g_vk_pipeline_cache.device, g_vk_pipeline_cache.cache, &actual_size, blob.data());
    if (res == VK_SUCCESS) {
      break;
    }
    if (res != VK_INCOMPLETE) {
      __android_log_print(ANDROID_LOG_WARN, "DantesVkCache",
                          "vkGetPipelineCacheData(data) failed: res=%d",
                          static_cast<int>(res));
      return;
    }
  }
  if (res != VK_SUCCESS || actual_size == 0 || actual_size > blob.size()) {
    __android_log_print(ANDROID_LOG_WARN, "DantesVkCache",
                        "vkGetPipelineCacheData incomplete after retry (res=%d, size=%zu); skipping write",
                        static_cast<int>(res), actual_size);
    return;
  }

  std::filesystem::path tmp_path = g_vk_pipeline_cache.cache_file_path;
  tmp_path += ".tmp";

  int fd = ::open(tmp_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) {
    __android_log_print(ANDROID_LOG_WARN, "DantesVkCache",
                        "Failed to open temp cache '%s': %s",
                        tmp_path.c_str(), strerror(errno));
    return;
  }

  size_t written = 0;
  bool write_ok = true;
  while (written < actual_size) {
    ssize_t n = ::write(fd, blob.data() + written, actual_size - written);
    if (n < 0) {
      if (errno == EINTR) continue;
      write_ok = false;
      break;
    }
    if (n == 0) {
      write_ok = false;
      break;
    }
    written += static_cast<size_t>(n);
  }
  if (write_ok) {
    (void)::fsync(fd);
  }
  ::close(fd);

  if (!write_ok) {
    ::unlink(tmp_path.c_str());
    __android_log_print(ANDROID_LOG_WARN, "DantesVkCache",
                        "Failed writing temp cache '%s': %s",
                        tmp_path.c_str(), strerror(errno));
    return;
  }

  if (::rename(tmp_path.c_str(), g_vk_pipeline_cache.cache_file_path.c_str()) != 0) {
    ::unlink(tmp_path.c_str());
    __android_log_print(ANDROID_LOG_WARN, "DantesVkCache",
                        "rename('%s' -> '%s') failed: %s",
                        tmp_path.c_str(), g_vk_pipeline_cache.cache_file_path.c_str(),
                        strerror(errno));
    return;
  }

  g_vk_pipeline_cache.last_flushed_pipelines.store(current_pipelines, std::memory_order_release);
  __android_log_print(ANDROID_LOG_INFO, "DantesVkCache",
                      "Flushed VkPipelineCache: %zu bytes, total_pipelines=%llu -> %s",
                      actual_size, static_cast<unsigned long long>(current_pipelines),
                      g_vk_pipeline_cache.cache_file_path.c_str());
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkCreateGraphicsPipelines(
    VkDevice device,
    VkPipelineCache pipelineCache,
    uint32_t createInfoCount,
    const VkGraphicsPipelineCreateInfo* pCreateInfos,
    const VkAllocationCallbacks* pAllocator,
    VkPipeline* pPipelines) {
  bool substituted = false;
  if (pipelineCache == VK_NULL_HANDLE &&
      g_vk_pipeline_cache.active.load(std::memory_order_acquire) &&
      device == g_vk_pipeline_cache.device &&
      g_vk_pipeline_cache.cache != VK_NULL_HANDLE) {
    pipelineCache = g_vk_pipeline_cache.cache;
    substituted = true;
  }

  ScopedAndroidTrace trace("Dantes Vulkan compile graphics");
  const int64_t t0 = ProfNowNs();
  VkResult res = g_vk_pipeline_cache.real_create_graphics(
      device, pipelineCache, createInfoCount, pCreateInfos, pAllocator, pPipelines);
  const int64_t now_ns = ProfNowNs();
  const int64_t dt = now_ns - t0;
  g_vk_prof.compile_calls.fetch_add(1, std::memory_order_relaxed);
  if (dt > 0) {
    g_vk_prof.compile_ns.fetch_add(static_cast<uint64_t>(dt), std::memory_order_relaxed);
    ProfUpdateMax(g_vk_prof.compile_max_ns, static_cast<uint64_t>(dt));
    if (dt >= 8000000LL) {
      g_vk_prof.compile_stalls.fetch_add(1, std::memory_order_relaxed);
    }
  }
  if (res == VK_SUCCESS && substituted && createInfoCount > 0) {
    g_vk_pipeline_cache.pipelines_created.fetch_add(createInfoCount, std::memory_order_relaxed);
    g_vk_pipeline_cache.last_compile_ns.store(now_ns, std::memory_order_relaxed);
  }
  return res;
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkCreateComputePipelines(
    VkDevice device,
    VkPipelineCache pipelineCache,
    uint32_t createInfoCount,
    const VkComputePipelineCreateInfo* pCreateInfos,
    const VkAllocationCallbacks* pAllocator,
    VkPipeline* pPipelines) {
  bool substituted = false;
  if (pipelineCache == VK_NULL_HANDLE &&
      g_vk_pipeline_cache.active.load(std::memory_order_acquire) &&
      device == g_vk_pipeline_cache.device &&
      g_vk_pipeline_cache.cache != VK_NULL_HANDLE) {
    pipelineCache = g_vk_pipeline_cache.cache;
    substituted = true;
  }

  ScopedAndroidTrace trace("Dantes Vulkan compile compute");
  const int64_t t0 = ProfNowNs();
  VkResult res = g_vk_pipeline_cache.real_create_compute(
      device, pipelineCache, createInfoCount, pCreateInfos, pAllocator, pPipelines);
  const int64_t now_ns = ProfNowNs();
  const int64_t dt = now_ns - t0;
  g_vk_prof.compile_calls.fetch_add(1, std::memory_order_relaxed);
  if (dt > 0) {
    g_vk_prof.compile_ns.fetch_add(static_cast<uint64_t>(dt), std::memory_order_relaxed);
    ProfUpdateMax(g_vk_prof.compile_max_ns, static_cast<uint64_t>(dt));
    if (dt >= 8000000LL) {
      g_vk_prof.compile_stalls.fetch_add(1, std::memory_order_relaxed);
    }
  }
  if (res == VK_SUCCESS && substituted && createInfoCount > 0) {
    g_vk_pipeline_cache.pipelines_created.fetch_add(createInfoCount, std::memory_order_relaxed);
    g_vk_pipeline_cache.last_compile_ns.store(now_ns, std::memory_order_relaxed);
  }
  return res;
}

static void MaybeScheduleBackgroundVkCacheFlush() noexcept {
  if (!g_vk_pipeline_cache.active.load(std::memory_order_acquire)) {
    return;
  }
  const uint64_t created =
      g_vk_pipeline_cache.pipelines_created.load(std::memory_order_relaxed);
  const uint64_t flushed =
      g_vk_pipeline_cache.last_flushed_pipelines.load(std::memory_order_relaxed);
  if (created < flushed + 24u) {
    return;
  }
  if (g_vk_pipeline_cache.bg_flush_running.load(std::memory_order_relaxed)) {
    return;
  }

  struct timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  const int64_t now_ns = static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
  // Require 5s of compile quiet and 90s between background saves so vkGetPipelineCacheData
  // never contends with active area shader bursts while preserving explored pipelines safely.
  const int64_t last_compile =
      g_vk_pipeline_cache.last_compile_ns.load(std::memory_order_relaxed);
  if (last_compile > 0 && (now_ns - last_compile) < 5000000000LL) {
    return;
  }
  const int64_t last_bg =
      g_vk_pipeline_cache.last_bg_flush_ns.load(std::memory_order_relaxed);
  if (last_bg > 0 && (now_ns - last_bg) < 90000000000LL) {
    return;
  }

  if (g_vk_pipeline_cache.bg_flush_running.exchange(true, std::memory_order_acq_rel)) {
    return;
  }
  g_vk_pipeline_cache.last_bg_flush_ns.store(now_ns, std::memory_order_relaxed);

  try {
    std::thread([]() {
      setpriority(PRIO_PROCESS, 0, 10);
      AllowWorkerCpus(gettid(), 4);
      FlushPersistentVkPipelineCacheInternal();
      g_vk_pipeline_cache.bg_flush_running.store(false, std::memory_order_release);
    }).detach();
  } catch (...) {
    g_vk_pipeline_cache.bg_flush_running.store(false, std::memory_order_release);
  }
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkCreateCommandPool(
    VkDevice device,
    const VkCommandPoolCreateInfo* pCreateInfo,
    const VkAllocationCallbacks* pAllocator,
    VkCommandPool* pCommandPool) {
  if (pCreateInfo && (pCreateInfo->flags & VK_COMMAND_POOL_CREATE_TRANSIENT_BIT) != 0) {
    // Adreno (both Qualcomm OEM and Mesa Turnip) frees and re-zeroes TRANSIENT command pool
    // memory on every reset (calloc + madvise per submission). Keeping pool memory eliminates
    // per-frame kernel mmap/madvise overhead.
    VkCommandPoolCreateInfo copy = *pCreateInfo;
    copy.flags &= ~VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    g_vk_cmdpool_transient_stripped.fetch_add(1, std::memory_order_relaxed);
    return g_vk_prof.real_create_cmd_pool(device, &copy, pAllocator, pCommandPool);
  }
  return g_vk_prof.real_create_cmd_pool(device, pCreateInfo, pAllocator, pCommandPool);
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkCreateSwapchainKHR(
    VkDevice device,
    const VkSwapchainCreateInfoKHR* pCreateInfo,
    const VkAllocationCallbacks* pAllocator,
    VkSwapchainKHR* pSwapchain) {
  VkResult res = g_vk_prof.real_create_swapchain(device, pCreateInfo, pAllocator, pSwapchain);
  if (pCreateInfo) {
    __android_log_print(ANDROID_LOG_INFO, "DantesVkProf",
                        "vkCreateSwapchainKHR res=%d mode=%d imgs=%u extent=%ux%u fmt=%d tf=0x%x",
                        static_cast<int>(res),
                        static_cast<int>(pCreateInfo->presentMode),
                        pCreateInfo->minImageCount,
                        pCreateInfo->imageExtent.width,
                        pCreateInfo->imageExtent.height,
                        static_cast<int>(pCreateInfo->imageFormat),
                        static_cast<unsigned>(pCreateInfo->preTransform));
  }
  return res;
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkWaitForFences(
    VkDevice device,
    uint32_t fenceCount,
    const VkFence* pFences,
    VkBool32 waitAll,
    uint64_t timeout) {
  if (timeout == 0) {
    return g_vk_prof.real_wait_for_fences(device, fenceCount, pFences, waitAll, 0);
  }
  const int64_t t0 = ProfNowNs();
  VkResult res = g_vk_prof.real_wait_for_fences(device, fenceCount, pFences, waitAll, timeout);
  const int64_t dt = ProfNowNs() - t0;
  if (dt > 0) {
    g_vk_prof.wait_calls.fetch_add(1, std::memory_order_relaxed);
    g_vk_prof.wait_ns.fetch_add(static_cast<uint64_t>(dt), std::memory_order_relaxed);
    ProfUpdateMax(g_vk_prof.wait_max_ns, static_cast<uint64_t>(dt));
  }
  return res;
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkBeginCommandBuffer(
    VkCommandBuffer cmd,
    const VkCommandBufferBeginInfo* pBeginInfo) {
  auto& b = t_vk_batcher;
  if (b.state != VkCmdBatcher::State::Idle) {
    if (b.active_cmd == cmd) {
      b.ResetState();
    } else {
      b.Flush();
    }
  }
  b.ts_slot = -1;
  b.cur_idx_buf = VK_NULL_HANDLE;
  b.cur_idx_offset = 0;
  b.cur_idx_stride = 2;
  b.cb_copy_dsts.clear();
  b.cb_copy_dsts_overflow = false;
  const bool is_primary = (!pBeginInfo || pBeginInfo->pInheritanceInfo == nullptr);
  b.cb_rec_start_ns = is_primary ? ProfNowNs() : 0;
  VkResult res = g_vk_prof.real_begin_cb(cmd, pBeginInfo);
  if (res == VK_SUCCESS && is_primary) {
    b.ts_slot = g_vk_ts.BeginCmd(cmd);
  }
  return res;
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkEndCommandBuffer(VkCommandBuffer cmd) {
  auto& b = t_vk_batcher;
  if (b.state != VkCmdBatcher::State::Idle && b.active_cmd == cmd) {
    if (b.state == VkCmdBatcher::State::AfterRenderPass) {
      g_vk_prof.brk_end.fetch_add(1, std::memory_order_relaxed);
    }
    b.Flush();
  }
  g_vk_ts.EndCmd(cmd, b.ts_slot);
  VkResult res = g_vk_prof.real_end_cb(cmd);
  if (b.cb_rec_start_ns > 0) {
    const int64_t dt = ProfNowNs() - b.cb_rec_start_ns;
    b.cb_rec_start_ns = 0;
    if (dt > 0) ProfUpdateMax(g_vk_prof.cb_rec_max_ns, static_cast<uint64_t>(dt));
  }
  return res;
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdBeginRenderPass(
    VkCommandBuffer cmd,
    const VkRenderPassBeginInfo* pRenderPassBegin,
    VkSubpassContents contents) {
  g_vk_prof.raw_rp_count.fetch_add(1, std::memory_order_relaxed);
  if (g_vk_batcher_disabled.load(std::memory_order_relaxed)) {
    g_vk_prof.batcher_skipped.fetch_add(1, std::memory_order_relaxed);
    g_vk_prof.rp_count.fetch_add(1, std::memory_order_relaxed);
    if (pRenderPassBegin) {
      const uint64_t px = static_cast<uint64_t>(pRenderPassBegin->renderArea.extent.width) *
                          static_cast<uint64_t>(pRenderPassBegin->renderArea.extent.height);
      g_vk_prof.rp_pixels.fetch_add(px, std::memory_order_relaxed);
    }
    g_vk_prof.real_cmd_begin_rp(cmd, pRenderPassBegin, contents);
    return;
  }
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);

  if (b.state == VkCmdBatcher::State::AfterRenderPass) {
    RpMeta meta_b{};
    bool is_clear_reject = false;
    if (pRenderPassBegin &&
        b.merged_count < VkCmdBatcher::kMaxMergedPerRp &&
        b.arena.size() < VkCmdBatcher::kMaxArenaBytes &&
        LookupRpMeta(pRenderPassBegin->renderPass, meta_b) &&
        CanMergeRenderPass(b.rp_meta, meta_b, b.rp_begin, *pRenderPassBegin,
                           b.rp_contents, contents, is_clear_reject)) {
      b.CommitBetweenIntoMerged();
      return;
    }
    if (is_clear_reject) {
      g_vk_prof.brk_clr.fetch_add(1, std::memory_order_relaxed);
    } else {
      g_vk_prof.brk_fb.fetch_add(1, std::memory_order_relaxed);
    }
    b.Flush();
  } else if (b.state == VkCmdBatcher::State::InRenderPass) {
    b.Flush();
  }

  RpMeta meta_a{};
  if (pRenderPassBegin &&
      pRenderPassBegin->pNext == nullptr &&
      contents == VK_SUBPASS_CONTENTS_INLINE &&
      LookupRpMeta(pRenderPassBegin->renderPass, meta_a) &&
      meta_a.subpassCount == 1u) {
    b.active_cmd = cmd;
    b.state = VkCmdBatcher::State::InRenderPass;
    b.rp_begin = *pRenderPassBegin;
    b.rp_contents = contents;
    b.rp_meta = meta_a;
    b.merged_count = 0;
    if (pRenderPassBegin->clearValueCount > 0 && pRenderPassBegin->pClearValues) {
      b.rp_clear_cnt = pRenderPassBegin->clearValueCount;
      b.rp_clear_off = b.AllocArena(
          pRenderPassBegin->pClearValues, sizeof(VkClearValue) * b.rp_clear_cnt);
    } else {
      b.rp_clear_cnt = 0;
      b.rp_clear_off = 0;
    }
    return;
  }

  g_vk_prof.brk_unmeta.fetch_add(1, std::memory_order_relaxed);
  g_vk_prof.rp_count.fetch_add(1, std::memory_order_relaxed);
  if (pRenderPassBegin) {
    const uint64_t px = static_cast<uint64_t>(pRenderPassBegin->renderArea.extent.width) *
                        static_cast<uint64_t>(pRenderPassBegin->renderArea.extent.height);
    g_vk_prof.rp_pixels.fetch_add(px, std::memory_order_relaxed);
  }
  g_vk_prof.real_cmd_begin_rp(cmd, pRenderPassBegin, contents);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdEndRenderPass(VkCommandBuffer cmd) {
  auto& b = t_vk_batcher;
  if (b.state == VkCmdBatcher::State::InRenderPass && b.active_cmd == cmd) {
    b.state = VkCmdBatcher::State::AfterRenderPass;
    return;
  }
  b.EnsureIdleOrSameCmd(cmd);
  g_vk_prof.real_cmd_end_rp(cmd);
}

static inline void RecordGfxStateOp(VkCmdBatcher& b, const RecOp& op) {
  if (b.state == VkCmdBatcher::State::InRenderPass) {
    b.rp_ops.push_back(op);
  } else {
    RecOp copy = op;
    copy.is_gfx_state = true;
    b.between_ops.push_back(copy);
  }
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdBindPipeline(
    VkCommandBuffer cmd,
    VkPipelineBindPoint pipelineBindPoint,
    VkPipeline pipeline) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state != VkCmdBatcher::State::Idle) {
    if (pipelineBindPoint != VK_PIPELINE_BIND_POINT_GRAPHICS) {
      if (b.state == VkCmdBatcher::State::AfterRenderPass) {
        g_vk_prof.brk_disp.fetch_add(1, std::memory_order_relaxed);
      }
      b.Flush();
      g_vk_prof.real_cmd_bind_pipe(cmd, pipelineBindPoint, pipeline);
      return;
    }
    RecOp op{};
    op.kind = RecOpKind::BindPipeline;
    op.u0 = static_cast<uint32_t>(pipelineBindPoint);
    op.h0 = reinterpret_cast<uint64_t>(pipeline);
    RecordGfxStateOp(b, op);
    return;
  }
  g_vk_prof.real_cmd_bind_pipe(cmd, pipelineBindPoint, pipeline);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdBindDescriptorSets(
    VkCommandBuffer cmd,
    VkPipelineBindPoint pipelineBindPoint,
    VkPipelineLayout layout,
    uint32_t firstSet,
    uint32_t descriptorSetCount,
    const VkDescriptorSet* pDescriptorSets,
    uint32_t dynamicOffsetCount,
    const uint32_t* pDynamicOffsets) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state != VkCmdBatcher::State::Idle) {
    if (pipelineBindPoint != VK_PIPELINE_BIND_POINT_GRAPHICS) {
      if (b.state == VkCmdBatcher::State::AfterRenderPass) {
        g_vk_prof.brk_disp.fetch_add(1, std::memory_order_relaxed);
      }
      b.Flush();
      g_vk_prof.real_cmd_bind_dsets(cmd, pipelineBindPoint, layout, firstSet, descriptorSetCount,
                                    pDescriptorSets, dynamicOffsetCount, pDynamicOffsets);
      return;
    }
    RecOp op{};
    op.kind = RecOpKind::BindDescriptorSets;
    op.u0 = static_cast<uint32_t>(pipelineBindPoint);
    op.h0 = reinterpret_cast<uint64_t>(layout);
    op.u1 = firstSet;
    op.u2 = descriptorSetCount;
    op.u3 = dynamicOffsetCount;
    if (descriptorSetCount && pDescriptorSets) {
      op.off0 = b.AllocArena(pDescriptorSets, sizeof(VkDescriptorSet) * descriptorSetCount);
    }
    if (dynamicOffsetCount && pDynamicOffsets) {
      op.off1 = b.AllocArena(pDynamicOffsets, sizeof(uint32_t) * dynamicOffsetCount);
    }
    RecordGfxStateOp(b, op);
    if (b.state == VkCmdBatcher::State::InRenderPass &&
        b.arena.size() >= VkCmdBatcher::kMaxArenaBytes) {
      g_vk_prof.brk_end.fetch_add(1, std::memory_order_relaxed);
      b.Flush();
    }
    return;
  }
  g_vk_prof.real_cmd_bind_dsets(cmd, pipelineBindPoint, layout, firstSet, descriptorSetCount,
                                pDescriptorSets, dynamicOffsetCount, pDynamicOffsets);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdBindIndexBuffer(
    VkCommandBuffer cmd,
    VkBuffer buffer,
    VkDeviceSize offset,
    VkIndexType indexType) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  b.cur_idx_buf = buffer;
  b.cur_idx_offset = offset;
  b.cur_idx_stride = (indexType == VK_INDEX_TYPE_UINT32) ? 4u : 2u;
  if (b.state != VkCmdBatcher::State::Idle) {
    RecOp op{};
    op.kind = RecOpKind::BindIndexBuffer;
    op.h0 = reinterpret_cast<uint64_t>(buffer);
    op.h1 = static_cast<uint64_t>(offset);
    op.u0 = static_cast<uint32_t>(indexType);
    RecordGfxStateOp(b, op);
    return;
  }
  g_vk_prof.real_cmd_bind_idx(cmd, buffer, offset, indexType);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdBindVertexBuffers(
    VkCommandBuffer cmd,
    uint32_t firstBinding,
    uint32_t bindingCount,
    const VkBuffer* pBuffers,
    const VkDeviceSize* pOffsets) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state != VkCmdBatcher::State::Idle) {
    if (bindingCount && pBuffers) {
      auto& vlist = (b.state == VkCmdBatcher::State::InRenderPass)
                        ? b.rp_vtx_bufs
                        : b.between_gfx_vtx_bufs;
      for (uint32_t i = 0; i < bindingCount; ++i) {
        PushUniqueBuffer(vlist, pBuffers[i]);
      }
    }
    RecOp op{};
    op.kind = RecOpKind::BindVertexBuffers;
    op.u0 = firstBinding;
    op.u1 = bindingCount;
    if (bindingCount && pBuffers) {
      op.off0 = b.AllocArena(pBuffers, sizeof(VkBuffer) * bindingCount);
    }
    if (bindingCount && pOffsets) {
      op.off1 = b.AllocArena(pOffsets, sizeof(VkDeviceSize) * bindingCount);
    }
    RecordGfxStateOp(b, op);
    return;
  }
  g_vk_prof.real_cmd_bind_vtx(cmd, firstBinding, bindingCount, pBuffers, pOffsets);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdPushConstants(
    VkCommandBuffer cmd,
    VkPipelineLayout layout,
    VkShaderStageFlags stageFlags,
    uint32_t offset,
    uint32_t size,
    const void* pValues) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state != VkCmdBatcher::State::Idle) {
    if ((stageFlags & VK_SHADER_STAGE_COMPUTE_BIT) != 0) {
      if (b.state == VkCmdBatcher::State::AfterRenderPass) {
        g_vk_prof.brk_disp.fetch_add(1, std::memory_order_relaxed);
      }
      b.Flush();
      g_vk_prof.real_cmd_push_const(cmd, layout, stageFlags, offset, size, pValues);
      return;
    }
    RecOp op{};
    op.kind = RecOpKind::PushConstants;
    op.h0 = reinterpret_cast<uint64_t>(layout);
    op.u0 = static_cast<uint32_t>(stageFlags);
    op.u1 = offset;
    op.u2 = size;
    if (size && pValues) {
      op.off0 = b.AllocArena(pValues, size);
    }
    RecordGfxStateOp(b, op);
    return;
  }
  g_vk_prof.real_cmd_push_const(cmd, layout, stageFlags, offset, size, pValues);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdSetViewport(
    VkCommandBuffer cmd,
    uint32_t firstViewport,
    uint32_t viewportCount,
    const VkViewport* pViewports) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state != VkCmdBatcher::State::Idle) {
    RecOp op{};
    op.kind = RecOpKind::SetViewport;
    op.u0 = firstViewport;
    op.u1 = viewportCount;
    if (viewportCount && pViewports) {
      op.off0 = b.AllocArena(pViewports, sizeof(VkViewport) * viewportCount);
    }
    RecordGfxStateOp(b, op);
    return;
  }
  g_vk_prof.real_cmd_set_vp(cmd, firstViewport, viewportCount, pViewports);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdSetScissor(
    VkCommandBuffer cmd,
    uint32_t firstScissor,
    uint32_t scissorCount,
    const VkRect2D* pScissors) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state != VkCmdBatcher::State::Idle) {
    RecOp op{};
    op.kind = RecOpKind::SetScissor;
    op.u0 = firstScissor;
    op.u1 = scissorCount;
    if (scissorCount && pScissors) {
      op.off0 = b.AllocArena(pScissors, sizeof(VkRect2D) * scissorCount);
    }
    RecordGfxStateOp(b, op);
    return;
  }
  g_vk_prof.real_cmd_set_sc(cmd, firstScissor, scissorCount, pScissors);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdSetBlendConstants(
    VkCommandBuffer cmd,
    const float blendConstants[4]) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state != VkCmdBatcher::State::Idle) {
    RecOp op{};
    op.kind = RecOpKind::SetBlendConstants;
    op.f0 = blendConstants[0];
    op.f1 = blendConstants[1];
    op.f2 = blendConstants[2];
    op.f3 = blendConstants[3];
    RecordGfxStateOp(b, op);
    return;
  }
  g_vk_prof.real_cmd_set_blend(cmd, blendConstants);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdSetDepthBias(
    VkCommandBuffer cmd,
    float depthBiasConstantFactor,
    float depthBiasClamp,
    float depthBiasSlopeFactor) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state != VkCmdBatcher::State::Idle) {
    RecOp op{};
    op.kind = RecOpKind::SetDepthBias;
    op.f0 = depthBiasConstantFactor;
    op.f1 = depthBiasClamp;
    op.f2 = depthBiasSlopeFactor;
    RecordGfxStateOp(b, op);
    return;
  }
  g_vk_prof.real_cmd_set_dbias(cmd, depthBiasConstantFactor, depthBiasClamp, depthBiasSlopeFactor);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdSetStencilCompareMask(
    VkCommandBuffer cmd,
    VkStencilFaceFlags faceMask,
    uint32_t compareMask) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state != VkCmdBatcher::State::Idle) {
    RecOp op{};
    op.kind = RecOpKind::SetStencilCompareMask;
    op.u0 = static_cast<uint32_t>(faceMask);
    op.u1 = compareMask;
    RecordGfxStateOp(b, op);
    return;
  }
  g_vk_prof.real_cmd_set_st_cmp(cmd, faceMask, compareMask);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdSetStencilReference(
    VkCommandBuffer cmd,
    VkStencilFaceFlags faceMask,
    uint32_t reference) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state != VkCmdBatcher::State::Idle) {
    RecOp op{};
    op.kind = RecOpKind::SetStencilReference;
    op.u0 = static_cast<uint32_t>(faceMask);
    op.u1 = reference;
    RecordGfxStateOp(b, op);
    return;
  }
  g_vk_prof.real_cmd_set_st_ref(cmd, faceMask, reference);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdSetStencilWriteMask(
    VkCommandBuffer cmd,
    VkStencilFaceFlags faceMask,
    uint32_t writeMask) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state != VkCmdBatcher::State::Idle) {
    RecOp op{};
    op.kind = RecOpKind::SetStencilWriteMask;
    op.u0 = static_cast<uint32_t>(faceMask);
    op.u1 = writeMask;
    RecordGfxStateOp(b, op);
    return;
  }
  g_vk_prof.real_cmd_set_st_wr(cmd, faceMask, writeMask);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdDraw(
    VkCommandBuffer cmd,
    uint32_t vertexCount,
    uint32_t instanceCount,
    uint32_t firstVertex,
    uint32_t firstInstance) {
  g_xenos_frame_draws.fetch_add(1, std::memory_order_relaxed);
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state == VkCmdBatcher::State::InRenderPass) {
    RecOp op{};
    op.kind = RecOpKind::Draw;
    op.u0 = vertexCount;
    op.u1 = instanceCount;
    op.u2 = firstVertex;
    op.u3 = firstInstance;
    b.rp_ops.push_back(op);
    return;
  }
  if (b.state != VkCmdBatcher::State::Idle) b.Flush();
  g_vk_prof.draws.fetch_add(1, std::memory_order_relaxed);
  g_vk_prof.verts.fetch_add(static_cast<uint64_t>(vertexCount) * instanceCount,
                            std::memory_order_relaxed);
  g_vk_prof.real_cmd_draw(cmd, vertexCount, instanceCount, firstVertex, firstInstance);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdDrawIndexed(
    VkCommandBuffer cmd,
    uint32_t indexCount,
    uint32_t instanceCount,
    uint32_t firstIndex,
    int32_t vertexOffset,
    uint32_t firstInstance) {
  g_xenos_frame_draws.fetch_add(1, std::memory_order_relaxed);
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state == VkCmdBatcher::State::InRenderPass) {
    if (b.cur_idx_buf != VK_NULL_HANDLE && indexCount > 0) {
      const uint64_t lo = static_cast<uint64_t>(b.cur_idx_offset) +
                          static_cast<uint64_t>(firstIndex) * b.cur_idx_stride;
      const uint64_t hi = lo + static_cast<uint64_t>(indexCount) * b.cur_idx_stride;
      AddMergedBufRange(b.rp_idx_reads, b.cur_idx_buf, lo, hi, 0);
    }
    RecOp op{};
    op.kind = RecOpKind::DrawIndexed;
    op.u0 = indexCount;
    op.u1 = instanceCount;
    op.u2 = firstIndex;
    op.i0 = vertexOffset;
    op.u3 = firstInstance;
    b.rp_ops.push_back(op);
    return;
  }
  if (b.state != VkCmdBatcher::State::Idle) b.Flush();
  g_vk_prof.draws.fetch_add(1, std::memory_order_relaxed);
  g_vk_prof.verts.fetch_add(static_cast<uint64_t>(indexCount) * instanceCount,
                            std::memory_order_relaxed);
  g_vk_prof.real_cmd_draw_indexed(cmd, indexCount, instanceCount, firstIndex, vertexOffset,
                                  firstInstance);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdDispatch(
    VkCommandBuffer cmd,
    uint32_t groupCountX,
    uint32_t groupCountY,
    uint32_t groupCountZ) {
  auto& b = t_vk_batcher;
  if (b.state != VkCmdBatcher::State::Idle) {
    if (b.state == VkCmdBatcher::State::AfterRenderPass) {
      g_vk_prof.brk_disp.fetch_add(1, std::memory_order_relaxed);
    }
    b.Flush();
  }
  g_vk_prof.dispatches.fetch_add(1, std::memory_order_relaxed);
  g_vk_prof.workgroups.fetch_add(
      static_cast<uint64_t>(groupCountX) * groupCountY * groupCountZ,
      std::memory_order_relaxed);
  g_vk_prof.real_cmd_dispatch(cmd, groupCountX, groupCountY, groupCountZ);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdCopyBuffer(
    VkCommandBuffer cmd,
    VkBuffer srcBuffer,
    VkBuffer dstBuffer,
    uint32_t regionCount,
    const VkBufferCopy* pRegions) {
  g_vk_prof.raw_copy_bufs.fetch_add(1, std::memory_order_relaxed);
  if (g_vk_batcher_disabled.load(std::memory_order_relaxed)) {
    g_vk_prof.batcher_skipped.fetch_add(1, std::memory_order_relaxed);
    g_vk_prof.copy_bufs.fetch_add(1, std::memory_order_relaxed);
    if (pRegions) {
      uint64_t bytes = 0;
      for (uint32_t i = 0; i < regionCount; ++i) bytes += pRegions[i].size;
      g_vk_prof.copy_buf_bytes.fetch_add(bytes, std::memory_order_relaxed);
    }
    g_vk_prof.real_cmd_copy_buf(cmd, srcBuffer, dstBuffer, regionCount, pRegions);
    return;
  }
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state == VkCmdBatcher::State::AfterRenderPass) {
    bool safe_to_hoist = (regionCount > 0 && pRegions != nullptr && srcBuffer != dstBuffer &&
                          !b.cb_copy_dsts_overflow &&
                          b.arena.size() < VkCmdBatcher::kMaxArenaBytes);
    if (safe_to_hoist) {
      for (VkBuffer vb : b.rp_vtx_bufs) {
        if (vb == dstBuffer) {
          safe_to_hoist = false;
          break;
        }
      }
    }
    if (safe_to_hoist) {
      for (uint32_t i = 0; i < regionCount; ++i) {
        const uint64_t sz = pRegions[i].size;
        const uint64_t dlo = pRegions[i].dstOffset;
        const uint64_t slo = pRegions[i].srcOffset;
        if (sz == 0 || dlo > UINT64_MAX - sz || slo > UINT64_MAX - sz) {
          safe_to_hoist = false;
          break;
        }
        const uint64_t dhi = dlo + sz;
        const uint64_t shi = slo + sz;
        // Reject if dst overlaps ANY earlier CopyBuffer dst anywhere in this command buffer
        // (prevents SSBO WAR overwrite of dynamic SharedMemory uploaded before RP_1 while Idle),
        // or overlaps any index read, pre/between copy dst/src, or src overlaps any prior dst.
        if (RangesOverlap(b.cb_copy_dsts, dstBuffer, dlo, dhi) ||
            RangesOverlap(b.cb_copy_dsts, srcBuffer, slo, shi) ||
            RangesOverlap(b.rp_idx_reads, dstBuffer, dlo, dhi) ||
            RangesOverlap(b.pre_copy_dsts, dstBuffer, dlo, dhi) ||
            RangesOverlap(b.pre_copy_srcs, dstBuffer, dlo, dhi) ||
            RangesOverlap(b.between_copy_dsts, dstBuffer, dlo, dhi) ||
            RangesOverlap(b.between_copy_srcs, dstBuffer, dlo, dhi) ||
            RangesOverlap(b.pre_copy_dsts, srcBuffer, slo, shi) ||
            RangesOverlap(b.between_copy_dsts, srcBuffer, slo, shi)) {
          safe_to_hoist = false;
          break;
        }
      }
    }
    if (safe_to_hoist) {
      for (uint32_t i = 0; i < regionCount; ++i) {
        const uint64_t sz = pRegions[i].size;
        b.between_copy_dsts.push_back({dstBuffer, pRegions[i].dstOffset, pRegions[i].dstOffset + sz});
        b.between_copy_srcs.push_back({srcBuffer, pRegions[i].srcOffset, pRegions[i].srcOffset + sz});
      }
      RecOp op{};
      op.kind = RecOpKind::CopyBuffer;
      op.h0 = reinterpret_cast<uint64_t>(srcBuffer);
      op.h1 = reinterpret_cast<uint64_t>(dstBuffer);
      op.u0 = regionCount;
      op.off0 = b.AllocArena(pRegions, sizeof(VkBufferCopy) * regionCount);
      b.between_ops.push_back(op);
      return;
    }
    g_vk_prof.brk_ovlp.fetch_add(1, std::memory_order_relaxed);
    g_vk_prof.batcher_skipped.fetch_add(1, std::memory_order_relaxed);
    b.Flush();
  } else if (b.state != VkCmdBatcher::State::Idle) {
    b.Flush();
  }

  b.RecordCbCopyDst(dstBuffer, regionCount, pRegions);
  g_vk_prof.copy_bufs.fetch_add(1, std::memory_order_relaxed);
  if (pRegions) {
    uint64_t bytes = 0;
    for (uint32_t i = 0; i < regionCount; ++i) bytes += pRegions[i].size;
    g_vk_prof.copy_buf_bytes.fetch_add(bytes, std::memory_order_relaxed);
  }
  g_vk_prof.real_cmd_copy_buf(cmd, srcBuffer, dstBuffer, regionCount, pRegions);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdCopyBufferToImage(
    VkCommandBuffer cmd,
    VkBuffer srcBuffer,
    VkImage dstImage,
    VkImageLayout dstImageLayout,
    uint32_t regionCount,
    const VkBufferImageCopy* pRegions) {
  auto& b = t_vk_batcher;
  if (b.state != VkCmdBatcher::State::Idle) {
    if (b.state == VkCmdBatcher::State::AfterRenderPass) {
      g_vk_prof.brk_cimg.fetch_add(1, std::memory_order_relaxed);
    }
    b.Flush();
  }
  g_vk_prof.copy_imgs.fetch_add(1, std::memory_order_relaxed);
  g_vk_prof.real_cmd_copy_buf_to_img(cmd, srcBuffer, dstImage, dstImageLayout, regionCount,
                                     pRegions);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdCopyImageToBuffer(
    VkCommandBuffer cmd,
    VkImage srcImage,
    VkImageLayout srcImageLayout,
    VkBuffer dstBuffer,
    uint32_t regionCount,
    const VkBufferImageCopy* pRegions) {
  auto& b = t_vk_batcher;
  if (b.state != VkCmdBatcher::State::Idle) {
    if (b.state == VkCmdBatcher::State::AfterRenderPass) {
      g_vk_prof.brk_cimg.fetch_add(1, std::memory_order_relaxed);
    }
    b.Flush();
  }
  g_vk_prof.readbacks.fetch_add(1, std::memory_order_relaxed);
  g_vk_prof.real_cmd_copy_img_to_buf(cmd, srcImage, srcImageLayout, dstBuffer, regionCount,
                                     pRegions);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdClearAttachments(
    VkCommandBuffer cmd,
    uint32_t attachmentCount,
    const VkClearAttachment* pAttachments,
    uint32_t rectCount,
    const VkClearRect* pRects) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state == VkCmdBatcher::State::InRenderPass) {
    RecOp op{};
    op.kind = RecOpKind::ClearAttachments;
    op.u0 = attachmentCount;
    op.u1 = rectCount;
    if (attachmentCount && pAttachments) {
      op.off0 = b.AllocArena(pAttachments, sizeof(VkClearAttachment) * attachmentCount);
    }
    if (rectCount && pRects) {
      op.off1 = b.AllocArena(pRects, sizeof(VkClearRect) * rectCount);
    }
    b.rp_ops.push_back(op);
    return;
  }
  if (b.state != VkCmdBatcher::State::Idle) b.Flush();
  g_vk_prof.clears.fetch_add(1, std::memory_order_relaxed);
  g_vk_prof.real_cmd_clear_att(cmd, attachmentCount, pAttachments, rectCount, pRects);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdClearColorImage(
    VkCommandBuffer cmd,
    VkImage image,
    VkImageLayout imageLayout,
    const VkClearColorValue* pColor,
    uint32_t rangeCount,
    const VkImageSubresourceRange* pRanges) {
  auto& b = t_vk_batcher;
  if (b.state != VkCmdBatcher::State::Idle) {
    if (b.state == VkCmdBatcher::State::AfterRenderPass) {
      g_vk_prof.brk_clr.fetch_add(1, std::memory_order_relaxed);
    }
    b.Flush();
  }
  g_vk_prof.clears.fetch_add(1, std::memory_order_relaxed);
  g_vk_prof.real_cmd_clear_img(cmd, image, imageLayout, pColor, rangeCount, pRanges);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdBeginQuery(
    VkCommandBuffer cmd,
    VkQueryPool queryPool,
    uint32_t query,
    VkQueryControlFlags flags) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state == VkCmdBatcher::State::InRenderPass) {
    RecOp op{};
    op.kind = RecOpKind::BeginQuery;
    op.h0 = reinterpret_cast<uint64_t>(queryPool);
    op.u0 = query;
    op.u1 = static_cast<uint32_t>(flags);
    b.rp_ops.push_back(op);
    return;
  }
  if (b.state != VkCmdBatcher::State::Idle) b.Flush();
  g_vk_prof.real_cmd_begin_query(cmd, queryPool, query, flags);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdEndQuery(
    VkCommandBuffer cmd,
    VkQueryPool queryPool,
    uint32_t query) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state == VkCmdBatcher::State::InRenderPass) {
    RecOp op{};
    op.kind = RecOpKind::EndQuery;
    op.h0 = reinterpret_cast<uint64_t>(queryPool);
    op.u0 = query;
    b.rp_ops.push_back(op);
    return;
  }
  if (b.state != VkCmdBatcher::State::Idle) b.Flush();
  g_vk_prof.real_cmd_end_query(cmd, queryPool, query);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdResetQueryPool(
    VkCommandBuffer cmd,
    VkQueryPool queryPool,
    uint32_t firstQuery,
    uint32_t queryCount) {
  auto& b = t_vk_batcher;
  if (b.state != VkCmdBatcher::State::Idle) b.Flush();
  g_vk_prof.real_cmd_reset_qpool(cmd, queryPool, firstQuery, queryCount);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdCopyQueryPoolResults(
    VkCommandBuffer cmd,
    VkQueryPool queryPool,
    uint32_t firstQuery,
    uint32_t queryCount,
    VkBuffer dstBuffer,
    VkDeviceSize dstOffset,
    VkDeviceSize stride,
    VkQueryResultFlags flags) {
  auto& b = t_vk_batcher;
  if (b.state != VkCmdBatcher::State::Idle) b.Flush();
  g_vk_prof.real_cmd_copy_qpool(cmd, queryPool, firstQuery, queryCount, dstBuffer, dstOffset,
                                stride, flags);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkCmdPipelineBarrier(
    VkCommandBuffer cmd,
    VkPipelineStageFlags srcStageMask,
    VkPipelineStageFlags dstStageMask,
    VkDependencyFlags dependencyFlags,
    uint32_t memoryBarrierCount,
    const VkMemoryBarrier* pMemoryBarriers,
    uint32_t bufferMemoryBarrierCount,
    const VkBufferMemoryBarrier* pBufferMemoryBarriers,
    uint32_t imageMemoryBarrierCount,
    const VkImageMemoryBarrier* pImageMemoryBarriers) {
  auto& b = t_vk_batcher;
  b.EnsureIdleOrSameCmd(cmd);
  if (b.state == VkCmdBatcher::State::InRenderPass) {
    RecOp op{};
    op.kind = RecOpKind::PipelineBarrier;
    op.u0 = static_cast<uint32_t>(srcStageMask);
    op.u1 = static_cast<uint32_t>(dstStageMask);
    op.u2 = static_cast<uint32_t>(dependencyFlags);
    op.h0 = static_cast<uint64_t>(memoryBarrierCount) |
            (static_cast<uint64_t>(bufferMemoryBarrierCount) << 32);
    op.h1 = static_cast<uint64_t>(imageMemoryBarrierCount);
    if (memoryBarrierCount && pMemoryBarriers) {
      op.off0 = b.AllocArena(pMemoryBarriers, sizeof(VkMemoryBarrier) * memoryBarrierCount);
    }
    if (bufferMemoryBarrierCount && pBufferMemoryBarriers) {
      op.off1 = b.AllocArena(pBufferMemoryBarriers,
                             sizeof(VkBufferMemoryBarrier) * bufferMemoryBarrierCount);
    }
    if (imageMemoryBarrierCount && pImageMemoryBarriers) {
      op.off2 = b.AllocArena(pImageMemoryBarriers,
                             sizeof(VkImageMemoryBarrier) * imageMemoryBarrierCount);
    }
    b.rp_ops.push_back(op);
    return;
  }

  if (b.state == VkCmdBatcher::State::AfterRenderPass) {
    constexpr VkAccessFlags kWriteMask =
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
        VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT | VK_ACCESS_MEMORY_WRITE_BIT;

    bool can_hoist = (dependencyFlags == 0 && imageMemoryBarrierCount == 0 &&
                      b.arena.size() < VkCmdBatcher::kMaxArenaBytes);
    if (can_hoist && memoryBarrierCount && pMemoryBarriers) {
      for (uint32_t i = 0; i < memoryBarrierCount; ++i) {
        if (pMemoryBarriers[i].pNext != nullptr ||
            (pMemoryBarriers[i].srcAccessMask & kWriteMask) != 0) {
          can_hoist = false;
          break;
        }
      }
    }
    if (can_hoist && bufferMemoryBarrierCount && pBufferMemoryBarriers) {
      for (uint32_t i = 0; i < bufferMemoryBarrierCount; ++i) {
        const auto& bb = pBufferMemoryBarriers[i];
        if (bb.pNext != nullptr ||
            bb.srcQueueFamilyIndex != bb.dstQueueFamilyIndex ||
            (bb.srcAccessMask & kWriteMask) != 0) {
          can_hoist = false;
          break;
        }
      }
    }
    if (can_hoist) {
      RecOp op{};
      op.kind = RecOpKind::PipelineBarrier;
      op.u0 = static_cast<uint32_t>(srcStageMask);
      op.u1 = static_cast<uint32_t>(dstStageMask);
      op.u2 = static_cast<uint32_t>(dependencyFlags);
      op.h0 = static_cast<uint64_t>(memoryBarrierCount) |
              (static_cast<uint64_t>(bufferMemoryBarrierCount) << 32);
      op.h1 = 0;
      if (memoryBarrierCount && pMemoryBarriers) {
        op.off0 = b.AllocArena(pMemoryBarriers, sizeof(VkMemoryBarrier) * memoryBarrierCount);
      }
      if (bufferMemoryBarrierCount && pBufferMemoryBarriers) {
        op.off1 = b.AllocArena(pBufferMemoryBarriers,
                               sizeof(VkBufferMemoryBarrier) * bufferMemoryBarrierCount);
      }
      b.between_ops.push_back(op);
      return;
    }
    if (imageMemoryBarrierCount > 0) {
      g_vk_prof.brk_img.fetch_add(1, std::memory_order_relaxed);
    } else {
      g_vk_prof.brk_wbar.fetch_add(1, std::memory_order_relaxed);
    }
    b.Flush();
  }

  g_vk_prof.barriers.fetch_add(1, std::memory_order_relaxed);
  g_vk_prof.real_cmd_barrier(cmd, srcStageMask, dstStageMask, dependencyFlags,
                             memoryBarrierCount, pMemoryBarriers, bufferMemoryBarrierCount,
                             pBufferMemoryBarriers, imageMemoryBarrierCount, pImageMemoryBarriers);
}

static VKAPI_ATTR void VKAPI_CALL HookedVkUpdateDescriptorSets(
    VkDevice device,
    uint32_t descriptorWriteCount,
    const VkWriteDescriptorSet* pDescriptorWrites,
    uint32_t descriptorCopyCount,
    const VkCopyDescriptorSet* pDescriptorCopies) {
  g_vk_prof.dsets.fetch_add(descriptorWriteCount + descriptorCopyCount, std::memory_order_relaxed);
  g_vk_prof.real_update_dsets(device, descriptorWriteCount, pDescriptorWrites,
                              descriptorCopyCount, pDescriptorCopies);
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkFlushMappedMemoryRanges(
    VkDevice device,
    uint32_t memoryRangeCount,
    const VkMappedMemoryRange* pMemoryRanges) {
  g_vk_prof.flushes.fetch_add(memoryRangeCount, std::memory_order_relaxed);
  return g_vk_prof.real_flush_mapped(device, memoryRangeCount, pMemoryRanges);
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkAllocateMemory(
    VkDevice device,
    const VkMemoryAllocateInfo* pAllocateInfo,
    const VkAllocationCallbacks* pAllocator,
    VkDeviceMemory* pMemory) {
  g_vk_prof.allocs.fetch_add(1, std::memory_order_relaxed);
  return g_vk_prof.real_alloc_mem(device, pAllocateInfo, pAllocator, pMemory);
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkCreateImage(
    VkDevice device,
    const VkImageCreateInfo* pCreateInfo,
    const VkAllocationCallbacks* pAllocator,
    VkImage* pImage) {
  g_vk_prof.create_imgs.fetch_add(1, std::memory_order_relaxed);
  return g_vk_prof.real_create_image(device, pCreateInfo, pAllocator, pImage);
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkCreateFramebuffer(
    VkDevice device,
    const VkFramebufferCreateInfo* pCreateInfo,
    const VkAllocationCallbacks* pAllocator,
    VkFramebuffer* pFramebuffer) {
  g_vk_prof.create_fbs.fetch_add(1, std::memory_order_relaxed);
  return g_vk_prof.real_create_fb(device, pCreateInfo, pAllocator, pFramebuffer);
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkCreateRenderPass(
    VkDevice device,
    const VkRenderPassCreateInfo* pCreateInfo,
    const VkAllocationCallbacks* pAllocator,
    VkRenderPass* pRenderPass) {
  g_vk_prof.create_rps.fetch_add(1, std::memory_order_relaxed);
  VkResult res = g_vk_prof.real_create_rp(device, pCreateInfo, pAllocator, pRenderPass);
  if (res == VK_SUCCESS && pCreateInfo && pRenderPass && *pRenderPass != VK_NULL_HANDLE) {
    RpMeta meta{};
    meta.subpassCount = pCreateInfo->subpassCount;
    meta.attCount = pCreateInfo->attachmentCount;
    if (meta.subpassCount == 1u && meta.attCount > 0u && meta.attCount <= 16u &&
        pCreateInfo->pAttachments != nullptr) {
      meta.valid = true;
      for (uint32_t i = 0; i < meta.attCount; ++i) {
        const auto& a = pCreateInfo->pAttachments[i];
        meta.atts[i] = {a.format, a.samples, a.loadOp, a.storeOp,
                        a.stencilLoadOp, a.stencilStoreOp, a.initialLayout, a.finalLayout};
        if (a.loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR ||
            a.stencilLoadOp == VK_ATTACHMENT_LOAD_OP_CLEAR) {
          meta.hasAnyClear = true;
        }
      }
    }
    std::lock_guard<std::mutex> lk(g_rp_meta_mutex);
    g_rp_meta_map[*pRenderPass] = meta;
    g_rp_meta_epoch.fetch_add(1, std::memory_order_release);
  }
  return res;
}

static VKAPI_ATTR void VKAPI_CALL HookedVkDestroyRenderPass(
    VkDevice device,
    VkRenderPass renderPass,
    const VkAllocationCallbacks* pAllocator) {
  if (renderPass != VK_NULL_HANDLE) {
    std::lock_guard<std::mutex> lk(g_rp_meta_mutex);
    g_rp_meta_map.erase(renderPass);
    g_rp_meta_epoch.fetch_add(1, std::memory_order_release);
  }
  g_vk_prof.real_destroy_rp(device, renderPass, pAllocator);
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkQueueSubmit(
    VkQueue queue,
    uint32_t submitCount,
    const VkSubmitInfo* pSubmits,
    VkFence fence) {
  const int64_t t0 = ProfNowNs();
  VkResult res = g_vk_pipeline_cache.real_queue_submit(queue, submitCount, pSubmits, fence);
  const int64_t now_ns = ProfNowNs();
  const int64_t dt = now_ns - t0;
  g_last_vk_submit_ns.store(now_ns, std::memory_order_relaxed);
  g_vk_prof.submits.fetch_add(1, std::memory_order_relaxed);
  if (pSubmits) {
    uint64_t cbs = 0;
    for (uint32_t i = 0; i < submitCount; ++i) cbs += pSubmits[i].commandBufferCount;
    g_vk_prof.submit_cbs.fetch_add(cbs, std::memory_order_relaxed);
  }
  if (dt > 0) {
    g_vk_prof.submit_ns.fetch_add(static_cast<uint64_t>(dt), std::memory_order_relaxed);
    ProfUpdateMax(g_vk_prof.submit_max_ns, static_cast<uint64_t>(dt));
  }
  if (res == VK_SUCCESS) {
    if (submitCount != 0) {
      t_gpu_spin.restart();
      g_vk_ts.OnQueueSubmit(submitCount, pSubmits);
    }
  }
  // Wake Presentation immediately when GPU Commands submits work / advances fences.
  NotifyGpuProgressFutex();
  return res;
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkQueuePresentKHR(
    VkQueue queue,
    const VkPresentInfoKHR* pPresentInfo) {
  ScopedAndroidTrace trace("Dantes Vulkan present");
  const int64_t t0 = ProfNowNs();
  VkResult res = VK_SUCCESS;
  if (g_vk_present_queue_2 != VK_NULL_HANDLE &&
      queue == g_vk_gfx_queue_0 &&
      g_vk_gfx_queue_0_mutex != nullptr) {
    // Decouple blocking Android BufferQueue presentation from queue[0]->mutex so
    // GPU Commands's vkQueueSubmit overlaps freely with vkQueuePresentKHR on queue[1].
    struct QueueMutexUnlockGuard {
      std::recursive_mutex* m;
      explicit QueueMutexUnlockGuard(std::recursive_mutex* mtx) noexcept : m(mtx) { m->unlock(); }
      ~QueueMutexUnlockGuard() noexcept { m->lock(); }
    } unlock_guard(g_vk_gfx_queue_0_mutex);
    {
      std::lock_guard<std::mutex> pres_lk(g_vk_present_queue_2_mutex);
      res = g_vk_pipeline_cache.real_queue_present(g_vk_present_queue_2, pPresentInfo);
    }
    if (res < 0 && res != VK_ERROR_OUT_OF_DATE_KHR && res != VK_ERROR_SURFACE_LOST_KHR) {
      // Driver rejected multi-queue present (e.g. older Android 13 OEM driver); fall back permanently to q0.
      __android_log_print(ANDROID_LOG_WARN, "DantesVkQueue",
                          "vkQueuePresentKHR on queue[1] returned %d; falling back to queue[0]",
                          static_cast<int>(res));
      g_vk_present_queue_2 = VK_NULL_HANDLE;
    } else {
      g_vk_present_queue_2_presents.fetch_add(1, std::memory_order_relaxed);
    }
  } else {
    res = g_vk_pipeline_cache.real_queue_present(queue, pPresentInfo);
    g_vk_present_queue_0_presents.fetch_add(1, std::memory_order_relaxed);
  }
  if (g_vk_present_queue_2 == VK_NULL_HANDLE &&
      res < 0 && res != VK_ERROR_OUT_OF_DATE_KHR && res != VK_ERROR_SURFACE_LOST_KHR &&
      g_vk_pipeline_cache.real_queue_present) {
    res = g_vk_pipeline_cache.real_queue_present(queue, pPresentInfo);
    g_vk_present_queue_0_presents.fetch_add(1, std::memory_order_relaxed);
  }
  const int64_t now_ns = ProfNowNs();
  const int64_t dt = now_ns - t0;
  g_last_vk_present_ns.store(now_ns, std::memory_order_relaxed);
  g_vk_prof.pres_calls.fetch_add(1, std::memory_order_relaxed);
  if (dt > 0) {
    g_vk_prof.pres_ns.fetch_add(static_cast<uint64_t>(dt), std::memory_order_relaxed);
    ProfUpdateMax(g_vk_prof.pres_max_ns, static_cast<uint64_t>(dt));
  }
  if (res == VK_SUCCESS || res == VK_SUBOPTIMAL_KHR) {
    g_vk_presents.fetch_add(1, std::memory_order_relaxed);
    if (!dantes::IsXenosHostRenderingDisabled()) {
      const uint32_t frame_draws = g_xenos_frame_draws.exchange(0, std::memory_order_relaxed);
      dantes::ReportHudSceneFrame(frame_draws, false, 0);
    }
    AdpfOnFramePresented();
    if ((g_vk_pipeline_cache.present_count.fetch_add(1, std::memory_order_relaxed) & 63u) == 0u) {
      MaybeScheduleBackgroundVkCacheFlush();
    }
  } else {
    g_vk_errors.fetch_add(1, std::memory_order_relaxed);
  }
  if (res == VK_SUBOPTIMAL_KHR) {
    // On Android landscape, ReXGlue hardcodes preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
    // while SurfaceFlinger's currentTransform is ROTATE_90/270. Qualcomm Adreno returns
    // VK_SUBOPTIMAL_KHR on EVERY frame, causing Presenter::PaintFromUIThread to tear down and
    // recreate the entire Vulkan swapchain every single frame (103% SDLThread CPU + GPU stalls).
    // SurfaceFlinger's hardware DPU rotates IDENTITY buffers natively; treat VK_SUBOPTIMAL_KHR
    // as VK_SUCCESS while passing real errors (VK_ERROR_OUT_OF_DATE_KHR, SURFACE_LOST) through.
    if (pPresentInfo && pPresentInfo->pResults) {
      for (uint32_t i = 0; i < pPresentInfo->swapchainCount; ++i) {
        if (pPresentInfo->pResults[i] == VK_SUBOPTIMAL_KHR) {
          pPresentInfo->pResults[i] = VK_SUCCESS;
        }
      }
    }
    const uint64_t n =
        g_vk_pipeline_cache.suboptimal_present_suppressed.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n == 1 || (n % 3000) == 0) {
      __android_log_print(ANDROID_LOG_INFO, "DantesVkSwap",
                          "Suppressed VK_SUBOPTIMAL_KHR on vkQueuePresentKHR (count=%llu)",
                          static_cast<unsigned long long>(n));
    }
    return VK_SUCCESS;
  }
  return res;
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkAcquireNextImageKHR(
    VkDevice device,
    VkSwapchainKHR swapchain,
    uint64_t timeout,
    VkSemaphore semaphore,
    VkFence fence,
    uint32_t* pImageIndex) {
  ScopedAndroidTrace trace("Dantes Vulkan acquire image");
  const int64_t t0 = ProfNowNs();
  VkResult res = g_vk_pipeline_cache.real_acquire_next_image(
      device, swapchain, timeout, semaphore, fence, pImageIndex);
  const int64_t dt = ProfNowNs() - t0;
  g_vk_prof.acq_calls.fetch_add(1, std::memory_order_relaxed);
  if (dt > 0) {
    g_vk_prof.acq_ns.fetch_add(static_cast<uint64_t>(dt), std::memory_order_relaxed);
    ProfUpdateMax(g_vk_prof.acq_max_ns, static_cast<uint64_t>(dt));
  }
  if (res < 0) g_vk_errors.fetch_add(1, std::memory_order_relaxed);
  if (res == VK_SUBOPTIMAL_KHR) {
    const uint64_t n =
        g_vk_pipeline_cache.suboptimal_acquire_suppressed.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n == 1 || (n % 3000) == 0) {
      __android_log_print(ANDROID_LOG_INFO, "DantesVkSwap",
                          "Suppressed VK_SUBOPTIMAL_KHR on vkAcquireNextImageKHR (count=%llu)",
                          static_cast<unsigned long long>(n));
    }
    return VK_SUCCESS;
  }
  return res;
}

static void InitPersistentVkPipelineCache(rex::ui::GraphicsProvider* provider,
                                          const std::filesystem::path& app_cache_root) {
  if (!provider) {
    __android_log_print(ANDROID_LOG_WARN, "DantesVkCache",
                        "InitPersistentVkPipelineCache skipped: null GraphicsProvider");
    return;
  }
  auto* vk_provider = static_cast<rex::ui::vulkan::VulkanProvider*>(provider);
  auto* vk_dev = vk_provider->vulkan_device();
  if (!vk_dev || vk_dev->device() == VK_NULL_HANDLE || !vk_dev->vulkan_instance()) {
    __android_log_print(ANDROID_LOG_WARN, "DantesVkCache",
                        "InitPersistentVkPipelineCache skipped: null VulkanDevice/VkDevice");
    return;
  }

  // Always install Android landscape VK_SUBOPTIMAL_KHR suppression hooks FIRST before any
  // pipeline cache early returns, so swapchain recreation storms are eliminated unconditionally.
  auto& mutable_fns = const_cast<rex::ui::vulkan::VulkanDevice::Functions&>(vk_dev->functions());
  {
    std::lock_guard<std::mutex> lock(g_vk_pipeline_cache.flush_mutex);
    if (mutable_fns.vkQueueSubmit &&
        mutable_fns.vkQueueSubmit != &HookedVkQueueSubmit) {
      g_vk_pipeline_cache.real_queue_submit = mutable_fns.vkQueueSubmit;
      mutable_fns.vkQueueSubmit = &HookedVkQueueSubmit;
    }
    if (mutable_fns.vkQueuePresentKHR &&
        mutable_fns.vkQueuePresentKHR != &HookedVkQueuePresentKHR) {
      g_vk_pipeline_cache.real_queue_present = mutable_fns.vkQueuePresentKHR;
      mutable_fns.vkQueuePresentKHR = &HookedVkQueuePresentKHR;
      g_present_tracking.store(true, std::memory_order_release);
    }
    if (mutable_fns.vkAcquireNextImageKHR &&
        mutable_fns.vkAcquireNextImageKHR != &HookedVkAcquireNextImageKHR) {
      g_vk_pipeline_cache.real_acquire_next_image = mutable_fns.vkAcquireNextImageKHR;
      mutable_fns.vkAcquireNextImageKHR = &HookedVkAcquireNextImageKHR;
    }
#define HOOK_VK_PROF(field, real_field, hook_fn)                  \
    if (mutable_fns.field && mutable_fns.field != &hook_fn) {     \
      g_vk_prof.real_field = mutable_fns.field;                   \
      mutable_fns.field = &hook_fn;                               \
    }
    HOOK_VK_PROF(vkCreateSwapchainKHR, real_create_swapchain, HookedVkCreateSwapchainKHR)
    HOOK_VK_PROF(vkCreateCommandPool, real_create_cmd_pool, HookedVkCreateCommandPool)
    HOOK_VK_PROF(vkWaitForFences, real_wait_for_fences, HookedVkWaitForFences)
    HOOK_VK_PROF(vkBeginCommandBuffer, real_begin_cb, HookedVkBeginCommandBuffer)
    HOOK_VK_PROF(vkEndCommandBuffer, real_end_cb, HookedVkEndCommandBuffer)
    HOOK_VK_PROF(vkCmdBeginRenderPass, real_cmd_begin_rp, HookedVkCmdBeginRenderPass)
    HOOK_VK_PROF(vkCmdEndRenderPass, real_cmd_end_rp, HookedVkCmdEndRenderPass)
    HOOK_VK_PROF(vkCmdBindPipeline, real_cmd_bind_pipe, HookedVkCmdBindPipeline)
    HOOK_VK_PROF(vkCmdBindDescriptorSets, real_cmd_bind_dsets, HookedVkCmdBindDescriptorSets)
    HOOK_VK_PROF(vkCmdBindIndexBuffer, real_cmd_bind_idx, HookedVkCmdBindIndexBuffer)
    HOOK_VK_PROF(vkCmdBindVertexBuffers, real_cmd_bind_vtx, HookedVkCmdBindVertexBuffers)
    HOOK_VK_PROF(vkCmdPushConstants, real_cmd_push_const, HookedVkCmdPushConstants)
    HOOK_VK_PROF(vkCmdSetViewport, real_cmd_set_vp, HookedVkCmdSetViewport)
    HOOK_VK_PROF(vkCmdSetScissor, real_cmd_set_sc, HookedVkCmdSetScissor)
    HOOK_VK_PROF(vkCmdSetBlendConstants, real_cmd_set_blend, HookedVkCmdSetBlendConstants)
    HOOK_VK_PROF(vkCmdSetDepthBias, real_cmd_set_dbias, HookedVkCmdSetDepthBias)
    HOOK_VK_PROF(vkCmdSetStencilCompareMask, real_cmd_set_st_cmp, HookedVkCmdSetStencilCompareMask)
    HOOK_VK_PROF(vkCmdSetStencilReference, real_cmd_set_st_ref, HookedVkCmdSetStencilReference)
    HOOK_VK_PROF(vkCmdSetStencilWriteMask, real_cmd_set_st_wr, HookedVkCmdSetStencilWriteMask)
    HOOK_VK_PROF(vkCmdDraw, real_cmd_draw, HookedVkCmdDraw)
    HOOK_VK_PROF(vkCmdDrawIndexed, real_cmd_draw_indexed, HookedVkCmdDrawIndexed)
    HOOK_VK_PROF(vkCmdDispatch, real_cmd_dispatch, HookedVkCmdDispatch)
    HOOK_VK_PROF(vkCmdCopyBuffer, real_cmd_copy_buf, HookedVkCmdCopyBuffer)
    HOOK_VK_PROF(vkCmdCopyBufferToImage, real_cmd_copy_buf_to_img, HookedVkCmdCopyBufferToImage)
    HOOK_VK_PROF(vkCmdCopyImageToBuffer, real_cmd_copy_img_to_buf, HookedVkCmdCopyImageToBuffer)
    HOOK_VK_PROF(vkCmdClearAttachments, real_cmd_clear_att, HookedVkCmdClearAttachments)
    HOOK_VK_PROF(vkCmdClearColorImage, real_cmd_clear_img, HookedVkCmdClearColorImage)
    HOOK_VK_PROF(vkCmdBeginQuery, real_cmd_begin_query, HookedVkCmdBeginQuery)
    HOOK_VK_PROF(vkCmdEndQuery, real_cmd_end_query, HookedVkCmdEndQuery)
    HOOK_VK_PROF(vkCmdResetQueryPool, real_cmd_reset_qpool, HookedVkCmdResetQueryPool)
    HOOK_VK_PROF(vkCmdCopyQueryPoolResults, real_cmd_copy_qpool, HookedVkCmdCopyQueryPoolResults)
    HOOK_VK_PROF(vkCmdPipelineBarrier, real_cmd_barrier, HookedVkCmdPipelineBarrier)
    HOOK_VK_PROF(vkUpdateDescriptorSets, real_update_dsets, HookedVkUpdateDescriptorSets)
    HOOK_VK_PROF(vkFlushMappedMemoryRanges, real_flush_mapped, HookedVkFlushMappedMemoryRanges)
    HOOK_VK_PROF(vkAllocateMemory, real_alloc_mem, HookedVkAllocateMemory)
    HOOK_VK_PROF(vkCreateImage, real_create_image, HookedVkCreateImage)
    HOOK_VK_PROF(vkCreateFramebuffer, real_create_fb, HookedVkCreateFramebuffer)
    HOOK_VK_PROF(vkCreateRenderPass, real_create_rp, HookedVkCreateRenderPass)
    HOOK_VK_PROF(vkDestroyRenderPass, real_destroy_rp, HookedVkDestroyRenderPass)
#undef HOOK_VK_PROF
  }
  {
    const char* disable_batcher_env = std::getenv("DANTES_DISABLE_VK_BATCHER");
    const bool batcher_off = (disable_batcher_env && disable_batcher_env[0] == '1');
    g_vk_batcher_disabled.store(batcher_off, std::memory_order_release);
    if (batcher_off) {
      __android_log_print(ANDROID_LOG_INFO, "DantesVkProf",
                          "VkCmdBatcher DISABLED (Safe Rendering Mode via DANTES_DISABLE_VK_BATCHER=1)");
    }
  }
  {
    const auto& dev_props = vk_dev->properties();
    VkPipelineStageFlags extra_stages = 0;
    if (dev_props.geometryShader) {
      extra_stages |= VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT;
    }
    if (dev_props.tessellationShader) {
      extra_stages |= VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT |
                      VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT;
    }
    g_vk_extra_shader_stages.store(extra_stages, std::memory_order_relaxed);

    static_assert(offsetof(rex::ui::vulkan::VulkanDevice::Queue, mutex) == 0,
                  "VulkanDevice::Queue::mutex ABI mismatch");
    const uint32_t gfx_fam = vk_dev->queue_family_graphics_compute();
    const auto& fams = vk_dev->queue_families();
    if (g_vk_present_queue_2 != VK_NULL_HANDLE &&
        vk_dev->device() == g_vk_present_queue_2_device &&
        gfx_fam == g_vk_present_queue_2_family &&
        gfx_fam < fams.size() &&
        !fams[gfx_fam].queues.empty() &&
        fams[gfx_fam].queues[0] != nullptr &&
        fams[gfx_fam].queues[0]->queue != VK_NULL_HANDLE &&
        fams[gfx_fam].queues[0]->queue != g_vk_present_queue_2) {
      g_vk_gfx_queue_0 = fams[gfx_fam].queues[0]->queue;
      g_vk_gfx_queue_0_mutex = &fams[gfx_fam].queues[0]->mutex;
      __android_log_print(ANDROID_LOG_INFO, "DantesVkQueue",
                          "Dedicated 2nd present queue ACTIVE: family=%u q0=%p -> q1=%p (decoupled from queue[0]->mutex, extra_stages=0x%x)",
                          gfx_fam, reinterpret_cast<void*>(g_vk_gfx_queue_0),
                          reinterpret_cast<void*>(g_vk_present_queue_2),
                          static_cast<unsigned>(extra_stages));
    } else {
      g_vk_gfx_queue_0 = VK_NULL_HANDLE;
      g_vk_gfx_queue_0_mutex = nullptr;
      __android_log_print(ANDROID_LOG_INFO, "DantesVkQueue",
                          "Single-queue present fallback active (q1=%p, gfx_fam=%u, q1_fam=%u, extra_stages=0x%x)",
                          reinterpret_cast<void*>(g_vk_present_queue_2), gfx_fam,
                          g_vk_present_queue_2_family, static_cast<unsigned>(extra_stages));
    }
  }
  __android_log_print(ANDROID_LOG_INFO, "DantesVkSwap",
                      "Installed Android VK_SUBOPTIMAL_KHR suppression hooks (present=%d, acquire=%d)",
                      g_vk_pipeline_cache.real_queue_present ? 1 : 0,
                      g_vk_pipeline_cache.real_acquire_next_image ? 1 : 0);

  VkDevice device = vk_dev->device();
  const auto* vk_inst = vk_dev->vulkan_instance();
  const auto& inst_fns = vk_inst->functions();

  auto resolve_device_fn = [&](const char* name) -> PFN_vkVoidFunction {
    PFN_vkVoidFunction fn = nullptr;
    if (inst_fns.vkGetDeviceProcAddr) {
      fn = inst_fns.vkGetDeviceProcAddr(device, name);
    }
    if (!fn && inst_fns.vkGetInstanceProcAddr && vk_inst->instance() != VK_NULL_HANDLE) {
      fn = inst_fns.vkGetInstanceProcAddr(vk_inst->instance(), name);
    }
    return fn;
  };

  // Opt-in diagnostic GPU timestamp profiler (OFF by default: BOTTOM_OF_PIPE timestamps trigger
  // CP_WAIT_FOR_IDLE GPU pipeline stalls on Mesa Turnip). Enable via DANTES_VK_GPU_TS=1.
  const char* enable_ts_env = std::getenv("DANTES_VK_GPU_TS");
  if (enable_ts_env && enable_ts_env[0] == '1' &&
      inst_fns.vkGetInstanceProcAddr && vk_inst->instance() != VK_NULL_HANDLE &&
      vk_dev->physical_device() != VK_NULL_HANDLE) {
    auto pfn_get_phys_props = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(
        inst_fns.vkGetInstanceProcAddr(vk_inst->instance(), "vkGetPhysicalDeviceProperties"));
    auto pfn_get_qprops = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(
        inst_fns.vkGetInstanceProcAddr(vk_inst->instance(), "vkGetPhysicalDeviceQueueFamilyProperties"));
    auto pfn_create_qpool =
        reinterpret_cast<PFN_vkCreateQueryPool>(resolve_device_fn("vkCreateQueryPool"));
    auto pfn_write_ts =
        reinterpret_cast<PFN_vkCmdWriteTimestamp>(resolve_device_fn("vkCmdWriteTimestamp"));
    auto pfn_get_qres =
        reinterpret_cast<PFN_vkGetQueryPoolResults>(resolve_device_fn("vkGetQueryPoolResults"));
    if (pfn_get_phys_props && pfn_get_qprops && pfn_create_qpool && pfn_write_ts && pfn_get_qres) {
      VkPhysicalDeviceProperties phys_props{};
      pfn_get_phys_props(vk_dev->physical_device(), &phys_props);
      uint32_t qcount = 0;
      pfn_get_qprops(vk_dev->physical_device(), &qcount, nullptr);
      uint32_t valid_bits = 0;
      if (qcount > 0 && qcount <= 32u) {
        std::vector<VkQueueFamilyProperties> qprops(qcount);
        pfn_get_qprops(vk_dev->physical_device(), &qcount, qprops.data());
        for (const auto& qp : qprops) {
          if ((qp.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0 && qp.timestampValidBits > 0) {
            valid_bits = qp.timestampValidBits;
            break;
          }
        }
      }
      if (phys_props.limits.timestampPeriod > 0.0f && valid_bits > 0) {
        VkQueryPoolCreateInfo qci{};
        qci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qci.queryCount = VkGpuTsProfiler::kSlots * 2u;
        VkQueryPool pool = VK_NULL_HANDLE;
        if (pfn_create_qpool(device, &qci, nullptr, &pool) == VK_SUCCESS &&
            pool != VK_NULL_HANDLE) {
          std::lock_guard<std::mutex> lk(g_vk_ts.mutex);
          g_vk_ts.device = device;
          g_vk_ts.pool = pool;
          g_vk_ts.period_ns = static_cast<double>(phys_props.limits.timestampPeriod);
          g_vk_ts.valid_mask = (valid_bits >= 64u) ? UINT64_MAX : ((1ULL << valid_bits) - 1ULL);
          g_vk_ts.pfn_write_ts = pfn_write_ts;
          g_vk_ts.pfn_get_results = pfn_get_qres;
          g_vk_ts.enabled = true;
          __android_log_print(ANDROID_LOG_INFO, "DantesVkProf",
                              "Hardware GPU timestamp profiler active (period=%.2fns validBits=%u slots=%u)",
                              g_vk_ts.period_ns, valid_bits, VkGpuTsProfiler::kSlots);
        }
      }
    }
  }

  auto pfn_create_cache =
      reinterpret_cast<PFN_vkCreatePipelineCache>(resolve_device_fn("vkCreatePipelineCache"));
  auto pfn_get_cache_data =
      reinterpret_cast<PFN_vkGetPipelineCacheData>(resolve_device_fn("vkGetPipelineCacheData"));
  auto pfn_destroy_cache =
      reinterpret_cast<PFN_vkDestroyPipelineCache>(resolve_device_fn("vkDestroyPipelineCache"));

  if (!pfn_create_cache || !pfn_get_cache_data) {
    __android_log_print(ANDROID_LOG_WARN, "DantesVkCache",
                        "Failed to resolve VkPipelineCache entrypoints (create=%p, getData=%p)",
                        reinterpret_cast<void*>(pfn_create_cache),
                        reinterpret_cast<void*>(pfn_get_cache_data));
    return;
  }

  std::filesystem::path cache_dir = app_cache_root;
  if (cache_dir.empty()) {
    std::string cvar_root = REXCVAR_GET(cache_root);
    if (!cvar_root.empty()) {
      cache_dir = cvar_root;
    } else {
      const char* internal_dir = std::getenv("DANTES_INTERNAL_FILES_DIR");
      std::filesystem::path internal_base =
          (internal_dir && *internal_dir)
              ? std::filesystem::path(internal_dir)
              : std::filesystem::path("/data/user/0/com.dantesinferno.game/files");
#if defined(DANTES_TU2_BUILD)
      cache_dir = internal_base / "shader_cache_tu2";
#else
      cache_dir = internal_base / "shader_cache";
#endif
    }
  }
  std::error_code ec;
  std::filesystem::create_directories(cache_dir, ec);

  const auto& props = vk_dev->properties();
  dantes::WriteBootDiagnosticLine(fmt::format(
      "GPU: '{}' vendor=0x{:04x} device=0x{:04x} drv=0x{:08x} api={}.{}.{} "
      "geom={} nonSolid={} fragAtom={} vtxAtom={} maxSSBO={}MB",
      props.deviceName, props.vendorID, props.deviceID, props.driverVersion,
      VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion),
      VK_VERSION_PATCH(props.apiVersion), int(props.geometryShader), int(props.fillModeNonSolid),
      int(props.fragmentStoresAndAtomics), int(props.vertexPipelineStoresAndAtomics),
      unsigned(props.maxStorageBufferRange >> 20)));
  std::string filename = fmt::format("vk_pipeline_cache_{:04x}_{:04x}_{:08x}.bin",
                                     props.vendorID, props.deviceID, props.driverVersion);
  std::filesystem::path cache_path = cache_dir / filename;

  // Auto-migrate any existing pipeline cache from legacy /cache/rex_shader_cache/ (which
  // Android/HyperOS purges under RAM pressure) into persistent /files/shader_cache/.
  if (!std::filesystem::exists(cache_path, ec)) {
    std::filesystem::path legacy_path =
        std::filesystem::path("/data/user/0/com.dantesinferno.game/cache/rex_shader_cache") / filename;
    if (legacy_path != cache_path && std::filesystem::is_regular_file(legacy_path, ec)) {
      if (::rename(legacy_path.c_str(), cache_path.c_str()) == 0) {
        __android_log_print(ANDROID_LOG_INFO, "DantesVkCache",
                            "Migrated VkPipelineCache via rename: %s -> %s",
                            legacy_path.c_str(), cache_path.c_str());
      } else {
        std::filesystem::copy_file(legacy_path, cache_path,
                                   std::filesystem::copy_options::overwrite_existing, ec);
        if (!ec) {
          __android_log_print(ANDROID_LOG_INFO, "DantesVkCache",
                              "Migrated VkPipelineCache via copy: %s -> %s",
                              legacy_path.c_str(), cache_path.c_str());
        }
      }
    }
  }

  std::vector<uint8_t> initial_data;
  int load_errno = 0;
  {
    int fd = ::open(cache_path.c_str(), O_RDONLY);
    if (fd >= 0) {
      struct stat st{};
      if (::fstat(fd, &st) == 0 && st.st_size > 0) {
        const size_t sz = static_cast<size_t>(st.st_size);
        if (sz <= kVkCacheMaxBytes) {
          initial_data.resize(sz);
          size_t total_read = 0;
          bool read_ok = true;
          while (total_read < sz) {
            ssize_t n = ::read(fd, initial_data.data() + total_read, sz - total_read);
            if (n < 0) {
              if (errno == EINTR) continue;
              load_errno = errno;
              read_ok = false;
              break;
            }
            if (n == 0) {
              read_ok = false;
              break;
            }
            total_read += static_cast<size_t>(n);
          }
          if (!read_ok || total_read != sz) {
            initial_data.clear();
          }
        } else {
          __android_log_print(ANDROID_LOG_WARN, "DantesVkCache",
                              "Ignoring oversized cache file (%zu bytes > %zu): %s",
                              sz, kVkCacheMaxBytes, cache_path.c_str());
        }
      }
      ::close(fd);
    } else {
      load_errno = errno;
    }
  }

  if (!initial_data.empty()) {
    VkPhysicalDeviceProperties identity{};
    if (inst_fns.vkGetPhysicalDeviceProperties && vk_dev->physical_device())
      inst_fns.vkGetPhysicalDeviceProperties(vk_dev->physical_device(), &identity);
    if (!identity.vendorID ||
        !dantes::boot::AcceptBlob(initial_data.data(), initial_data.size(), identity.vendorID,
                                  identity.deviceID, identity.pipelineCacheUUID)) {
      initial_data.clear();
      dantes::WriteBootDiagnosticLine("Vulkan: ignored incompatible pipeline cache");
    }
  }
  VkPipelineCacheCreateInfo cache_ci{};
  cache_ci.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
  cache_ci.pNext = nullptr;
  cache_ci.flags = 0;
  cache_ci.initialDataSize = initial_data.size();
  cache_ci.pInitialData = initial_data.empty() ? nullptr : initial_data.data();

  VkPipelineCache pipeline_cache = VK_NULL_HANDLE;
  VkResult res = pfn_create_cache(device, &cache_ci, nullptr, &pipeline_cache);
  bool recovered = false;
  if ((res != VK_SUCCESS || pipeline_cache == VK_NULL_HANDLE) && !initial_data.empty()) {
    __android_log_print(ANDROID_LOG_WARN, "DantesVkCache",
                        "vkCreatePipelineCache rejected existing cache (%zu bytes, res=%d); retrying empty (auto-recovery)",
                        initial_data.size(), static_cast<int>(res));
    initial_data.clear();
    cache_ci.initialDataSize = 0;
    cache_ci.pInitialData = nullptr;
    pipeline_cache = VK_NULL_HANDLE;
    res = pfn_create_cache(device, &cache_ci, nullptr, &pipeline_cache);
    recovered = true;
  }

  if (res != VK_SUCCESS || pipeline_cache == VK_NULL_HANDLE) {
    __android_log_print(ANDROID_LOG_ERROR, "DantesVkCache",
                        "vkCreatePipelineCache failed completely: res=%d", static_cast<int>(res));
    return;
  }

  {
    std::lock_guard<std::mutex> lock(g_vk_pipeline_cache.flush_mutex);
    g_vk_pipeline_cache.device = device;
    g_vk_pipeline_cache.cache = pipeline_cache;
    g_vk_pipeline_cache.pfn_create_cache = pfn_create_cache;
    g_vk_pipeline_cache.pfn_get_cache_data = pfn_get_cache_data;
    g_vk_pipeline_cache.pfn_destroy_cache = pfn_destroy_cache;
    g_vk_pipeline_cache.cache_file_path = cache_path;
    g_vk_pipeline_cache.pipelines_created.store(0, std::memory_order_relaxed);
    g_vk_pipeline_cache.last_flushed_pipelines.store(0, std::memory_order_relaxed);
    g_vk_pipeline_cache.last_compile_ns.store(0, std::memory_order_relaxed);
    g_vk_pipeline_cache.last_bg_flush_ns.store(0, std::memory_order_relaxed);
    g_vk_pipeline_cache.present_count.store(0, std::memory_order_relaxed);

    if (mutable_fns.vkCreateGraphicsPipelines &&
        mutable_fns.vkCreateGraphicsPipelines != &HookedVkCreateGraphicsPipelines) {
      g_vk_pipeline_cache.real_create_graphics = mutable_fns.vkCreateGraphicsPipelines;
      mutable_fns.vkCreateGraphicsPipelines = &HookedVkCreateGraphicsPipelines;
    }
    if (mutable_fns.vkCreateComputePipelines &&
        mutable_fns.vkCreateComputePipelines != &HookedVkCreateComputePipelines) {
      g_vk_pipeline_cache.real_create_compute = mutable_fns.vkCreateComputePipelines;
      mutable_fns.vkCreateComputePipelines = &HookedVkCreateComputePipelines;
    }
    g_vk_pipeline_cache.active.store(true, std::memory_order_release);
  }

  __android_log_print(ANDROID_LOG_INFO, "DantesVkCache",
                      "Persistent VkPipelineCache active for '%s' (vendor=0x%04x device=0x%04x driver=0x%08x): "
                      "loaded=%zu bytes (%.2f MB), load_errno=%d, recovered=%d, hooked_gfx=%d, hooked_comp=%d, "
                      "hooked_present=%d, hooked_acquire=%d, path=%s",
                      props.deviceName, props.vendorID, props.deviceID, props.driverVersion,
                      initial_data.size(),
                      static_cast<double>(initial_data.size()) / (1024.0 * 1024.0),
                      load_errno,
                      recovered ? 1 : 0,
                      g_vk_pipeline_cache.real_create_graphics ? 1 : 0,
                      g_vk_pipeline_cache.real_create_compute ? 1 : 0,
                      g_vk_pipeline_cache.real_queue_present ? 1 : 0,
                      g_vk_pipeline_cache.real_acquire_next_image ? 1 : 0,
                      cache_path.c_str());
}

}  // namespace

namespace dantes {

void FlushPersistentVkPipelineCache() {
  FlushPersistentVkPipelineCacheInternal();
}

void FlushPersistentVkPipelineCacheAsync() noexcept {
#if defined(DANTESINFERNO_NATIVE_RENDERER)
  if (IsXenosHostRenderingDisabled()) {
    renderer::SavePsoCacheAsync();
    return;
  }
#endif
  if (!g_vk_pipeline_cache.active.load(std::memory_order_acquire)) return;
  const uint64_t created = g_vk_pipeline_cache.pipelines_created.load(std::memory_order_relaxed);
  const uint64_t flushed = g_vk_pipeline_cache.last_flushed_pipelines.load(std::memory_order_relaxed);
  if (created <= flushed) return;
  if (g_vk_pipeline_cache.bg_flush_running.exchange(true, std::memory_order_acq_rel)) return;
  try {
    std::thread([]() {
      setpriority(PRIO_PROCESS, 0, 10);
      AllowWorkerCpus(gettid(), 4);
      FlushPersistentVkPipelineCacheInternal();
      g_vk_pipeline_cache.bg_flush_running.store(false, std::memory_order_release);
    }).detach();
  } catch (...) {
    g_vk_pipeline_cache.bg_flush_running.store(false, std::memory_order_release);
  }
}

void SetAudioUserMuted(bool muted) noexcept {
  g_audio_user_muted.store(muted, std::memory_order_release);
}

void LogStallDiagnostics() noexcept {
  const int64_t now = ProfNowNs();
  const int64_t last_vb = g_gpu_last_vblank_ns.load(std::memory_order_relaxed);
  const int64_t last_sub = g_last_vk_submit_ns.load(std::memory_order_relaxed);
  const int64_t last_pres = g_last_vk_present_ns.load(std::memory_order_relaxed);
  const double vb_age_ms = last_vb > 0 ? (now - last_vb) * 1e-6 : -1.0;
  const double sub_age_ms = last_sub > 0 ? (now - last_sub) * 1e-6 : -1.0;
  const double pres_age_ms = last_pres > 0 ? (now - last_pres) * 1e-6 : -1.0;
  __android_log_print(
      ANDROID_LOG_WARN, "DantesWatchdog",
      "StallDiag vblank_age=%.0fms submit_age=%.0fms present_age=%.0fms "
      "surface=%d paused=%d muted=%d vk_err=%u fence_waiters=%u vb_waiters=%u",
      vb_age_ms, sub_age_ms, pres_age_ms,
      g_surface_attached.load(std::memory_order_relaxed) ? 1 : 0,
      g_adpf.paused.load(std::memory_order_relaxed) ? 1 : 0,
      g_audio_user_muted.load(std::memory_order_relaxed) ? 1 : 0,
      g_vk_errors.load(std::memory_order_relaxed),
      g_gpu_fence_waiters.load(std::memory_order_relaxed),
      g_gpu_vblank_waiters.load(std::memory_order_relaxed));
  static std::atomic<uint32_t> s_stall_boot_logs{0};
  if (s_stall_boot_logs.fetch_add(1, std::memory_order_relaxed) < 4) {
    WriteBootDiagnosticLine(fmt::format(
        "Watchdog VdSwap stall vbAgeMs={:.0f} subAgeMs={:.0f} presAgeMs={:.0f} "
        "surf={} paused={} muted={} vkErr={} pfail={} fenceW={} vbW={} audio={}",
        vb_age_ms, sub_age_ms, pres_age_ms,
        g_surface_attached.load(std::memory_order_relaxed) ? 1 : 0,
        g_adpf.paused.load(std::memory_order_relaxed) ? 1 : 0,
        g_audio_user_muted.load(std::memory_order_relaxed) ? 1 : 0,
        g_vk_errors.load(std::memory_order_relaxed),
        g_native_present_failures.load(std::memory_order_relaxed),
        g_gpu_fence_waiters.load(std::memory_order_relaxed),
        g_gpu_vblank_waiters.load(std::memory_order_relaxed),
        g_mix_total.load(std::memory_order_relaxed)));
  }
}

void SetAdpfTargetFps(int target_fps) noexcept {
  int64_t target_ns = 14500000LL;  // 14.5 ms (60 FPS deadline with 2.1 ms PowerHAL boost margin)
  if (target_fps > 0 && target_fps <= 35) {
    target_ns = 31000000LL;  // 31.0 ms (30 FPS / severe thermal step-down)
  } else if (target_fps > 35 && target_fps < 55) {
    target_ns = (1000000000LL / static_cast<int64_t>(target_fps)) - 1200000LL;
  }
  const int64_t prev = g_adpf.desired_target_ns.exchange(target_ns, std::memory_order_acq_rel);
  if (prev != target_ns) {
    g_adpf.target_dirty.store(true, std::memory_order_release);
  }
}

bool PresentationActive() noexcept {
  return g_present_tracking.load(std::memory_order_acquire) &&
         !g_adpf.paused.load(std::memory_order_relaxed);
}

void CountNativeBlit() noexcept { g_native_presents.fetch_add(1, std::memory_order_relaxed); }
void CountNativePresentFailure() noexcept { g_native_present_failures.fetch_add(1, std::memory_order_relaxed); }
uint64_t NativePresentFailures() noexcept { return g_native_present_failures.load(std::memory_order_relaxed); }
bool IsAndroidSurfaceAttached() noexcept { return g_surface_attached.load(std::memory_order_acquire); }
bool IsAudioUserMuted() noexcept { return g_audio_user_muted.load(std::memory_order_relaxed); }
uint64_t PresentedFrames() noexcept {
  return (IsXenosHostRenderingDisabled() ? g_native_presents : g_vk_presents).load(std::memory_order_relaxed);
}
std::string BootCounters() {
  return fmt::format("io_hit={} io_miss={} io_retry={} io_error={} vb={} submit={}",
      g_fuse_hits.load(), g_fuse_misses.load(), g_fuse_retries.load(), g_fuse_io_errors.load(),
      g_gpu_last_vblank_ns.load() != 0, g_last_vk_submit_ns.load() != 0);
}
uint32_t SurfaceErrors() noexcept { return g_vk_errors.load(std::memory_order_relaxed); }
uint64_t CompiledPipelines() noexcept {
  return g_vk_pipeline_cache.pipelines_created.load(std::memory_order_relaxed);
}

void SetXenosHostRenderingDisabled(bool disabled) noexcept {
  g_xenos_host_rendering_disabled.store(disabled, std::memory_order_release);
  __android_log_print(ANDROID_LOG_INFO, "DantesNative",
                      "Xenos host Vulkan rendering bypass: %s",
                      disabled ? "ENABLED (sync-only)" : "DISABLED (full Xenos)");
}

bool IsXenosHostRenderingDisabled() noexcept {
  return g_xenos_host_rendering_disabled.load(std::memory_order_relaxed);
}

void InstallAndroidFaultHandler() noexcept {
  if (g_fault_handler_installed.exchange(true, std::memory_order_acq_rel)) {
    return;
  }
  const char* cfg_dir = std::getenv("DANTES_CONFIG_DIR");
  const char* base_dir = (cfg_dir && *cfg_dir)
                             ? cfg_dir
                             : "/storage/emulated/0/Android/data/com.dantesinferno.game/files";
  std::snprintf(g_fault_log_path, sizeof(g_fault_log_path), "%s/logs/last_boot.log", base_dir);
  rex::arch::ExceptionHandler::Install(&AndroidUnhandledFaultHandler, nullptr);
  struct sigaction abort_sa{};
  abort_sa.sa_sigaction = &AndroidAbortSignalHandler;
  sigemptyset(&abort_sa.sa_mask);
  abort_sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
  sigaction(SIGABRT, &abort_sa, nullptr);
  __android_log_print(ANDROID_LOG_INFO, "DantesFault",
                      "Installed Android unhandled SIGSEGV/SIGILL/SIGABRT diagnostic handler -> %s",
                      g_fault_log_path);
}

void ObserveAudioCallbackEnter() noexcept {
  const int64_t now = ProfNowNs();
  t_dac_enter_ns = now;
  const int64_t s = t_mix_start_ns;
  if (s > 0 && now > s) {
    const uint64_t lock_dt = static_cast<uint64_t>(now - s);
    g_lock_time_ns.fetch_add(lock_dt, std::memory_order_relaxed);
    ProfUpdateMax(g_lock_time_max_ns, lock_dt);
  }
}

void ObserveMixedBlock(bool silent) noexcept {
  t_mixer_producer = true;
  const int64_t now = ProfNowNs();
  const int64_t s = t_mix_start_ns;
  if (s > 0) {
    const int64_t dt = now - s;
    t_mix_start_ns = 0;
    if (dt > 0) {
      g_mix_time_ns.fetch_add(static_cast<uint64_t>(dt), std::memory_order_relaxed);
      ProfUpdateMax(g_mix_time_max_ns, static_cast<uint64_t>(dt));
      if (dt >= 5000000LL) g_mix_gt5ms.fetch_add(1, std::memory_order_relaxed);
    }
  }
  const int64_t d = t_dac_enter_ns;
  if (d > 0) {
    const int64_t dac_dt = now - d;
    t_dac_enter_ns = 0;
    if (dac_dt > 0) {
      g_dac_time_ns.fetch_add(static_cast<uint64_t>(dac_dt), std::memory_order_relaxed);
      ProfUpdateMax(g_dac_time_max_ns, static_cast<uint64_t>(dac_dt));
      if (dac_dt >= 5000000LL) g_dac_gt5ms.fetch_add(1, std::memory_order_relaxed);
    }
  }
  g_mix_total.fetch_add(1, std::memory_order_relaxed);
  if (silent) g_mix_silent.fetch_add(1, std::memory_order_relaxed);
}

void PollAudioDiagnostics() noexcept {
  DrainAudioSnapshot();
}

// Keep the slowest sample, including multi-second stalls. The renderer
// never waits for SDL, formats strings or writes to disk here.
struct SlowFrameSample {
  uint64_t frame, post_ps;
  float ms;
  uint32_t draws, resolves;
  uint32_t pso_new, tex_new;
  float pso_ms, tex_ms, resolve_ms, previous_present_ms, acquire_ms, submit_ms;
};
static SlowFrameSample s_slow_sample{};
static std::atomic_flag s_slow_busy = ATOMIC_FLAG_INIT;
static uint32_t s_slow_count = 0;
void NoteSlowFrame(uint64_t frame, float ms, uint32_t draws, uint32_t resolves,
                   uint64_t post_ps, uint32_t pso_new, float pso_ms,
                   uint32_t tex_new, float tex_ms, float resolve_ms, float previous_present_ms,
                   float acquire_ms, float submit_ms) noexcept {
  if (s_slow_busy.test_and_set(std::memory_order_acquire)) return;
  if (!s_slow_count || ms > s_slow_sample.ms)
    s_slow_sample = {frame, post_ps, ms, draws, resolves, pso_new, tex_new, pso_ms, tex_ms,
                     resolve_ms, previous_present_ms, acquire_ms, submit_ms};
  ++s_slow_count;
  s_slow_busy.clear(std::memory_order_release);
}

void LogVulkanStageProfile(uint64_t window_frames, int64_t window_ms) noexcept {
  const uint64_t submits = g_vk_prof.submits.exchange(0, std::memory_order_relaxed);
  const uint64_t submit_cbs = g_vk_prof.submit_cbs.exchange(0, std::memory_order_relaxed);
  const uint64_t submit_ns = g_vk_prof.submit_ns.exchange(0, std::memory_order_relaxed);
  const uint64_t waits = g_vk_prof.wait_calls.exchange(0, std::memory_order_relaxed);
  const uint64_t wait_ns = g_vk_prof.wait_ns.exchange(0, std::memory_order_relaxed);
  const uint64_t wait_max_ns = g_vk_prof.wait_max_ns.exchange(0, std::memory_order_relaxed);
  const uint64_t acqs = g_vk_prof.acq_calls.exchange(0, std::memory_order_relaxed);
  const uint64_t acq_ns = g_vk_prof.acq_ns.exchange(0, std::memory_order_relaxed);
  const uint64_t acq_max_ns = g_vk_prof.acq_max_ns.exchange(0, std::memory_order_relaxed);
  const uint64_t press = g_vk_prof.pres_calls.exchange(0, std::memory_order_relaxed);
  const uint64_t pres_ns = g_vk_prof.pres_ns.exchange(0, std::memory_order_relaxed);
  const uint64_t pres_max_ns = g_vk_prof.pres_max_ns.exchange(0, std::memory_order_relaxed);
  const uint64_t gpu_hw_ns = g_vk_prof.gpu_hw_ns.exchange(0, std::memory_order_relaxed);
  const uint64_t gpu_hw_max_ns = g_vk_prof.gpu_hw_max_ns.exchange(0, std::memory_order_relaxed);
  const uint64_t gpu_hw_cbs = g_vk_prof.gpu_hw_cbs.exchange(0, std::memory_order_relaxed);
  const uint64_t gfence_ns = g_prof_gfence_ns.exchange(0, std::memory_order_relaxed);
  const uint64_t wrm_ns = g_prof_wrm_ns.exchange(0, std::memory_order_relaxed);

  // Bounded diagnostics in last_boot.log, including devices without ADB.
  static uint32_t smoke_reports = 0, slow_reports = 0;
  const auto matched = menu::seen_events.exchange(0, std::memory_order_relaxed);
  const auto filtered = menu::filtered_events.exchange(0, std::memory_order_relaxed);
  const auto released = menu::released_events.exchange(0, std::memory_order_relaxed);
  if ((matched || filtered || released) && smoke_reports < 8) {
    ++smoke_reports;
    WriteBootDiagnosticLine(fmt::format(
        "SMOKE session={} matched={} filtered={} released={} frames={}",
        menu::session.load(std::memory_order_relaxed), matched, filtered, released, window_frames));
  }
  SlowFrameSample sample{};
  uint32_t count = 0;
  if (!s_slow_busy.test_and_set(std::memory_order_acquire)) {
    sample = s_slow_sample;
    count = s_slow_count;
    s_slow_count = 0;
    s_slow_busy.clear(std::memory_order_release);
  }
  if (count && (slow_reports < 8 || (slow_reports < 12 && sample.ms >= 500.0f))) {
    ++slow_reports;
    WriteBootDiagnosticLine(fmt::format(
        "NATIVE-SLOW f={} ms={:.1f} draws={} resolves={} psoNew={} psoMs={:.1f} "
        "texNew={} texMs={:.1f} lowFx={} postDepthPS=0x{:016X} "
        "over80={} frames={} windowMs={} waitMaxMs={:.1f} presentMaxMs={:.1f} gpuMaxMs={:.1f} "
        "resolveMs={:.1f} prevPresentMs={:.1f} prevAcquireMs={:.1f} prevSubmitMs={:.1f} "
        "windowFenceMs={:.1f} windowRegWaitMs={:.1f}",
        sample.frame, sample.ms, sample.draws, sample.resolves,
        sample.pso_new, sample.pso_ms, sample.tex_new, sample.tex_ms,
        int(rex::cvar::Query<bool>("dante_low_end_effects")), sample.post_ps, count,
        window_frames, window_ms, wait_max_ns * 1e-6, pres_max_ns * 1e-6, gpu_hw_max_ns * 1e-6,
        sample.resolve_ms, sample.previous_present_ms, sample.acquire_ms, sample.submit_ms,
        gfence_ns * 1e-6, wrm_ns * 1e-6));
  }

  const uint64_t raw_rps = g_vk_prof.raw_rp_count.exchange(0, std::memory_order_relaxed);
  const uint64_t rps = g_vk_prof.rp_count.exchange(0, std::memory_order_relaxed);
  const uint64_t rp_mrg = g_vk_prof.rp_merged.exchange(0, std::memory_order_relaxed);
  const uint64_t rp_mrg_tex = g_vk_prof.rp_merged_tex.exchange(0, std::memory_order_relaxed);
  const uint64_t rp_px = g_vk_prof.rp_pixels.exchange(0, std::memory_order_relaxed);
  const uint64_t draws = g_vk_prof.draws.exchange(0, std::memory_order_relaxed);
  const uint64_t verts = g_vk_prof.verts.exchange(0, std::memory_order_relaxed);
  const uint64_t disps = g_vk_prof.dispatches.exchange(0, std::memory_order_relaxed);
  const uint64_t wgs = g_vk_prof.workgroups.exchange(0, std::memory_order_relaxed);
  const uint64_t raw_cbufs = g_vk_prof.raw_copy_bufs.exchange(0, std::memory_order_relaxed);
  const uint64_t cbufs = g_vk_prof.copy_bufs.exchange(0, std::memory_order_relaxed);
  const uint64_t cbytes = g_vk_prof.copy_buf_bytes.exchange(0, std::memory_order_relaxed);
  const uint64_t cimgs = g_vk_prof.copy_imgs.exchange(0, std::memory_order_relaxed);
  const uint64_t rbacks = g_vk_prof.readbacks.exchange(0, std::memory_order_relaxed);
  const uint64_t clears = g_vk_prof.clears.exchange(0, std::memory_order_relaxed);
  const uint64_t bars = g_vk_prof.barriers.exchange(0, std::memory_order_relaxed);
  const uint64_t dsets = g_vk_prof.dsets.exchange(0, std::memory_order_relaxed);
  const uint64_t flushes = g_vk_prof.flushes.exchange(0, std::memory_order_relaxed);
  const uint64_t allocs = g_vk_prof.allocs.exchange(0, std::memory_order_relaxed);
  const uint64_t c_imgs = g_vk_prof.create_imgs.exchange(0, std::memory_order_relaxed);
  const uint64_t c_fbs = g_vk_prof.create_fbs.exchange(0, std::memory_order_relaxed);
  const uint64_t c_rps = g_vk_prof.create_rps.exchange(0, std::memory_order_relaxed);

  const uint64_t b_fb = g_vk_prof.brk_fb.exchange(0, std::memory_order_relaxed);
  const uint64_t b_clr = g_vk_prof.brk_clr.exchange(0, std::memory_order_relaxed);
  const uint64_t b_img = g_vk_prof.brk_img.exchange(0, std::memory_order_relaxed);
  const uint64_t b_disp = g_vk_prof.brk_disp.exchange(0, std::memory_order_relaxed);
  const uint64_t b_cimg = g_vk_prof.brk_cimg.exchange(0, std::memory_order_relaxed);
  const uint64_t b_ovlp = g_vk_prof.brk_ovlp.exchange(0, std::memory_order_relaxed);
  const uint64_t b_wbar = g_vk_prof.brk_wbar.exchange(0, std::memory_order_relaxed);
  const uint64_t b_end = g_vk_prof.brk_end.exchange(0, std::memory_order_relaxed);
  const uint64_t b_unmeta = g_vk_prof.brk_unmeta.exchange(0, std::memory_order_relaxed);

  const uint64_t sub_max_ns = g_vk_prof.submit_max_ns.exchange(0, std::memory_order_relaxed);
  const uint64_t cb_max_ns = g_vk_prof.cb_rec_max_ns.exchange(0, std::memory_order_relaxed);
  const uint64_t q1_pres = g_vk_present_queue_2_presents.exchange(0, std::memory_order_relaxed);
  const uint64_t q0_pres = g_vk_present_queue_0_presents.exchange(0, std::memory_order_relaxed);
  const uint64_t rwd = g_vk_openfile_rewinds.load(std::memory_order_relaxed);
  const uint64_t pool_str = g_vk_cmdpool_transient_stripped.load(std::memory_order_relaxed);
  const uint64_t shd_hit = g_shadow_hits.exchange(0, std::memory_order_relaxed);
  const uint64_t shd_miss = g_shadow_misses.exchange(0, std::memory_order_relaxed);
  const uint64_t b_fl = g_vk_prof.batcher_flushes.exchange(0, std::memory_order_relaxed);
  const uint64_t b_sk = g_vk_prof.batcher_skipped.exchange(0, std::memory_order_relaxed);
  const uint64_t b_ho = g_vk_prof.batcher_copies_hoisted.exchange(0, std::memory_order_relaxed);
  const uint64_t b_mg = g_vk_prof.batcher_copies_merged.exchange(0, std::memory_order_relaxed);
  const uint64_t b_ov = g_vk_prof.batcher_cb_dst_overflows.exchange(0, std::memory_order_relaxed);
  const uint64_t cmp_n = g_vk_prof.compile_calls.exchange(0, std::memory_order_relaxed);
  const uint64_t cmp_ns = g_vk_prof.compile_ns.exchange(0, std::memory_order_relaxed);
  const uint64_t cmp_max_ns = g_vk_prof.compile_max_ns.exchange(0, std::memory_order_relaxed);
  const uint64_t cmp_st = g_vk_prof.compile_stalls.exchange(0, std::memory_order_relaxed);

  if (window_frames == 0 || window_ms <= 0) return;
  const double inv_f = 1.0 / static_cast<double>(window_frames);
  const double avg_ft = static_cast<double>(window_ms) * inv_f;
  __android_log_print(
      ANDROID_LOG_INFO, "DantesVkProf",
      "SYNC ft=%.1fms gpu_hw=%.2fms/f(max=%.1fms cb=%llu) sub=%.1f/f(cb=%.1f %.2fms/f) "
      "fence=%.1f/f(%.2fms/f max=%.1fms) acq=%.2fms/f(max=%.1fms n=%llu) "
      "pres=%.2fms/f(max=%.1fms n=%llu) gfence=%.2fms/f wrm=%.2fms/f",
      avg_ft, gpu_hw_ns * 1e-6 * inv_f, gpu_hw_max_ns * 1e-6,
      static_cast<unsigned long long>(gpu_hw_cbs),
      submits * inv_f, submit_cbs * inv_f, submit_ns * 1e-6 * inv_f,
      waits * inv_f, wait_ns * 1e-6 * inv_f, wait_max_ns * 1e-6,
      acq_ns * 1e-6 * inv_f, acq_max_ns * 1e-6, static_cast<unsigned long long>(acqs),
      pres_ns * 1e-6 * inv_f, pres_max_ns * 1e-6, static_cast<unsigned long long>(press),
      gfence_ns * 1e-6 * inv_f, wrm_ns * 1e-6 * inv_f);
  __android_log_print(
      ANDROID_LOG_INFO, "DantesVkProf",
      "WORK rp=%.1f/f(raw=%.1f mrg=%.1f tex=%.1f %.1fMpx/f) draw=%.0f/f(%.0fkV/f) disp=%.1f/f(%.1fkWG/f) "
      "cbuf=%.1f/f(raw=%.1f %.2fMB/f) cimg=%.1f/f bar=%.0f/f dset=%.0f/f "
      "brk[fb=%.1f clr=%.1f img=%.1f disp=%.1f cimg=%.1f ovlp=%.1f wbar=%.1f end=%.1f unm=%.1f] "
      "new[mem=%llu img=%llu fb=%llu rp=%llu]",
      rps * inv_f, raw_rps * inv_f, rp_mrg * inv_f, rp_mrg_tex * inv_f, rp_px * 1e-6 * inv_f,
      draws * inv_f, verts * 1e-3 * inv_f, disps * inv_f, wgs * 1e-3 * inv_f,
      cbufs * inv_f, raw_cbufs * inv_f, cbytes / (1024.0 * 1024.0) * inv_f,
      cimgs * inv_f, bars * inv_f, dsets * inv_f,
      b_fb * inv_f, b_clr * inv_f, b_img * inv_f, b_disp * inv_f,
      b_cimg * inv_f, b_ovlp * inv_f, b_wbar * inv_f, b_end * inv_f, b_unmeta * inv_f,
      static_cast<unsigned long long>(allocs), static_cast<unsigned long long>(c_imgs),
      static_cast<unsigned long long>(c_fbs), static_cast<unsigned long long>(c_rps));
  __android_log_print(
      ANDROID_LOG_INFO, "DantesVkProf",
      "V29 q1=%llu q0=%llu rwd=%llu pool=%llu shd=%llu/%llu bfl=%llu bsk=%llu bho=%llu bmg=%llu bov=%llu "
      "cmp=%llu(%.1fms max=%.1fms st=%llu) submax=%.1fms cbmax=%.1fms",
      static_cast<unsigned long long>(q1_pres), static_cast<unsigned long long>(q0_pres),
      static_cast<unsigned long long>(rwd), static_cast<unsigned long long>(pool_str),
      static_cast<unsigned long long>(shd_hit), static_cast<unsigned long long>(shd_miss),
      static_cast<unsigned long long>(b_fl), static_cast<unsigned long long>(b_sk),
      static_cast<unsigned long long>(b_ho), static_cast<unsigned long long>(b_mg),
      static_cast<unsigned long long>(b_ov),
      static_cast<unsigned long long>(cmp_n), cmp_ns * 1e-6, cmp_max_ns * 1e-6,
      static_cast<unsigned long long>(cmp_st), sub_max_ns * 1e-6, cb_max_ns * 1e-6);
  (void)rbacks; (void)clears; (void)flushes;
}

void SetAdpfPaused(bool paused) noexcept {
  g_adpf.paused.store(paused, std::memory_order_release);
}

void NotifyNativeFramePresented() noexcept {
  static thread_local bool t_native_render_init = false;
  if (!t_native_render_init) {
    t_native_render_init = true;
    const pid_t tid = gettid();
    setpriority(PRIO_PROCESS, 0, -8);
    int aff_res = -1;
    if (sysconf(_SC_NPROCESSORS_CONF) >= 8) {
      cpu_set_t cpuset;
      CPU_ZERO(&cpuset);
      for (int cpu = 4; cpu <= 7; ++cpu) CPU_SET(cpu, &cpuset);
      aff_res = sched_setaffinity(tid, sizeof(cpuset), &cpuset);
    }
    RegisterAdpfCriticalThread(tid, "DanteRender");
    __android_log_print(ANDROID_LOG_INFO, "ThreadPriority",
                        "Elevated native renderer thread 'DanteRender' (tid %d): nice -8 big_prime_aff=%d + ADPF",
                        static_cast<int>(tid), aff_res);
  }
  AdpfOnFramePresented();
}

void ReportHudSceneFrame(uint32_t draws, bool fullscreen_video, uint32_t resolves) noexcept {
  // Classify rendered frames with hysteresis for Smart Auto-Hide HUD:
  //   0 = boot/unknown, 1 = intro logo / fullscreen .vp6 video cutscene, 2 = 3D gameplay.
  static std::atomic<uint32_t> s_video_streak{0};
  static std::atomic<uint32_t> s_gameplay_streak{0};
  const bool is_video_or_logo = fullscreen_video || (draws <= 8u);
  const bool is_gameplay_3d = !fullscreen_video &&
      (draws >= 45u || menu::IsMultipassScene(draws, resolves));
  if (is_video_or_logo) {
    s_gameplay_streak.store(0, std::memory_order_relaxed);
    const uint32_t v = s_video_streak.fetch_add(1, std::memory_order_relaxed) + 1u;
    if (v >= 12u) {
      g_hud_scene_mode.store(1, std::memory_order_relaxed);
    }
  } else if (is_gameplay_3d) {
    s_video_streak.store(0, std::memory_order_relaxed);
    const uint32_t g = s_gameplay_streak.fetch_add(1, std::memory_order_relaxed) + 1u;
    if (g >= 10u) {
      g_hud_scene_mode.store(2, std::memory_order_relaxed);
    }
  } else {
    // Intermediate UI/menu draw count (9..44): keep current state stable without flickering.
    s_video_streak.store(0, std::memory_order_relaxed);
    s_gameplay_streak.store(0, std::memory_order_relaxed);
  }
}

int GetHudSceneMode() noexcept {
  return g_hud_scene_mode.load(std::memory_order_relaxed);
}

void SignalSdlMainLoop() noexcept {
  g_sdl_wake.signal();
}

uint64_t SnapshotSdlMainLoopEpoch() noexcept {
  return g_sdl_wake.snapshot();
}

void WaitSdlMainLoopSince(uint64_t seen_epoch, int timeout_ms) noexcept {
  g_sdl_wake.waitUntil(static_cast<uint32_t>(seen_epoch),
                      std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms));
}

void SetSdlUiThreadId(pid_t tid) noexcept {
  g_sdl_ui_tid.store(tid, std::memory_order_release);
}

bool IsSdlUiThread() noexcept {
  const pid_t ui_tid = g_sdl_ui_tid.load(std::memory_order_acquire);
  return ui_tid > 0 && ui_tid == gettid();
}

bool AndroidDetachPending() noexcept {
  return g_surface_detach_requested.load(std::memory_order_acquire);
}

void SetAndroidSurfaceAttached(bool attached) {
  // A cold pipeline can hold the render lock for longer than Android's
  // 300 ms detach wait. Never cancel teardown and reuse the obsolete surface.
  if (attached && AndroidDetachPending()) {
    g_surface_reattach_requested.store(true, std::memory_order_release);
    return;
  }
  rex::ui::Window* win = nullptr;
  rex::ui::Presenter* pres = nullptr;
  {
    std::lock_guard<std::mutex> lk(g_surface_lifecycle_mutex);
    win = g_active_window;
    pres = g_active_presenter;
  }
  const bool native_renderer = IsXenosHostRenderingDisabled();
  if (!win || (!pres && !native_renderer)) {
    std::lock_guard<std::mutex> lk(g_surface_lifecycle_mutex);
    g_surface_attached.store(false, std::memory_order_release);
    g_surface_detach_requested.store(false, std::memory_order_release);
    g_surface_reattach_requested.store(false, std::memory_order_release);
    g_surface_lifecycle_cv.notify_all();
    return;
  }

  const bool currently_attached = g_surface_attached.load(std::memory_order_acquire);
  if (attached == currently_attached) {
    if (!attached) {
      std::lock_guard<std::mutex> lk(g_surface_lifecycle_mutex);
      g_surface_detach_requested.store(false, std::memory_order_release);
      g_surface_lifecycle_cv.notify_all();
    } else {
      g_surface_reattach_requested.store(false, std::memory_order_release);
      if (!native_renderer) win->RequestPaint();
    }
    return;
  }

  if (!attached) {
    g_present_tracking.store(false, std::memory_order_release);
#if defined(DANTESINFERNO_NATIVE_RENDERER)
    if (native_renderer) {
      g_surface_detach_requested.store(true, std::memory_order_release);
      renderer::SuspendSurface();
    } else
#endif
    {
      win->SetPresenter(nullptr);
    }
    {
      std::lock_guard<std::mutex> lk(g_surface_lifecycle_mutex);
      g_surface_attached.store(false, std::memory_order_release);
      g_surface_detach_requested.store(false, std::memory_order_release);
      g_surface_lifecycle_cv.notify_all();
    }
    __android_log_print(ANDROID_LOG_INFO, "DantesLifecycle",
                        "Detached %s surface cleanly for background/surfaceDestroyed",
                        native_renderer ? "DiligentCore" : "VulkanPresenter");
  } else {
    bool resumed = true;
#if defined(DANTESINFERNO_NATIVE_RENDERER)
    if (native_renderer) {
      resumed = renderer::ResumeSurface();
    } else
#endif
    {
      win->SetPresenter(pres);
      win->RequestPaint();
    }
    if (!resumed) {
      {
        std::lock_guard<std::mutex> lk(g_surface_lifecycle_mutex);
        g_surface_attached.store(false, std::memory_order_release);
        g_surface_reattach_requested.store(false, std::memory_order_release);
        g_surface_lifecycle_cv.notify_all();
      }
      static std::atomic<uint32_t> s_defer_logs{0};
      const uint32_t n = s_defer_logs.fetch_add(1, std::memory_order_relaxed);
      if (n < 5) {
        __android_log_print(ANDROID_LOG_WARN, "DantesLifecycle",
                            "Deferred DiligentCore surface reattach #%u (ANativeWindow/swapchain not ready)",
                            n + 1);
        WriteBootDiagnosticLine("Surface reattach deferred #" + std::to_string(n + 1));
      }
      return;
    }
    {
      std::lock_guard<std::mutex> lk(g_surface_lifecycle_mutex);
      g_surface_attached.store(true, std::memory_order_release);
      g_surface_reattach_requested.store(false, std::memory_order_release);
      g_surface_lifecycle_cv.notify_all();
    }
    g_present_tracking.store(true, std::memory_order_release);
    __android_log_print(ANDROID_LOG_INFO, "DantesLifecycle",
                        "Reattached %s surface cleanly on foreground/surfaceReady",
                        native_renderer ? "DiligentCore" : "VulkanPresenter");
  }
}

void RequestAndroidSurfaceDetachSync() {
  if (!g_surface_attached.load(std::memory_order_acquire)) {
    return;
  }
  g_surface_reattach_requested.store(false, std::memory_order_release);
  g_surface_detach_requested.store(true, std::memory_order_release);
  SignalSdlMainLoop();
  std::unique_lock<std::mutex> lk(g_surface_lifecycle_mutex);
  const bool detached = g_surface_lifecycle_cv.wait_for(
      lk, std::chrono::milliseconds(300), []() {
        return !g_surface_attached.load(std::memory_order_acquire) || !g_active_window;
      });
  __android_log_print(ANDROID_LOG_INFO, "DantesLifecycle",
                      "RequestAndroidSurfaceDetachSync completed (detached=%d)", detached ? 1 : 0);
}

void RequestAndroidSurfaceReattach() {
  g_surface_reattach_requested.store(true, std::memory_order_release);
  SignalSdlMainLoop();
}

void ProcessPendingAndroidSurfaceTransitions() {
  // Single SDL consumer. SetAndroidSurfaceAttached clears the request only
  // after the previous swapchain has drained, including during lock contention.
  if (AndroidDetachPending()) {
    SetAndroidSurfaceAttached(false);
  } else if (g_surface_reattach_requested.exchange(false, std::memory_order_acq_rel)) {
    SetAndroidSurfaceAttached(true);
  }
}

void FastGuestBarrierSpinWaitFixed(uint32_t& spin_count) noexcept {
  // Adaptive barrier/spinlock backoff for Presentation & combat physics/animation sync
  // (sub_82674D20 and job barriers): absorb typical 5-30 us peer handoffs cleanly without
  // syscalls, then ramp cleanly 100 us -> 350 us to eliminate kernel hrtimer storms.
  const uint32_t s = ++spin_count;
  if (s <= 64u) {
#if defined(__aarch64__) || defined(_M_ARM64)
    asm volatile("yield; yield; yield; yield" ::: "memory");
#endif
    return;
  }
  if (s <= 72u) {
    sched_yield();
    return;
  }
  if (s <= 88u) {
    struct timespec ts{0, 100000L};  // 100 us barrier wait
    nanosleep(&ts, nullptr);
    return;
  }
  struct timespec ts{0, 350000L};  // 350 us sustained barrier wait
  nanosleep(&ts, nullptr);
}

void FastGuestIdleSpinWaitFixed(uint32_t& spin_count) noexcept {
  // Adaptive idle backoff for Job Manager work-steal loop (sub_823AFA10):
  // stays instant during back-to-back combat physics/animation bursts (resets to 0 on any job),
  // then ramps cleanly 80us -> 250us -> 800us to keep idle wakeup overhead minimal.
  const uint32_t s = ++spin_count;
  if (s <= 32u) {
#if defined(__aarch64__) || defined(_M_ARM64)
    asm volatile("yield; yield" ::: "memory");
#endif
    return;
  }
  if (s <= 40u) {
    sched_yield();
    return;
  }
  if (s <= 56u) {
    struct timespec ts{0, 80000L};  // 80 us
    nanosleep(&ts, nullptr);
    return;
  }
  if (s <= 72u) {
    struct timespec ts{0, 250000L};  // 250 us
    nanosleep(&ts, nullptr);
    return;
  }
  struct timespec ts{0, 800000L};  // 800 us sustained idle
  nanosleep(&ts, nullptr);
}

void FastGuestFenceSpinWaitFixed(uint32_t tracker_addr, uint32_t wait_state) noexcept {
  // sub_8265B390 writes a unique REX_QUERY_TIMEBASE() stamp at *(tracker_addr + 20), passed
  // here as wait_state. Comparing BOTH tracker_addr AND wait_state guarantees every new fence
  // check starts at t_spin=1 (0 ns, zero syscall!). When a fence genuinely waits on the GPU,
  // park on lock-free g_gpu_progress_futex (250us -> 1.5ms safety ceiling) woken in <5us by
  // HookedVkQueueSubmit / HookedGpuExecuteInterrupt, cutting Presentation CPU (64% -> ~15%)
  // and eliminating the 5,500-13,300 Hz SYS_futex kernel hrtimer storm (200% sys CPU).
  static thread_local uint32_t t_last_tracker = 0;
  static thread_local uint32_t t_last_wait_state = 0;
  static thread_local uint32_t t_observed_progress = 0;
  static thread_local uint32_t t_spin = 0;

  if (tracker_addr == t_last_tracker && wait_state == t_last_wait_state) {
    if (t_spin < 10000u) ++t_spin;
  } else {
    t_last_tracker = tracker_addr;
    t_last_wait_state = wait_state;
    t_observed_progress = g_gpu_progress_futex.load(std::memory_order_acquire);
    t_spin = 1u;
  }

  if (t_spin <= 8u) {
#if defined(__aarch64__) || defined(_M_ARM64)
    asm volatile("yield; yield; yield; yield" ::: "memory");
#endif
    return;
  }
  if (t_spin <= 10u) {
    sched_yield();
    return;
  }

  const uint32_t seen = g_gpu_progress_futex.load(std::memory_order_acquire);
  if (seen != t_observed_progress) {
    t_observed_progress = seen;
    return;
  }
  uint64_t slept_ns = 0;
  WaitGpuProgressFutex(seen, t_spin <= 16u ? 200000LL : 500000LL, &slept_ns);
  if (slept_ns > 0) g_prof_gfence_ns.fetch_add(slept_ns, std::memory_order_relaxed);
  t_observed_progress = g_gpu_progress_futex.load(std::memory_order_acquire);
}

static inline bool ValidGuestAudioRange(uint32_t ea, uint64_t bytes) noexcept {
  if (ea == 0u || bytes == 0u) return false;
  const uint64_t end = static_cast<uint64_t>(ea) + bytes;
  if (end > 0x100000000ull) return false;
  if (ea < 0x80000000u && end > 0x7F000000u) return false;
  return true;
}

static inline uint32_t LoadBeU32(const uint8_t* p) noexcept {
  uint32_t v = 0;
  std::memcpy(&v, p, sizeof(v));
  return __builtin_bswap32(v);
}

static inline float LoadBeF32(const uint8_t* p) noexcept {
  const uint32_t v = LoadBeU32(p);
  float f = 0.0f;
  std::memcpy(&f, &v, sizeof(f));
  return f;
}

static inline void StoreBeF32(uint8_t* p, float f) noexcept {
  uint32_t v = 0;
  std::memcpy(&v, &f, sizeof(v));
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, sizeof(v));
}

static inline int16_t LoadBeS16(const uint8_t* p) noexcept {
  uint16_t v = 0;
  std::memcpy(&v, p, sizeof(v));
  return static_cast<int16_t>(__builtin_bswap16(v));
}

// Native ARM64 fast path for RwAudioCore Dac PCM16 -> Float32 channel matrix mixer (sub_826D6D70).
// Eliminates per-sample guest stack roundtrips (std/lfd/fcfid), FPSCR toggles, double casts,
// and redundant per-sample big-endian gain matrix reloads (~15-25x faster, bit-compatible).
bool FastRwAudioMixPcm16(uint32_t param_ea, uint8_t* base) noexcept {
  if (!base || !ValidGuestAudioRange(param_ea, 40u)) return false;
  const uint8_t* p = base + param_ea;
  const uint32_t src_ea = LoadBeU32(p + 0);
  const uint32_t dst_ea = LoadBeU32(p + 4);
  const uint32_t gain_ea = LoadBeU32(p + 8);
  const uint32_t delta_ea = LoadBeU32(p + 12);
  const uint32_t total_samples = LoadBeU32(p + 20);
  uint32_t in_ch = LoadBeU32(p + 24);
  uint32_t out_ch = LoadBeU32(p + 28);
  const uint32_t accumulate = LoadBeU32(p + 32);
  const uint32_t mono_flag = LoadBeU32(p + 36);

  if (mono_flag != 0u) {
    in_ch = 1u;
    out_ch = 1u;
  }
  if (in_ch == 0u || in_ch > 8u || out_ch > 8u) return false;
  const uint32_t num_frames = total_samples / in_ch;
  if (num_frames == 0u || out_ch == 0u) return true;
  if (num_frames > 4096u) return false;

  const uint32_t matrix_elems = in_ch * out_ch;
  if (!ValidGuestAudioRange(src_ea, static_cast<uint64_t>(num_frames) * in_ch * 2u) ||
      !ValidGuestAudioRange(dst_ea, static_cast<uint64_t>(num_frames) * out_ch * 4u) ||
      !ValidGuestAudioRange(gain_ea, static_cast<uint64_t>(matrix_elems) * 4u)) {
    return false;
  }
  if (delta_ea != 0u &&
      !ValidGuestAudioRange(delta_ea, static_cast<uint64_t>(matrix_elems) * 4u)) {
    return false;
  }

  // Exact guest scale constant loaded by sub_826D6D70 at lis -32254 + -13508 = 0x8201CB3C.
  const float scale = LoadBeF32(base + 0x8201CB3Cu);

  float g_scaled[64];
  const uint8_t* gain_ptr = base + gain_ea;
  for (uint32_t k = 0; k < matrix_elems; ++k) {
    g_scaled[k] = LoadBeF32(gain_ptr + k * 4u) * scale;
  }

  const uint8_t* src = base + src_ea;
  uint8_t* dst = base + dst_ea;

  if (delta_ea == 0u) {
    if (in_ch == 1u) {
      for (uint32_t f = 0; f < num_frames; ++f) {
        const float s0 = static_cast<float>(LoadBeS16(src));
        src += 2u;
        if (accumulate != 0u) {
          for (uint32_t o = 0; o < out_ch; ++o) {
            const float cur = LoadBeF32(dst);
            StoreBeF32(dst, std::fma(s0, g_scaled[o], cur));
            dst += 4u;
          }
        } else {
          for (uint32_t o = 0; o < out_ch; ++o) {
            StoreBeF32(dst, s0 * g_scaled[o]);
            dst += 4u;
          }
        }
      }
      return true;
    }

    if (in_ch == 2u) {
      for (uint32_t f = 0; f < num_frames; ++f) {
        const float s0 = static_cast<float>(LoadBeS16(src));
        const float s1 = static_cast<float>(LoadBeS16(src + 2u));
        src += 4u;
        if (accumulate != 0u) {
          for (uint32_t o = 0; o < out_ch; ++o) {
            const float v = std::fma(s1, g_scaled[o * 2u + 1u], s0 * g_scaled[o * 2u]);
            StoreBeF32(dst, LoadBeF32(dst) + v);
            dst += 4u;
          }
        } else {
          for (uint32_t o = 0; o < out_ch; ++o) {
            StoreBeF32(dst, std::fma(s1, g_scaled[o * 2u + 1u], s0 * g_scaled[o * 2u]));
            dst += 4u;
          }
        }
      }
      return true;
    }

    float s[8];
    for (uint32_t f = 0; f < num_frames; ++f) {
      for (uint32_t i = 0; i < in_ch; ++i) {
        s[i] = static_cast<float>(LoadBeS16(src + i * 2u));
      }
      src += in_ch * 2u;
      for (uint32_t o = 0; o < out_ch; ++o) {
        const float* row = g_scaled + o * in_ch;
        float acc = s[0] * row[0];
        for (uint32_t i = 1; i < in_ch; ++i) {
          acc = std::fma(s[i], row[i], acc);
        }
        if (accumulate != 0u) acc += LoadBeF32(dst);
        StoreBeF32(dst, acc);
        dst += 4u;
      }
    }
    return true;
  }

  // Linear gain ramp path (delta_ea != 0)
  float d_scaled[64];
  const uint8_t* delta_ptr = base + delta_ea;
  for (uint32_t k = 0; k < matrix_elems; ++k) {
    d_scaled[k] = LoadBeF32(delta_ptr + k * 4u) * scale;
  }

  float s[8];
  for (uint32_t f = 0; f < num_frames; ++f) {
    const float ff = static_cast<float>(f);
    for (uint32_t i = 0; i < in_ch; ++i) {
      s[i] = static_cast<float>(LoadBeS16(src + i * 2u));
    }
    src += in_ch * 2u;
    for (uint32_t o = 0; o < out_ch; ++o) {
      const uint32_t base_k = o * in_ch;
      float acc = s[0] * std::fma(d_scaled[base_k], ff, g_scaled[base_k]);
      for (uint32_t i = 1; i < in_ch; ++i) {
        const float g = std::fma(d_scaled[base_k + i], ff, g_scaled[base_k + i]);
        acc = std::fma(s[i], g, acc);
      }
      if (accumulate != 0u) acc += LoadBeF32(dst);
      StoreBeF32(dst, acc);
      dst += 4u;
    }
  }
  return true;
}

// Native ARM64 fast path for RwAudioCore Dac stereo Chamberlin SVF filter (sub_826DCEF0).
// Hoists filter mode outside the sample loop and eliminates per-sample FPSCR / double overhead.
bool FastRwAudioSvfFilter(uint32_t param_ea, uint8_t* base) noexcept {
  if (!base || !ValidGuestAudioRange(param_ea, 36u)) return false;
  const uint8_t* p = base + param_ea;
  const uint32_t src_ea = LoadBeU32(p + 0);
  const uint32_t dst_ea = LoadBeU32(p + 4);
  const uint32_t low_ea = LoadBeU32(p + 8);
  const uint32_t band_ea = LoadBeU32(p + 12);
  const uint32_t count_samples = LoadBeU32(p + 16);
  const uint32_t mode = LoadBeU32(p + 24);
  const float f_coef = LoadBeF32(p + 28);
  const float q_coef = LoadBeF32(p + 32);

  if (!ValidGuestAudioRange(low_ea, 8u) || !ValidGuestAudioRange(band_ea, 8u)) {
    return false;
  }
  if (count_samples == 0u) {
    return true;
  }
  const uint32_t pairs = ((count_samples - 1u) >> 1u) + 1u;
  if (pairs > 4096u) return false;
  const uint64_t bytes = static_cast<uint64_t>(pairs) * 8u;
  if (!ValidGuestAudioRange(src_ea, bytes) || !ValidGuestAudioRange(dst_ea, bytes)) {
    return false;
  }

  uint8_t* low_ptr = base + low_ea;
  uint8_t* band_ptr = base + band_ea;
  float low_l = LoadBeF32(low_ptr);
  float low_r = LoadBeF32(low_ptr + 4u);
  float band_l = LoadBeF32(band_ptr);
  float band_r = LoadBeF32(band_ptr + 4u);

  const uint8_t* src = base + src_ea;
  uint8_t* dst = base + dst_ea;

  if (mode == 0u) {
    for (uint32_t k = 0; k < pairs; ++k) {
      const float in_l = LoadBeF32(src);
      const float in_r = LoadBeF32(src + 4u);
      src += 8u;
      const float high_l = (in_l - low_l) - q_coef * band_l;
      const float high_r = (in_r - low_r) - q_coef * band_r;
      band_l = std::fma(high_l, f_coef, band_l);
      band_r = std::fma(high_r, f_coef, band_r);
      low_l = std::fma(band_l, f_coef, low_l);
      low_r = std::fma(band_r, f_coef, low_r);
      StoreBeF32(dst, low_l);
      StoreBeF32(dst + 4u, low_r);
      dst += 8u;
    }
  } else if (mode == 1u) {
    for (uint32_t k = 0; k < pairs; ++k) {
      const float in_l = LoadBeF32(src);
      const float in_r = LoadBeF32(src + 4u);
      src += 8u;
      const float high_l = (in_l - low_l) - q_coef * band_l;
      const float high_r = (in_r - low_r) - q_coef * band_r;
      band_l = std::fma(high_l, f_coef, band_l);
      band_r = std::fma(high_r, f_coef, band_r);
      low_l = std::fma(band_l, f_coef, low_l);
      low_r = std::fma(band_r, f_coef, low_r);
      StoreBeF32(dst, band_l);
      StoreBeF32(dst + 4u, band_r);
      dst += 8u;
    }
  } else if (mode == 2u) {
    for (uint32_t k = 0; k < pairs; ++k) {
      const float in_l = LoadBeF32(src);
      const float in_r = LoadBeF32(src + 4u);
      src += 8u;
      const float high_l = (in_l - low_l) - q_coef * band_l;
      const float high_r = (in_r - low_r) - q_coef * band_r;
      band_l = std::fma(high_l, f_coef, band_l);
      band_r = std::fma(high_r, f_coef, band_r);
      low_l = std::fma(band_l, f_coef, low_l);
      low_r = std::fma(band_r, f_coef, low_r);
      StoreBeF32(dst, high_l);
      StoreBeF32(dst + 4u, high_r);
      dst += 8u;
    }
  } else {
    for (uint32_t k = 0; k < pairs; ++k) {
      const float in_l = LoadBeF32(src);
      const float in_r = LoadBeF32(src + 4u);
      src += 8u;
      const float high_l = (in_l - low_l) - q_coef * band_l;
      const float high_r = (in_r - low_r) - q_coef * band_r;
      band_l = std::fma(high_l, f_coef, band_l);
      band_r = std::fma(high_r, f_coef, band_r);
      low_l = std::fma(band_l, f_coef, low_l);
      low_r = std::fma(band_r, f_coef, low_r);
      StoreBeF32(dst, low_l + high_l);
      StoreBeF32(dst + 4u, low_r + high_r);
      dst += 8u;
    }
  }

  StoreBeF32(low_ptr, low_l);
  StoreBeF32(low_ptr + 4u, low_r);
  StoreBeF32(band_ptr, band_l);
  StoreBeF32(band_ptr + 4u, band_r);
  return true;
}

// Native ARM64 fast path for specialized RwAudioCore Dac PCM16 -> Float32 mixers:
// sub_826D72F8 (2->6), sub_826D7698 (6->2), sub_826D70C8 (1->6), sub_826D6F88 (1->2).
bool FastRwAudioMixPcm16Fixed(uint32_t param_ea,
                              uint8_t* base,
                              uint32_t in_ch,
                              uint32_t out_ch) noexcept {
  if (!base || in_ch == 0u || in_ch > 6u || out_ch == 0u || out_ch > 6u ||
      !ValidGuestAudioRange(param_ea, 36u)) {
    return false;
  }
  const uint8_t* p = base + param_ea;
  const uint32_t src_ea = LoadBeU32(p + 0);
  const uint32_t dst_ea = LoadBeU32(p + 4);
  const uint32_t gain_ea = LoadBeU32(p + 8);
  const uint32_t delta_ea = LoadBeU32(p + 12);
  const uint32_t total_samples = LoadBeU32(p + 20);
  const uint32_t accumulate = LoadBeU32(p + 32);

  if (total_samples == 0u) return true;
  const uint32_t num_frames = ((total_samples - 1u) / in_ch) + 1u;
  if (num_frames > 4096u) return false;

  const uint32_t matrix_elems = in_ch * out_ch;
  if (!ValidGuestAudioRange(src_ea, static_cast<uint64_t>(num_frames) * in_ch * 2u) ||
      !ValidGuestAudioRange(dst_ea, static_cast<uint64_t>(num_frames) * out_ch * 4u) ||
      !ValidGuestAudioRange(gain_ea, static_cast<uint64_t>(matrix_elems) * 4u)) {
    return false;
  }
  if (delta_ea != 0u &&
      !ValidGuestAudioRange(delta_ea, static_cast<uint64_t>(matrix_elems) * 4u)) {
    return false;
  }

  const float scale = LoadBeF32(base + 0x8201CB3Cu);
  float g[36];
  const uint8_t* gain_ptr = base + gain_ea;
  for (uint32_t k = 0; k < matrix_elems; ++k) {
    g[k] = LoadBeF32(gain_ptr + k * 4u) * scale;
  }

  const uint8_t* src = base + src_ea;
  uint8_t* dst = base + dst_ea;

  if (delta_ea == 0u) {
    if (in_ch == 1u && out_ch == 2u) {
      const float g0 = g[0], g1 = g[1];
      if (accumulate != 0u) {
        for (uint32_t f = 0; f < num_frames; ++f) {
          const float s0 = static_cast<float>(LoadBeS16(src));
          src += 2u;
          StoreBeF32(dst, std::fma(s0, g0, LoadBeF32(dst)));
          StoreBeF32(dst + 4u, std::fma(s0, g1, LoadBeF32(dst + 4u)));
          dst += 8u;
        }
      } else {
        for (uint32_t f = 0; f < num_frames; ++f) {
          const float s0 = static_cast<float>(LoadBeS16(src));
          src += 2u;
          StoreBeF32(dst, s0 * g0);
          StoreBeF32(dst + 4u, s0 * g1);
          dst += 8u;
        }
      }
      return true;
    }
    if (in_ch == 1u && out_ch == 6u) {
      const float g0 = g[0], g1 = g[1], g2 = g[2], g3 = g[3], g4 = g[4], g5 = g[5];
      if (accumulate != 0u) {
        for (uint32_t f = 0; f < num_frames; ++f) {
          const float s0 = static_cast<float>(LoadBeS16(src));
          src += 2u;
          StoreBeF32(dst + 0u, std::fma(s0, g0, LoadBeF32(dst + 0u)));
          StoreBeF32(dst + 4u, std::fma(s0, g1, LoadBeF32(dst + 4u)));
          StoreBeF32(dst + 8u, std::fma(s0, g2, LoadBeF32(dst + 8u)));
          StoreBeF32(dst + 12u, std::fma(s0, g3, LoadBeF32(dst + 12u)));
          StoreBeF32(dst + 16u, std::fma(s0, g4, LoadBeF32(dst + 16u)));
          StoreBeF32(dst + 20u, std::fma(s0, g5, LoadBeF32(dst + 20u)));
          dst += 24u;
        }
      } else {
        for (uint32_t f = 0; f < num_frames; ++f) {
          const float s0 = static_cast<float>(LoadBeS16(src));
          src += 2u;
          StoreBeF32(dst + 0u, s0 * g0);
          StoreBeF32(dst + 4u, s0 * g1);
          StoreBeF32(dst + 8u, s0 * g2);
          StoreBeF32(dst + 12u, s0 * g3);
          StoreBeF32(dst + 16u, s0 * g4);
          StoreBeF32(dst + 20u, s0 * g5);
          dst += 24u;
        }
      }
      return true;
    }
    if (in_ch == 2u && out_ch == 6u) {
      if (accumulate != 0u) {
        for (uint32_t f = 0; f < num_frames; ++f) {
          const float s0 = static_cast<float>(LoadBeS16(src));
          const float s1 = static_cast<float>(LoadBeS16(src + 2u));
          src += 4u;
          for (uint32_t o = 0; o < 6u; ++o) {
            const float v = std::fma(s1, g[o * 2u + 1u], s0 * g[o * 2u]);
            StoreBeF32(dst + o * 4u, LoadBeF32(dst + o * 4u) + v);
          }
          dst += 24u;
        }
      } else {
        for (uint32_t f = 0; f < num_frames; ++f) {
          const float s0 = static_cast<float>(LoadBeS16(src));
          const float s1 = static_cast<float>(LoadBeS16(src + 2u));
          src += 4u;
          for (uint32_t o = 0; o < 6u; ++o) {
            StoreBeF32(dst + o * 4u, std::fma(s1, g[o * 2u + 1u], s0 * g[o * 2u]));
          }
          dst += 24u;
        }
      }
      return true;
    }
    if (in_ch == 6u && out_ch == 2u) {
      for (uint32_t f = 0; f < num_frames; ++f) {
        const float s0 = static_cast<float>(LoadBeS16(src + 0u));
        const float s1 = static_cast<float>(LoadBeS16(src + 2u));
        const float s2 = static_cast<float>(LoadBeS16(src + 4u));
        const float s3 = static_cast<float>(LoadBeS16(src + 6u));
        const float s4 = static_cast<float>(LoadBeS16(src + 8u));
        const float s5 = static_cast<float>(LoadBeS16(src + 10u));
        src += 12u;
        float o0 = std::fma(s5, g[5], std::fma(s4, g[4], std::fma(s3, g[3],
                   std::fma(s2, g[2], std::fma(s1, g[1], s0 * g[0])))));
        float o1 = std::fma(s5, g[11], std::fma(s4, g[10], std::fma(s3, g[9],
                   std::fma(s2, g[8], std::fma(s1, g[7], s0 * g[6])))));
        if (accumulate != 0u) {
          o0 += LoadBeF32(dst);
          o1 += LoadBeF32(dst + 4u);
        }
        StoreBeF32(dst, o0);
        StoreBeF32(dst + 4u, o1);
        dst += 8u;
      }
      return true;
    }
  }

  // Linear gain ramp path (exact per-frame recurrence g[k] += d[k]).
  float d[36]{};
  if (delta_ea != 0u) {
    const uint8_t* delta_ptr = base + delta_ea;
    for (uint32_t k = 0; k < matrix_elems; ++k) {
      d[k] = LoadBeF32(delta_ptr + k * 4u) * scale;
    }
  }
  float s[6];
  for (uint32_t f = 0; f < num_frames; ++f) {
    for (uint32_t i = 0; i < in_ch; ++i) {
      s[i] = static_cast<float>(LoadBeS16(src + i * 2u));
    }
    src += in_ch * 2u;
    for (uint32_t o = 0; o < out_ch; ++o) {
      const float* row = g + o * in_ch;
      float acc = s[0] * row[0];
      for (uint32_t i = 1; i < in_ch; ++i) {
        acc = std::fma(s[i], row[i], acc);
      }
      if (accumulate != 0u) acc += LoadBeF32(dst);
      StoreBeF32(dst, acc);
      dst += 4u;
    }
    if (delta_ea != 0u) {
      for (uint32_t k = 0; k < matrix_elems; ++k) g[k] += d[k];
    }
  }
  return true;
}

// Native ARM64 fast path for specialized RwAudioCore Dac Float32 -> Float32 mixers:
// sub_826D5B08 (2->6), sub_826D5DF0 (6->2), sub_826D5930 (1->6), sub_826D5828 (1->2).
bool FastRwAudioMixF32Fixed(uint32_t param_ea,
                            uint8_t* base,
                            uint32_t in_ch,
                            uint32_t out_ch) noexcept {
  if (!base || in_ch == 0u || in_ch > 6u || out_ch == 0u || out_ch > 6u ||
      !ValidGuestAudioRange(param_ea, 36u)) {
    return false;
  }
  const uint8_t* p = base + param_ea;
  const uint32_t src_ea = LoadBeU32(p + 0);
  const uint32_t dst_ea = LoadBeU32(p + 4);
  const uint32_t gain_ea = LoadBeU32(p + 8);
  const uint32_t delta_ea = LoadBeU32(p + 12);
  const uint32_t total_samples = LoadBeU32(p + 20);
  const uint32_t accumulate = LoadBeU32(p + 32);

  if (total_samples == 0u) return true;
  const uint32_t num_frames = ((total_samples - 1u) / in_ch) + 1u;
  if (num_frames > 4096u) return false;

  const uint32_t matrix_elems = in_ch * out_ch;
  if (!ValidGuestAudioRange(src_ea, static_cast<uint64_t>(num_frames) * in_ch * 4u) ||
      !ValidGuestAudioRange(dst_ea, static_cast<uint64_t>(num_frames) * out_ch * 4u) ||
      !ValidGuestAudioRange(gain_ea, static_cast<uint64_t>(matrix_elems) * 4u)) {
    return false;
  }
  if (delta_ea != 0u &&
      !ValidGuestAudioRange(delta_ea, static_cast<uint64_t>(matrix_elems) * 4u)) {
    return false;
  }

  float g[36];
  const uint8_t* gain_ptr = base + gain_ea;
  for (uint32_t k = 0; k < matrix_elems; ++k) {
    g[k] = LoadBeF32(gain_ptr + k * 4u);
  }

  const uint8_t* src = base + src_ea;
  uint8_t* dst = base + dst_ea;

  if (delta_ea == 0u) {
    if (in_ch == 1u && out_ch == 2u) {
      const float g0 = g[0], g1 = g[1];
      if (accumulate != 0u) {
        for (uint32_t f = 0; f < num_frames; ++f) {
          const float s0 = LoadBeF32(src);
          src += 4u;
          StoreBeF32(dst, std::fma(s0, g0, LoadBeF32(dst)));
          StoreBeF32(dst + 4u, std::fma(s0, g1, LoadBeF32(dst + 4u)));
          dst += 8u;
        }
      } else {
        for (uint32_t f = 0; f < num_frames; ++f) {
          const float s0 = LoadBeF32(src);
          src += 4u;
          StoreBeF32(dst, s0 * g0);
          StoreBeF32(dst + 4u, s0 * g1);
          dst += 8u;
        }
      }
      return true;
    }
    if (in_ch == 1u && out_ch == 6u) {
      const float g0 = g[0], g1 = g[1], g2 = g[2], g3 = g[3], g4 = g[4], g5 = g[5];
      if (accumulate != 0u) {
        for (uint32_t f = 0; f < num_frames; ++f) {
          const float s0 = LoadBeF32(src);
          src += 4u;
          StoreBeF32(dst + 0u, std::fma(s0, g0, LoadBeF32(dst + 0u)));
          StoreBeF32(dst + 4u, std::fma(s0, g1, LoadBeF32(dst + 4u)));
          StoreBeF32(dst + 8u, std::fma(s0, g2, LoadBeF32(dst + 8u)));
          StoreBeF32(dst + 12u, std::fma(s0, g3, LoadBeF32(dst + 12u)));
          StoreBeF32(dst + 16u, std::fma(s0, g4, LoadBeF32(dst + 16u)));
          StoreBeF32(dst + 20u, std::fma(s0, g5, LoadBeF32(dst + 20u)));
          dst += 24u;
        }
      } else {
        for (uint32_t f = 0; f < num_frames; ++f) {
          const float s0 = LoadBeF32(src);
          src += 4u;
          StoreBeF32(dst + 0u, s0 * g0);
          StoreBeF32(dst + 4u, s0 * g1);
          StoreBeF32(dst + 8u, s0 * g2);
          StoreBeF32(dst + 12u, s0 * g3);
          StoreBeF32(dst + 16u, s0 * g4);
          StoreBeF32(dst + 20u, s0 * g5);
          dst += 24u;
        }
      }
      return true;
    }
    if (in_ch == 2u && out_ch == 6u) {
      if (accumulate != 0u) {
        for (uint32_t f = 0; f < num_frames; ++f) {
          const float s0 = LoadBeF32(src);
          const float s1 = LoadBeF32(src + 4u);
          src += 8u;
          for (uint32_t o = 0; o < 6u; ++o) {
            const float v = std::fma(s1, g[o * 2u + 1u], s0 * g[o * 2u]);
            StoreBeF32(dst + o * 4u, LoadBeF32(dst + o * 4u) + v);
          }
          dst += 24u;
        }
      } else {
        for (uint32_t f = 0; f < num_frames; ++f) {
          const float s0 = LoadBeF32(src);
          const float s1 = LoadBeF32(src + 4u);
          src += 8u;
          for (uint32_t o = 0; o < 6u; ++o) {
            StoreBeF32(dst + o * 4u, std::fma(s1, g[o * 2u + 1u], s0 * g[o * 2u]));
          }
          dst += 24u;
        }
      }
      return true;
    }
    if (in_ch == 6u && out_ch == 2u) {
      for (uint32_t f = 0; f < num_frames; ++f) {
        const float s0 = LoadBeF32(src + 0u);
        const float s1 = LoadBeF32(src + 4u);
        const float s2 = LoadBeF32(src + 8u);
        const float s3 = LoadBeF32(src + 12u);
        const float s4 = LoadBeF32(src + 16u);
        const float s5 = LoadBeF32(src + 20u);
        src += 24u;
        float o0 = std::fma(s5, g[5], std::fma(s4, g[4], std::fma(s3, g[3],
                   std::fma(s2, g[2], std::fma(s1, g[1], s0 * g[0])))));
        float o1 = std::fma(s5, g[11], std::fma(s4, g[10], std::fma(s3, g[9],
                   std::fma(s2, g[8], std::fma(s1, g[7], s0 * g[6])))));
        if (accumulate != 0u) {
          o0 += LoadBeF32(dst);
          o1 += LoadBeF32(dst + 4u);
        }
        StoreBeF32(dst, o0);
        StoreBeF32(dst + 4u, o1);
        dst += 8u;
      }
      return true;
    }
  }

  float d[36]{};
  if (delta_ea != 0u) {
    const uint8_t* delta_ptr = base + delta_ea;
    for (uint32_t k = 0; k < matrix_elems; ++k) {
      d[k] = LoadBeF32(delta_ptr + k * 4u);
    }
  }
  float s[6];
  for (uint32_t f = 0; f < num_frames; ++f) {
    for (uint32_t i = 0; i < in_ch; ++i) {
      s[i] = LoadBeF32(src + i * 4u);
    }
    src += in_ch * 4u;
    for (uint32_t o = 0; o < out_ch; ++o) {
      const float* row = g + o * in_ch;
      float acc = s[0] * row[0];
      for (uint32_t i = 1; i < in_ch; ++i) {
        acc = std::fma(s[i], row[i], acc);
      }
      if (accumulate != 0u) acc += LoadBeF32(dst);
      StoreBeF32(dst, acc);
      dst += 4u;
    }
    if (delta_ea != 0u) {
      for (uint32_t k = 0; k < matrix_elems; ++k) g[k] += d[k];
    }
  }
  return true;
}

// Native ARM64 fast path for general RwAudioCore Dac Float32 -> Float32 mixer (sub_826D5670).
bool FastRwAudioMixF32(uint32_t param_ea, uint8_t* base) noexcept {
  if (!base || !ValidGuestAudioRange(param_ea, 40u)) return false;
  const uint8_t* p = base + param_ea;
  const uint32_t src_ea = LoadBeU32(p + 0);
  const uint32_t dst_ea = LoadBeU32(p + 4);
  const uint32_t gain_ea = LoadBeU32(p + 8);
  const uint32_t delta_ea = LoadBeU32(p + 12);
  const uint32_t total_samples = LoadBeU32(p + 20);
  uint32_t in_ch = LoadBeU32(p + 24);
  uint32_t out_ch = LoadBeU32(p + 28);
  const uint32_t accumulate = LoadBeU32(p + 32);
  const uint32_t mono_flag = LoadBeU32(p + 36);

  if (mono_flag != 0u) {
    in_ch = 1u;
    out_ch = 1u;
  }
  if (in_ch == 0u || in_ch > 8u || out_ch > 8u) return false;
  const uint32_t num_frames = total_samples / in_ch;
  if (num_frames == 0u || out_ch == 0u) return true;
  if (num_frames > 4096u) return false;

  const uint32_t matrix_elems = in_ch * out_ch;
  if (!ValidGuestAudioRange(src_ea, static_cast<uint64_t>(num_frames) * in_ch * 4u) ||
      !ValidGuestAudioRange(dst_ea, static_cast<uint64_t>(num_frames) * out_ch * 4u) ||
      !ValidGuestAudioRange(gain_ea, static_cast<uint64_t>(matrix_elems) * 4u)) {
    return false;
  }
  if (delta_ea != 0u &&
      !ValidGuestAudioRange(delta_ea, static_cast<uint64_t>(matrix_elems) * 4u)) {
    return false;
  }

  float g[64];
  const uint8_t* gain_ptr = base + gain_ea;
  for (uint32_t k = 0; k < matrix_elems; ++k) {
    g[k] = LoadBeF32(gain_ptr + k * 4u);
  }

  const uint8_t* src = base + src_ea;
  uint8_t* dst = base + dst_ea;

  if (delta_ea == 0u) {
    float s[8];
    for (uint32_t f = 0; f < num_frames; ++f) {
      for (uint32_t i = 0; i < in_ch; ++i) s[i] = LoadBeF32(src + i * 4u);
      src += in_ch * 4u;
      for (uint32_t o = 0; o < out_ch; ++o) {
        const float* row = g + o * in_ch;
        float acc = s[0] * row[0];
        for (uint32_t i = 1; i < in_ch; ++i) acc = std::fma(s[i], row[i], acc);
        if (accumulate != 0u) acc += LoadBeF32(dst);
        StoreBeF32(dst, acc);
        dst += 4u;
      }
    }
    return true;
  }

  float d[64];
  const uint8_t* delta_ptr = base + delta_ea;
  for (uint32_t k = 0; k < matrix_elems; ++k) {
    d[k] = LoadBeF32(delta_ptr + k * 4u);
  }
  float s[8];
  for (uint32_t f = 0; f < num_frames; ++f) {
    const float ff = static_cast<float>(f);
    for (uint32_t i = 0; i < in_ch; ++i) s[i] = LoadBeF32(src + i * 4u);
    src += in_ch * 4u;
    for (uint32_t o = 0; o < out_ch; ++o) {
      const uint32_t base_k = o * in_ch;
      float acc = s[0] * std::fma(d[base_k], ff, g[base_k]);
      for (uint32_t i = 1; i < in_ch; ++i) {
        acc = std::fma(s[i], std::fma(d[base_k + i], ff, g[base_k + i]), acc);
      }
      if (accumulate != 0u) acc += LoadBeF32(dst);
      StoreBeF32(dst, acc);
      dst += 4u;
    }
  }
  return true;
}

// Native ARM64 fast path for general N-channel Chamberlin SVF filter (sub_826DCD58).
bool FastRwAudioSvfFilterGeneral(uint32_t param_ea, uint8_t* base) noexcept {
  if (!base || !ValidGuestAudioRange(param_ea, 36u)) return false;
  const uint8_t* p = base + param_ea;
  const uint32_t src_ea = LoadBeU32(p + 0);
  const uint32_t dst_ea = LoadBeU32(p + 4);
  const uint32_t low_ea = LoadBeU32(p + 8);
  const uint32_t band_ea = LoadBeU32(p + 12);
  const uint32_t total_samples = LoadBeU32(p + 16);
  const uint32_t num_ch = LoadBeU32(p + 20);
  const uint32_t mode = LoadBeU32(p + 24);
  const float f_coef = LoadBeF32(p + 28);
  const float q_coef = LoadBeF32(p + 32);

  if (num_ch == 0u || num_ch > 8u) return false;
  const uint32_t num_frames = total_samples / num_ch;
  if (num_frames == 0u) return true;
  if (num_frames > 4096u) return false;

  const uint64_t ch_bytes = static_cast<uint64_t>(num_ch) * 4u;
  const uint64_t data_bytes = static_cast<uint64_t>(num_frames) * ch_bytes;
  if (!ValidGuestAudioRange(low_ea, ch_bytes) ||
      !ValidGuestAudioRange(band_ea, ch_bytes) ||
      !ValidGuestAudioRange(src_ea, data_bytes) ||
      !ValidGuestAudioRange(dst_ea, data_bytes)) {
    return false;
  }

  uint8_t* low_ptr = base + low_ea;
  uint8_t* band_ptr = base + band_ea;
  float low[8], band[8];
  for (uint32_t c = 0; c < num_ch; ++c) {
    low[c] = LoadBeF32(low_ptr + c * 4u);
    band[c] = LoadBeF32(band_ptr + c * 4u);
  }

  const uint8_t* src = base + src_ea;
  uint8_t* dst = base + dst_ea;

  if (mode == 0u) {
    for (uint32_t f = 0; f < num_frames; ++f) {
      for (uint32_t c = 0; c < num_ch; ++c) {
        const float in = LoadBeF32(src);
        src += 4u;
        const float high = (in - low[c]) - q_coef * band[c];
        band[c] = std::fma(high, f_coef, band[c]);
        low[c] = std::fma(band[c], f_coef, low[c]);
        StoreBeF32(dst, low[c]);
        dst += 4u;
      }
    }
  } else if (mode == 1u) {
    for (uint32_t f = 0; f < num_frames; ++f) {
      for (uint32_t c = 0; c < num_ch; ++c) {
        const float in = LoadBeF32(src);
        src += 4u;
        const float high = (in - low[c]) - q_coef * band[c];
        band[c] = std::fma(high, f_coef, band[c]);
        low[c] = std::fma(band[c], f_coef, low[c]);
        StoreBeF32(dst, band[c]);
        dst += 4u;
      }
    }
  } else if (mode == 2u) {
    for (uint32_t f = 0; f < num_frames; ++f) {
      for (uint32_t c = 0; c < num_ch; ++c) {
        const float in = LoadBeF32(src);
        src += 4u;
        const float high = (in - low[c]) - q_coef * band[c];
        band[c] = std::fma(high, f_coef, band[c]);
        low[c] = std::fma(band[c], f_coef, low[c]);
        StoreBeF32(dst, high);
        dst += 4u;
      }
    }
  } else {
    for (uint32_t f = 0; f < num_frames; ++f) {
      for (uint32_t c = 0; c < num_ch; ++c) {
        const float in = LoadBeF32(src);
        src += 4u;
        const float high = (in - low[c]) - q_coef * band[c];
        band[c] = std::fma(high, f_coef, band[c]);
        low[c] = std::fma(band[c], f_coef, low[c]);
        StoreBeF32(dst, low[c] + high);
        dst += 4u;
      }
    }
  }

  for (uint32_t c = 0; c < num_ch; ++c) {
    StoreBeF32(low_ptr + c * 4u, low[c]);
    StoreBeF32(band_ptr + c * 4u, band[c]);
  }
  return true;
}

}  // namespace dantes
#endif

namespace rex {

// --- ReXApp ---

ReXApp::~ReXApp() = default;

ReXApp::ReXApp(ui::WindowedAppContext& ctx, std::string_view name, PPCImageInfo ppc_info,
               std::string_view usage)
    : WindowedApp(ctx, name, usage), ppc_info_(ppc_info) {}

std::unique_ptr<ui::ImGuiDialog> ReXApp::CreateAchievementsOverlay() {
  if (!runtime_ || !runtime_->kernel_state() || !imgui_drawer_ || !immediate_drawer_) {
    return nullptr;
  }
  return std::make_unique<ui::AchievementsOverlayDialog>(
      imgui_drawer_.get(), immediate_drawer_.get(), runtime_.get(), &achievements());
}

std::unique_ptr<ui::AchievementNotificationDialog> ReXApp::CreateAchievementNotificationDialog() {
  if (!imgui_drawer_ || !immediate_drawer_ || !runtime_) {
    return nullptr;
  }
  return std::make_unique<ui::AchievementToastDialog>(imgui_drawer_.get(), immediate_drawer_.get(),
                                                      runtime_.get());
}

system::AchievementManager& ReXApp::achievements() const {
  assert_not_null(runtime_);
  assert_not_null(runtime_->kernel_state());
  return runtime_->kernel_state()->achievements();
}

bool ReXApp::OnInitialize() {
  if (!SetupEnvironment())
    return false;
  if (!SetupPresentation())
    return false;

  auto paths = OnFinalizePaths(resolved_defaults_, MakeResumeCallback());
  if (!paths) {
    // Async: consumer will invoke resume when ready. OnInitialize returns
    // true so the event loop keeps pumping (wizard dialogs render).
    return true;
  }

  if (!ConstructRuntime(*paths))
    return false;
  LaunchModule();
  return true;
}

bool ReXApp::SetupEnvironment() {
  auto exe_dir = rex::filesystem::GetExecutableFolder();

  std::filesystem::path game_dir;
  std::string game_data_cvar = REXCVAR_GET(game_data_root);
  if (!game_data_cvar.empty()) {
    game_dir = game_data_cvar;
  }

  // User data: cvar override, or platform user directory
  std::filesystem::path user_dir;
  std::string user_data_cvar = REXCVAR_GET(user_data_root);
  if (!user_data_cvar.empty()) {
    user_dir = user_data_cvar;
  } else {
    user_dir = rex::filesystem::GetUserFolder() / GetName();
  }

  // Update data: cvar override, or empty (opt-in)
  std::filesystem::path update_dir;
  std::string update_data_cvar = REXCVAR_GET(update_data_root);
  if (!update_data_cvar.empty()) {
    update_dir = update_data_cvar;
  }

  // Cache: cvar override, or user_dir/cache
  std::filesystem::path cache_dir;
  std::string cache_root_cvar = REXCVAR_GET(cache_root);
  if (!cache_root_cvar.empty()) {
    cache_dir = cache_root_cvar;
  } else {
    cache_dir = user_dir / "cache";
  }

  std::filesystem::path metadata_dir;
  std::string metadata_root_cvar = REXCVAR_GET(metadata_root);
  if (!metadata_root_cvar.empty()) {
    metadata_dir = metadata_root_cvar;
  }

  PathConfig path_config{game_dir,  user_dir,     update_dir,
                         cache_dir, metadata_dir, exe_dir / (std::string(GetName()) + ".toml")};
  OnConfigurePaths(path_config);
  game_data_root_ = path_config.game_data_root;
  user_data_root_ = path_config.user_data_root;
  update_data_root_ = path_config.update_data_root;
  cache_root_ = path_config.cache_root;
  metadata_root_ = path_config.metadata_root;
  config_path_ = path_config.config_path;
  resolved_defaults_ = std::move(path_config);

  // Load config FIRST so log cvars have final values.
  // On Android, dantes_main_android.cpp already loaded the authoritative TOML from
  // DANTES_CONFIG_DIR and applied graphics/logging overrides before OnInitialize();
  // skip reloading here so stale/default TOML values cannot overwrite them.
#if !defined(__ANDROID__)
  if (std::filesystem::exists(config_path_))
    rex::cvar::LoadConfig(config_path_);
#endif

  // Late-phase logging
  std::string log_file_cvar = REXCVAR_GET(log_file);
  std::string log_level_str = REXCVAR_GET(log_level);
  if (REXCVAR_GET(log_verbose) && log_level_str == "info")
    log_level_str = "trace";

  auto category_levels = rex::ParseCategoryLevelsFromConfig(config_path_);
  auto log_config = rex::BuildLogConfig(log_file_cvar.empty() ? nullptr : log_file_cvar.c_str(),
                                        log_level_str, category_levels);
  if (log_level_str == "off") {
    log_config.default_level = spdlog::level::off;
    log_config.log_file = nullptr;
    log_config.log_dir.clear();
    log_config.app_name.clear();
  } else if (log_file_cvar.empty()) {
    log_config.app_name = std::string(GetName());
#if defined(__ANDROID__)
    auto logs_dir = user_data_root_.empty()
                        ? (std::filesystem::path("/storage/emulated/0/Android/data/com.dantesinferno.game/files") / "logs")
                        : (user_data_root_ / "logs");
    std::error_code ec;
    std::filesystem::create_directories(logs_dir, ec);
    log_config.log_dir = logs_dir.string();
#else
    log_config.log_dir = (exe_dir / "logs").string();
#endif
  }

  try {
    rex::InitLogging(log_config);
  } catch (const std::exception& e) {
    log_config.log_file = nullptr;
    log_config.app_name.clear();
    log_config.log_dir.clear();
    log_config.log_to_console = true;
    try {
      rex::InitLogging(log_config);
    } catch (...) {}
  }
  rex::RegisterLogLevelCallback();

  if (log_level_str == "off") {
    rex::SetAllLevels(spdlog::level::off);
  } else {
    log_sink_ = std::make_shared<rex::LogCaptureSink>();
    rex::AddSink(log_sink_);
  }

  OnPostInitLogging();

  if (std::filesystem::exists(config_path_))
    REXLOG_DEBUG("Loaded config: {}", config_path_.filename().string());

  REXLOG_DEBUG("{} starting", GetName());
  if (!game_data_root_.empty()) {
    REXLOG_DEBUG("  Game directory: {}", game_data_root_.string());
  }
  if (!user_data_root_.empty()) {
    REXLOG_DEBUG("  User data:      {}", user_data_root_.string());
  }
  if (!update_data_root_.empty()) {
    REXLOG_DEBUG("  Update data:    {}", update_data_root_.string());
  }
  REXLOG_DEBUG("  Cache root:     {}", cache_root_.string());
  if (!metadata_root_.empty()) {
    REXLOG_DEBUG("  Metadata root:  {}", metadata_root_.string());
  }

  return true;
}

bool ReXApp::ConstructRuntime(const PathConfig& paths) {
  if (paths.game_data_root.empty()) {
    auto msg = std::string("--game_data_root was not provided.");
    REXLOG_ERROR("{}", msg);
    rex::ShowSimpleMessageBox(rex::SimpleMessageBoxType::Error, msg);
    return false;
  }
  if (!std::filesystem::is_directory(paths.game_data_root)) {
    auto msg = fmt::format("--game_data_root does not exist: {}", paths.game_data_root.string());
    REXLOG_ERROR("{}", msg);
    rex::ShowSimpleMessageBox(rex::SimpleMessageBoxType::Error, msg);
    return false;
  }

#if defined(__ANDROID__)
  std::string archive_error;
  if (!dantes::CheckBootArchives(paths.game_data_root, archive_error)) {
    dantes::SetLastBootError(archive_error);
    return false;
  }
#endif
  game_data_root_ = paths.game_data_root;
  user_data_root_ = paths.user_data_root;
  update_data_root_ = paths.update_data_root;
  cache_root_ = paths.cache_root;
  metadata_root_ = paths.metadata_root;

  runtime_ =
      std::make_unique<rex::Runtime>(paths.game_data_root, paths.user_data_root,
                                     paths.update_data_root, paths.cache_root, paths.metadata_root);
  runtime_->set_app_context(&app_context());

  // Window and ImGui drawer already exist from SetupPresentation; publish them
  // to the runtime before Setup so hooks and native rendering see them.
  if (window_) {
    runtime_->set_display_window(window_.get());
  }
  if (imgui_drawer_) {
    runtime_->set_imgui_drawer(imgui_drawer_.get());
  }

  auto status = runtime_->Setup(ppc_info_, std::move(config_));
  if (XFAILED(status)) {
    REXLOG_ERROR("Runtime setup failed: {:08X}", status);
    return false;
  }

  if (window_ && runtime_->input_system()) {
    static_cast<rex::input::InputSystem*>(runtime_->input_system())->AttachWindow(window_.get());
  }

  if (ppc_info_.register_modules) {
    ppc_info_.register_modules(runtime_->kernel_state());
  }

  if (imgui_drawer_) {
    auto* input_sys = static_cast<rex::input::InputSystem*>(runtime_->input_system());
    if (input_sys) {
      input_sys->SetActiveCallback([this]() {
        if (!debug_overlay_ && !console_overlay_ && !settings_overlay_ && !achievements_overlay_)
          return true;
        return !imgui_drawer_->GetIO().WantCaptureMouse;
      });
    }
  }

  std::string xex_image = "game:\\default.xex";
  OnLoadXexImage(xex_image);

  // Mirrors the game:\ / d:\ -> game_data_root mapping in Runtime::SetupVfs.
  {
    constexpr std::string_view kGameDevice = "game:\\";
    constexpr std::string_view kDDevice = "d:\\";
    std::string_view tail = xex_image;
    if (tail.starts_with(kGameDevice)) {
      tail.remove_prefix(kGameDevice.size());
    } else if (tail.starts_with(kDDevice)) {
      tail.remove_prefix(kDDevice.size());
    }
    std::string host_tail{tail};
    std::replace(host_tail.begin(), host_tail.end(), '\\', '/');
    auto xex_host = paths.game_data_root / host_tail;
    if (!std::filesystem::is_regular_file(xex_host)) {
#if defined(__ANDROID__)
      // Case-insensitive match (e.g. DEFAULT.XEX / Default.xex on case-sensitive Linux/Android FS).
      auto ci_xex = dantes::FindDefaultXex(paths.game_data_root);
      if (!ci_xex.empty()) {
        xex_host = ci_xex;
        xex_image = std::string("game:\\") + ci_xex.filename().string();
        dantes::WriteBootDiagnosticLine("Matched case-insensitive XEX: " + xex_host.string());
      }
#endif
    }
    if (!std::filesystem::is_regular_file(xex_host)) {
      auto msg = fmt::format("Entrypoint XEX not found: {}", xex_host.string());
      REXLOG_ERROR("{}", msg);
#if defined(__ANDROID__)
      dantes::SetLastBootError(msg);
#endif
      rex::ShowSimpleMessageBox(rex::SimpleMessageBoxType::Error, msg);
      return false;
    }
  }

  status = runtime_->LoadXexImage(xex_image);
  if (XFAILED(status)) {
    auto msg = fmt::format("Failed to load XEX ({}): {:08X}", xex_image, status);
    REXLOG_ERROR("{}", msg);
#if defined(__ANDROID__)
    dantes::SetLastBootError(msg);
#endif
    rex::ShowSimpleMessageBox(rex::SimpleMessageBoxType::Error, msg);
    return false;
  }
#if defined(__ANDROID__)
  dantes::WriteBootDiagnosticLine("LoadXexImage: OK (" + xex_image + ")");
#endif

  OnPostLoadXexImage();

  if (ppc_info_.rexcrt_heap) {
    if (!rex::kernel::crt::InitHeap(REXCVAR_GET(rexcrt_heap_size_mb), runtime_->memory())) {
      REXLOG_ERROR("Failed to initialize rexcrt heap");
      return false;
    }
  }

  OnPostSetup();

  return true;
}

bool ReXApp::SetupPresentation() {
  config_.gpu_plugin = REXCVAR_GET(gpu_plugin);
#if defined(__ANDROID__)
  if (config_.gpu_plugin.empty()) {
    config_.gpu_plugin = "xenos";
  }
#endif
  config_.audio_factory = REX_AUDIO_BACKEND(rex::audio::sdl::SDLAudioSystem);
  config_.input_factory = REX_INPUT_BACKEND(rex::input::CreateDefaultInputSystem);
  config_.kernel_init = rex::kernel::InitializeKernel;

  OnPreSetup(config_);

  if (!config_.graphics && !config_.gpu_plugin.empty()) {
#if defined(__ANDROID__)
    bool post_gpu_config_applied = false;
    void* handle = dlopen("librexgpu-xenosrd.so", RTLD_NOW);
    if (!handle) {
      handle = dlopen("librexgpu-xenosd.so", RTLD_NOW);
    }
    if (!handle) {
      handle = dlopen("librexgpu-xenos.so", RTLD_NOW);
    }
    if (handle) {
      // Patch librexgpu-xenosrd.so GOT slots (notify_all/one, Wait/WaitMultiple; MaybeYield left unhooked).
      dl_iterate_phdr(DlIteratePatchGpuCallback, nullptr);
      // Re-apply all GPU plugin cvars now that librexgpu-xenosrd.so has registered them.
      dantes::ApplyPostGpuPluginConfig();
      post_gpu_config_applied = true;
      auto abi_fn = reinterpret_cast<rex::system::GpuAbiVersionFn>(
          dlsym(handle, rex::system::kGpuAbiVersionSymbol));
      auto create_fn = reinterpret_cast<rex::system::GpuCreateFn>(
          dlsym(handle, rex::system::kGpuCreateSymbol));
      if (abi_fn && create_fn) {
        rex::system::GpuCreateInfo info{};
        info.struct_size = sizeof(rex::system::GpuCreateInfo);
        info.backend = "vulkan";
        config_.graphics = std::unique_ptr<rex::system::IGraphicsSystem>(
            create_fn(rex::system::kGpuPluginAbiVersion, &info));
        REXLOG_INFO("Android: Successfully loaded GPU plugin (xenos/vulkan) via dlopen");
      }
    }
    if (!config_.graphics) {
      config_.graphics = rex::system::LoadGpuPlugin(config_.gpu_plugin);
      if (config_.graphics && !post_gpu_config_applied) {
        dl_iterate_phdr(DlIteratePatchGpuCallback, nullptr);
        dantes::ApplyPostGpuPluginConfig();
        post_gpu_config_applied = true;
      }
    }
#else
    config_.graphics = rex::system::LoadGpuPlugin(config_.gpu_plugin);
#endif
    if (!config_.graphics) {
      // Fatal by design: no silent headless fallback.
      auto msg =
          fmt::format("Failed to load GPU plugin '{}'. See log for details.", config_.gpu_plugin);
      REXLOG_ERROR("{}", msg);
      rex::ShowSimpleMessageBox(rex::SimpleMessageBoxType::Error, msg);
      return false;
    }
  }

  if (config_.graphics) {
    X_STATUS status = config_.graphics->SetupPresentation(&app_context());
    if (XFAILED(status)) {
      std::string detail;
#if defined(__ANDROID__)
      if (g_vk_device_create_attempts.load(std::memory_order_relaxed) == 0u) {
        detail = ProbeVulkanInstanceFailureDiagnostic();
        dantes::WriteBootDiagnosticLine("VulkanInstance probe FAILED: " + detail);
      } else {
        std::lock_guard<std::mutex> lk(g_vk_create_dev_mutex);
        detail = g_vk_last_init_detail;
      }
#endif
      auto msg = fmt::format(
          "Vulkan GPU initialization failed (status 0x{:08X}){}{}. Your GPU driver may lack a "
          "required Vulkan feature or Turnip driver is incompatible — try switching GPU driver or "
          "enabling Safe Compatibility Mode in Settings.",
          static_cast<uint32_t>(status), detail.empty() ? "" : " — ", detail);
      REXLOG_ERROR("Graphics presentation setup failed: {:08X} ({})", status, detail);
#if defined(__ANDROID__)
      dantes::SetLastBootError(msg);
#endif
      return false;
    }
#if defined(__ANDROID__)
    InitPersistentVkPipelineCache(config_.graphics->provider(), cache_root_);
#endif
  }

  // Presentation window size for fullscreen mobile display (standard 1280x720)
  int32_t desired_w = 1280;
  int32_t desired_h = 720;
  if (REXCVAR_GET(window_width) >= 1280 && REXCVAR_GET(window_height) >= 720) {
    desired_w = REXCVAR_GET(window_width);
    desired_h = REXCVAR_GET(window_height);
  }
  REXLOG_INFO("Creating presentation window with resolution {}x{}", desired_w, desired_h);

  // Create window
  window_ = rex::ui::Window::Create(app_context(), GetName(), desired_w, desired_h);
  if (!window_) {
    REXLOG_ERROR("Failed to create window");
    return false;
  }

  // Set window title with SDK build stamp
  std::string title = std::string(GetName()) + " " + REXGLUE_BUILD_TITLE;
  window_->SetTitle(title);

  window_->AddListener(this);
  window_->AddInputListener(this, 0);

  if (REXCVAR_GET(fullscreen)) {
    window_->SetFullscreen(true);
  }
  rex::cvar::RegisterChangeCallback("fullscreen", [this](std::string_view, std::string_view value) {
    if (window_) {
      window_->SetFullscreen(rex::string::from_string<bool>(value, false));
    }
  });
  window_->Open();

  auto* graphics_system = config_.graphics.get();
#if defined(DANTESINFERNO_NATIVE_RENDERER)
  const bool native_dante_renderer = (rex::cvar::Query<std::string>("renderer") == "dante");
#else
  const bool native_dante_renderer = false;
#endif
  if (graphics_system && graphics_system->presenter() && !native_dante_renderer) {
    // SDK mode: the emulated-Xenos presenter drives the overlays.
    auto* presenter = graphics_system->presenter();
    auto* provider = graphics_system->provider();
    if (provider) {
      immediate_drawer_ = provider->CreateImmediateDrawer();
      if (immediate_drawer_) {
        immediate_drawer_->SetPresenter(presenter);
        SetupOverlays(presenter, immediate_drawer_.get());
      }
    }
    window_->SetPresenter(presenter);
#if defined(__ANDROID__)
    {
      std::lock_guard<std::mutex> lk(g_surface_lifecycle_mutex);
      g_active_window = window_.get();
      g_active_presenter = presenter;
      g_surface_attached.store(true, std::memory_order_release);
    }
#endif
  } else if (native_dante_renderer) {
    // Native DiligentCore renderer owns the Android ANativeWindow exclusively:
    // never attach Xenos's VulkanPresenter to window_, avoiding VK_ERROR_NATIVE_WINDOW_IN_USE_KHR.
    window_->SetPresenter(nullptr);
#if defined(__ANDROID__)
    {
      std::lock_guard<std::mutex> lk(g_surface_lifecycle_mutex);
      g_active_window = window_.get();
      g_active_presenter = nullptr;
      g_surface_attached.store(true, std::memory_order_release);
    }
#endif
  } else if (!graphics_system) {
    // Detached mode: the app brings its own renderer and drives its own paint
    // loop. ReXApp owns the returned drawer via immediate_drawer_.
    immediate_drawer_ = OnCreateImmediateDrawer();
    if (immediate_drawer_) {
      SetupOverlays(/*presenter=*/nullptr, immediate_drawer_.get());
      // No window_->SetPresenter, no drawer SetPresenter: the app owns the
      // surface and the present cadence.
    }
  }

  return true;
}

void ReXApp::SetupOverlays(rex::ui::Presenter* presenter, rex::ui::ImmediateDrawer* drawer) {
  imgui_drawer_ = std::make_unique<rex::ui::ImGuiDrawer>(
      window_.get(), 64, [this](ImFontAtlas* atlas) { OnConfigureFonts(atlas); },
      [this](ImGuiStyle& imgui_style, rex::ui::Style& ui_style) {
        OnConfigureStyle(imgui_style, ui_style);
      });
  // presenter is nullptr in detached mode; ImGuiDrawer tolerates that and the
  // gated eager font upload in SetImmediateDrawer is skipped (font uploads
  // lazily on the first Draw instead).
  imgui_drawer_->SetPresenterAndImmediateDrawer(presenter, drawer);
  rex::ui::RegisterBind("bind_debug_overlay", "F3", "Toggle debug overlay", [this] {
    if (debug_overlay_) {
      debug_overlay_.reset();
    } else {
      debug_overlay_ =
          std::make_unique<ui::DebugOverlayDialog>(imgui_drawer_.get(), frame_stats_provider_);
    }
  });
  rex::ui::RegisterBind("bind_console", "Backtick", "Toggle console overlay", [this] {
    if (console_overlay_) {
      console_overlay_.reset();
    } else {
      console_overlay_ = std::make_unique<ui::ConsoleDialog>(imgui_drawer_.get(), log_sink_);
    }
  });
  rex::ui::RegisterBind("bind_settings", "F4", "Toggle settings overlay", [this] {
    if (settings_overlay_) {
      settings_overlay_.reset();
    } else {
      settings_overlay_ = std::make_unique<ui::SettingsDialog>(imgui_drawer_.get(), config_path_);
    }
  });
  rex::ui::RegisterBind("bind_achievements", "F7", "Toggle achievements overlay", [this] {
    if (achievements_overlay_) {
      achievements_overlay_.reset();
    } else {
      achievements_overlay_ = CreateAchievementsOverlay();
    }
  });

  OnCreateDialogs(imgui_drawer_.get());
}

void ReXApp::LaunchModule() {
#if defined(__ANDROID__) && defined(DANTESINFERNO_NATIVE_RENDERER)
  // Do not let game timers run several seconds ahead of the first native
  // frame on a cold cache. The SDL event loop must remain free to pump.
  if (shutting_down_.load(std::memory_order_acquire)) return;
  if (dantes::IsXenosHostRenderingDisabled() &&
      renderer::RunWhenPrecompiled([this]() {
        if (!shutting_down_.load(std::memory_order_acquire)) LaunchModule();
      })) {
    dantes::WriteBootDiagnosticLine("Native launch deferred until graphics are ready");
    return;
  }
#endif
  app_context().CallInUIThreadDeferred([this]() {
    if (shutting_down_.load(std::memory_order_acquire)) return;
#if !defined(__ANDROID__)
    // Register the achievement notification callback now that the runtime and
    // KernelState are guaranteed to exist. Done here (not OnCreateDialogs)
    // because KernelState is null during SetupPresentation.
    // On Android, keeping a permanently-attached ImGuiDialog forces ImGuiDrawer::Draw()
    // to call Presenter::RequestUIPaintFromUIThread() every tick in an unthrottled loop
    // (burning ~38% CPU on SDLThread and flooding Vulkan MAILBOX presents).
    if (!achievement_notification_) {
      achievement_notification_ =
          std::shared_ptr<ui::AchievementNotificationDialog>(CreateAchievementNotificationDialog());
    }
    if (achievement_notification_ && achievement_notification_listener_ == 0 && runtime_ &&
        runtime_->kernel_state()) {
      std::weak_ptr<ui::AchievementNotificationDialog> notification = achievement_notification_;
      achievement_notification_listener_ = achievements().RegisterNotificationCallback(
          [notification](const rex::system::AchievementEvent& event) {
            if (auto dialog = notification.lock()) {
              dialog->Push(event);
            }
          });
    }
#endif

    OnPreLaunchModule();
#if defined(__ANDROID__)
    if (!dantes::GetLastBootError().empty()) {
      __android_log_print(ANDROID_LOG_ERROR, "DantesLaunch",
                          "Aborting module launch after OnPreLaunchModule error: %s",
                          dantes::GetLastBootError().c_str());
      app_context().QuitFromUIThread();
      return;
    }
    __android_log_print(ANDROID_LOG_INFO, "DantesLaunch", "Calling runtime_->PrepareModuleLaunch()...");
#endif
    auto main_thread = runtime_->PrepareModuleLaunch();
    if (!main_thread) {
#if defined(__ANDROID__)
      __android_log_print(ANDROID_LOG_ERROR, "DantesLaunch", "PrepareModuleLaunch FAILED (null main_thread)");
      dantes::SetLastBootError("PrepareModuleLaunch failed (executable could not start).");
#endif
      REXLOG_ERROR("Failed to launch module");
      app_context().QuitFromUIThread();
      return;
    }

#if defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_INFO, "DantesLaunch", "PrepareModuleLaunch succeeded! Thread=%p. Resuming main_thread...", main_thread.get());
    dantes::WriteBootDiagnosticLine("PrepareModuleLaunch: OK");
#endif

    auto* graphics_system = runtime_->graphics_system();
#if defined(__ANDROID__)
    g_movie_graphics.store(static_cast<rex::graphics::GraphicsSystem*>(graphics_system),
                           std::memory_order_release);
#endif
    if (graphics_system && !runtime_->cache_root().empty()) {
      uint32_t title_id = runtime_->kernel_state()->title_id();
      if (title_id != 0) {
        REXLOG_INFO("Initializing shader storage for title {:08X}...", title_id);
#if defined(__ANDROID__)
        // The SDK waits synchronously for the GPU worker even for an empty cache.
        // Native has its own PSO store. After an interrupted Xenos replay allow
        // one cold start without replaying the same failing warm-up.
        if (!dantes::IsXenosHostRenderingDisabled()) {
          auto pending = runtime_->cache_root() / "xenos_preload.pending";
          std::error_code ec;
          if (std::filesystem::exists(pending, ec)) {
            std::filesystem::remove(pending, ec);
            dantes::WriteBootDiagnosticLine("Xenos: previous preload interrupted, cold retry");
          } else {
            if (auto* mark = std::fopen(pending.c_str(), "wb")) std::fclose(mark);
            dantes::WriteBootDiagnosticLine("Xenos: shader preload begin");
            graphics_system->InitializeShaderStorage(runtime_->cache_root(), title_id, true);
            std::filesystem::remove(pending, ec);
            dantes::WriteBootDiagnosticLine("Xenos: shader preload returned");
          }
        }
#else
        graphics_system->InitializeShaderStorage(runtime_->cache_root(), title_id, true);
#endif
      }
    }

    OnPostLaunchModule(main_thread.get());
#if defined(__ANDROID__)
    uint32_t previous = 0;
    const auto resume_status = main_thread->Resume(&previous);
    dantes::WriteBootDiagnosticLine(fmt::format("Guest resume status={:08X} previous={} backend={}",
        uint32_t(resume_status), previous, dantes::IsXenosHostRenderingDisabled() ? "dante" : "xenos"));
    if (resume_status != 0) {
      dantes::SetLastBootError("Guest thread could not start. See last_boot.log.");
      app_context().QuitFromUIThread();
      return;
    }
#else
    main_thread->Resume();
#endif

    module_thread_ = std::thread([this, main_thread = std::move(main_thread)]() mutable {
#if defined(__ANDROID__)
      __android_log_print(ANDROID_LOG_INFO, "DantesLaunch", "module_thread_ waiting for guest thread...");
#endif
      main_thread->Wait(0, 0, 0, nullptr);
#if defined(__ANDROID__)
      dantes::WriteBootDiagnosticLine("Guest main thread exited");
#endif
      OnGuestThreadExit(main_thread.get());
#if defined(__ANDROID__)
      __android_log_print(ANDROID_LOG_INFO, "DantesLaunch", "Guest thread exited! Requesting QuitFromUIThread...");
#endif
      REXLOG_INFO("Execution complete");
      if (!shutting_down_.load(std::memory_order_acquire)) {
        app_context().CallInUIThread([this]() { app_context().QuitFromUIThread(); });
      }
    });
  });
}

std::function<void(PathConfig)> ReXApp::MakeResumeCallback() {
  return [this](PathConfig paths) {
    if (shutting_down_.load(std::memory_order_acquire))
      return;
    if (!ConstructRuntime(std::move(paths))) {
      app_context().QuitFromUIThread();
      return;
    }
    LaunchModule();
  };
}

void ReXApp::OnKeyDown(ui::KeyEvent& e) {
  rex::ui::ProcessKeyEvent(e);
}

void ReXApp::OnClosing(ui::UIEvent& e) {
  (void)e;
  REXLOG_INFO("Window closing, shutting down...");
  shutting_down_.store(true, std::memory_order_release);
#if defined(__ANDROID__)
  dantes::FlushPersistentVkPipelineCache();
#endif
  if (runtime_ && runtime_->kernel_state()) {
    runtime_->kernel_state()->TerminateTitle();
  }
  // Hard-exit rather than run subsystem teardown, which can deadlock on a host
  // lock still held by a straggler TerminateTitle left running. Flush (not
  // ShutdownLogging, which frees loggers a straggler may still use); the OS
  // reclaims the rest.
  REXLOG_INFO("Title terminated; hard-exiting process.");
  rex::FlushLogging();
  std::_Exit(0);
}

bool ReXApp::OnCloseRequested(ui::UIEvent& e) {
  (void)e;
  return OnWindowCloseRequested();
}

void ReXApp::OnResize(ui::UISetupEvent& e) {
  (void)e;
  if (!window_) {
    return;
  }
  OnWindowPixelSizeChanged(window_->GetActualPhysicalWidth(), window_->GetActualPhysicalHeight());
  OnWindowResized(window_->GetActualLogicalWidth(), window_->GetActualLogicalHeight());
}

void ReXApp::OnDpiChanged(ui::UISetupEvent& e) {
  (void)e;
  if (!window_) {
    return;
  }
  OnDpiScaleChanged(float(window_->GetDpi()) / float(window_->GetMediumDpi()));
}

void ReXApp::OnGotFocus(ui::UISetupEvent& e) {
  (void)e;
  OnWindowFocusChanged(true);
}

void ReXApp::OnLostFocus(ui::UISetupEvent& e) {
  (void)e;
  OnWindowFocusChanged(false);
}

void ReXApp::OnMinimized(ui::UIEvent& e) {
  (void)e;
  OnWindowMinimized();
}

void ReXApp::OnRestored(ui::UIEvent& e) {
  (void)e;
  OnWindowRestored();
}

void ReXApp::OnDestroy() {
#if defined(__ANDROID__)
  dantes::FlushPersistentVkPipelineCache();
#endif
  // Notify subclass before cleanup
  OnShutdown();

  // Unregister overlay keybinds before destroying dialogs
  rex::ui::UnregisterBind("bind_debug_overlay");
  rex::ui::UnregisterBind("bind_console");
  rex::ui::UnregisterBind("bind_settings");
  rex::ui::UnregisterBind("bind_achievements");

  // ImGui cleanup (reverse of setup)
  if (achievement_notification_listener_ != 0) {
    if (runtime_ && runtime_->kernel_state()) {
      achievements().UnregisterCallback(achievement_notification_listener_);
    }
    achievement_notification_listener_ = 0;
  }
  achievement_notification_.reset();
  achievements_overlay_.reset();
  settings_overlay_.reset();
  console_overlay_.reset();
  debug_overlay_.reset();
  if (imgui_drawer_) {
    imgui_drawer_->SetPresenterAndImmediateDrawer(nullptr, nullptr);
#if defined(__ANDROID__)
    imgui_drawer_.release();
#else
    imgui_drawer_.reset();
#endif
  }
  // immediate_drawer_ was already unlinked from imgui_drawer_ above. Detach it
  // from its presenter so SDK mode runs OnLeavePresenter() before disposal; in
  // detached mode the drawer never had a presenter, so SetPresenter(nullptr) is
  // a no-op.
  if (immediate_drawer_) {
    immediate_drawer_->SetPresenter(nullptr);
#if defined(__ANDROID__)
    // On Android, VulkanImmediateDrawer resources are tied to the Vulkan driver / Scudo
    // heap allocations across shared libraries. Freeing here triggers Scudo "invalid chunk state"
    // abort during shutdown. Let OS process reclamation handle it.
    immediate_drawer_.release();
#else
    immediate_drawer_.reset();
#endif
  }
  if (runtime_) {
    runtime_->set_display_window(nullptr);
    runtime_->set_imgui_drawer(nullptr);
  }
  // Window/runtime cleanup
#if defined(__ANDROID__)
  {
    std::lock_guard<std::mutex> lk(g_surface_lifecycle_mutex);
    g_active_window = nullptr;
    g_active_presenter = nullptr;
    g_surface_attached.store(false, std::memory_order_release);
    g_surface_detach_requested.store(false, std::memory_order_release);
    g_surface_reattach_requested.store(false, std::memory_order_release);
    g_surface_lifecycle_cv.notify_all();
  }
#endif
  if (window_) {
    window_->SetPresenter(nullptr);
  }
  if (module_thread_.joinable()) {
    module_thread_.join();
  }
  if (window_) {
    window_->RemoveInputListener(this);
    window_->RemoveListener(this);
  }
#if defined(__ANDROID__)
  g_movie_graphics.store(nullptr, std::memory_order_release);
#endif
  runtime_.reset();
  window_.reset();
}

void ReXApp::SetGuestFrameStats(ui::DebugOverlayDialog::FrameStatsProvider provider) {
  frame_stats_provider_ = provider;
  if (debug_overlay_) {
    debug_overlay_->SetStatsProvider(provider);
  }
}

}  // namespace rex

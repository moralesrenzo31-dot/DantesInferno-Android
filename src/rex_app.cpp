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
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <android/log.h>
#include <android/trace.h>
#include <pthread.h>
#include <elf.h>
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_events.h>
#include <rex/ppc/context.h>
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
#include <mutex>
#include <thread>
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
void SetAdpfTargetFps(int target_fps) noexcept;
void SetAdpfPaused(bool paused) noexcept;
void FastGuestFenceSpinWaitFixed(uint32_t tracker_addr, uint32_t wait_state) noexcept;
void FastGuestBarrierSpinWaitFixed(uint32_t& spin_count) noexcept;
void FastGuestIdleSpinWaitFixed(uint32_t& spin_count) noexcept;
void SignalSdlMainLoop() noexcept;
uint64_t SnapshotSdlMainLoopEpoch() noexcept;
void WaitSdlMainLoopSince(uint64_t seen_epoch, int timeout_ms) noexcept;
}  // namespace dantes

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
  int64_t applied_target_ns = 15800000LL;
  std::atomic<int64_t> desired_target_ns{15800000LL};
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
      g_adpf.session = g_adpf.pfn_create_session(
          g_adpf.manager, g_adpf.tids, g_adpf.tid_count, target_ns);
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
      tid = g_real_pthread_gettid_np(thread);
    }

    if (tid > 0) {
      if (strstr(name, "RwAudio") != nullptr ||
          strstr(name, "Dac") != nullptr) {
        // Tier 1b: Recompiled PowerPC Audio DSP (RwAudioCore Dac, ~29% CPU in combat).
        // Keep nice -18 so audio DSP NEVER starves or underruns (0.0 underruns/s), while
        // confining it to cores 0..5 (4 LITTLE + 2 Big Cortex-A710) on >=8-core SoCs so its
        // 1.7ms bursts NEVER preempt GPU Commands or Presentation off Big cpu6 / Prime cpu7.
        int prio_res = setpriority(PRIO_PROCESS, tid, -18);
        int aff_res = -1;
        if (sysconf(_SC_NPROCESSORS_CONF) >= 8) {
          cpu_set_t cpuset;
          CPU_ZERO(&cpuset);
          for (int cpu = 0; cpu <= 5; ++cpu) {
            CPU_SET(cpu, &cpuset);
          }
          aff_res = sched_setaffinity(tid, sizeof(cpuset), &cpuset);
        }
        __android_log_print(ANDROID_LOG_INFO, "AudioPriority",
                            "Isolated audio DSP thread '%s' (tid %d): nice -18 on cpus 0..5 (res=%d, aff=%d)",
                            name, (int)tid, prio_res, aff_res);
      } else if (strstr(name, "Audio") != nullptr ||
                 strstr(name, "XMA") != nullptr ||
                 strstr(name, "OpenSL") != nullptr ||
                 strstr(name, "AAudio") != nullptr ||
                 strstr(name, "AudioTrack") != nullptr ||
                 strstr(name, "SDLAudio") != nullptr) {
        // Tier 1: Pure low-latency Audio delivery pipeline (nice -18, unconstrained).
        int prio_res = setpriority(PRIO_PROCESS, tid, -18);
        __android_log_print(ANDROID_LOG_INFO, "AudioPriority",
                            "Elevated EAS priority for audio thread '%s' (tid %d): nice -18 (res=%d)",
                            name, (int)tid, prio_res);
      } else if (strstr(name, "EARS") != nullptr) {
        // Tier 1.5: EA Audio/VP6 Movie Streamer (SCHED_OTHER EAS + nice -12, unconstrained).
        // Above Presentation/GPU/Main XThread (-8) and Android RenderThread (-10) so VP6 audio/video
        // demux never starves, while remaining strictly below pure Audio mixing/OpenSL (-18).
        int prio_res = setpriority(PRIO_PROCESS, tid, -12);
        __android_log_print(ANDROID_LOG_INFO, "AudioPriority",
                            "Elevated EAS priority for EARS streamer thread '%s' (tid %d): nice -12 (res=%d)",
                            name, (int)tid, prio_res);
      } else if (strstr(name, "Presentation") != nullptr ||
                 strstr(name, "GPU Commands") != nullptr ||
                 strstr(name, "Main XThread") != nullptr ||
                 strstr(name, "Render") != nullptr ||
                 strstr(name, "DantesInferno") != nullptr) {
        // Tier 2: Core Game Simulation, Render and Presentation (SCHED_OTHER EAS + nice -8).
        // On >=8-core SoCs, pin to Big+Prime cores (4..7) and register in Android ADPF session
        // so HyperOS PowerHAL boosts Big/Prime frequencies instead of capping at ~1.28 GHz.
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
        // Tier 2.5: 3D physics/animation worker jobs (nice -4, unconstrained): high throughput
        // without ever preempting Audio (-18), EARS (-12), or Main/Presentation/GPU (-8).
        setpriority(PRIO_PROCESS, tid, -4);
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
      } else if (strstr(name, "Vulkan Pipeline") != nullptr ||
                 strstr(name, "Vulkan Storage") != nullptr ||
                 strstr(name, "Shader") != nullptr) {
        // Tier 3: Background async shader compilation & storage threads — pin to LITTLE
        // cores (0..3) at nice +6 so background pipeline compiles NEVER steal Big/Prime
        // cycles or trigger thermal throttling during combat while LITTLE cores sit idle.
        setpriority(PRIO_PROCESS, tid, 6);
        if (sysconf(_SC_NPROCESSORS_CONF) >= 8) {
          cpu_set_t cpuset;
          CPU_ZERO(&cpuset);
          for (int cpu = 0; cpu <= 3; ++cpu) {
            CPU_SET(cpu, &cpuset);
          }
          sched_setaffinity(tid, sizeof(cpuset), &cpuset);
        }
      } else if (strstr(name, "TextureWorker") != nullptr) {
        // Tier 3b: Texture streaming worker — nice +4, unconstrained so streaming stays responsive.
        setpriority(PRIO_PROCESS, tid, 4);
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
static std::mutex g_sdl_loop_mutex;
static std::condition_variable g_sdl_loop_cv;
static std::atomic<uint64_t> g_sdl_loop_epoch{0};
static std::mutex g_timer_queue_mutex;
static std::condition_variable g_timer_queue_cv;
static std::atomic<uint64_t> g_timer_queue_epoch{0};
static std::atomic<int64_t> g_gpu_last_vblank_ns{0};
// Lock-free Linux futex channels for <10 us GPU->Presentation and VBlank->GPU wakeups.
static std::atomic<uint32_t> g_gpu_progress_futex{0};
static std::atomic<uint32_t> g_gpu_fence_waiters{0};
static std::atomic<uint32_t> g_gpu_vblank_futex{0};
static std::atomic<uint32_t> g_gpu_vblank_waiters{0};

static inline void NotifyGpuProgressFutex() noexcept {
  g_gpu_progress_futex.fetch_add(1u, std::memory_order_seq_cst);
  if (g_gpu_fence_waiters.load(std::memory_order_seq_cst) > 0u) {
    syscall(SYS_futex, reinterpret_cast<uint32_t*>(&g_gpu_progress_futex),
            FUTEX_WAKE_PRIVATE, INT_MAX, nullptr, nullptr, 0);
  }
}

static inline void WaitGpuProgressFutex(uint32_t seen, int64_t timeout_ns) noexcept {
  g_gpu_fence_waiters.fetch_add(1u, std::memory_order_seq_cst);
  const uint32_t cur = g_gpu_progress_futex.load(std::memory_order_seq_cst);
  if (cur == seen) {
    struct timespec req{0, static_cast<long>(timeout_ns)};
    syscall(SYS_futex, reinterpret_cast<uint32_t*>(&g_gpu_progress_futex),
            FUTEX_WAIT_PRIVATE, cur, &req, nullptr, 0);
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
static uint64_t g_diag_cb_count = 0;
static uint64_t g_diag_put_frames = 0;
static uint64_t g_diag_underrun_frames = 0;
static size_t g_diag_q_min = SIZE_MAX;
static size_t g_diag_q_max = 0;
static int g_diag_last_req_bytes = 0;
static int64_t g_diag_last_log_ns = 0;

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
  std::mutex mu;
  std::condition_variable cv;
  std::atomic<uint64_t> epoch{0};
  std::atomic<uint64_t> apc_epoch{0};
};

static WaiterSlot g_waiter_slots[kMaxWaiterSlots];
static std::atomic<uint64_t> g_active_slot_mask{0};
static std::atomic<uint64_t> g_alertable_slot_mask{0};
static std::atomic<uint32_t> g_cv_bucket_refs[64]{};
static std::atomic<uint32_t> g_overflow_waiters{0};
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
  return static_cast<uint32_t>(((v >> 6) ^ (v >> 13)) & 63u);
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
  // 2-instruction lock-free fast reject: 95%+ of internal notify_all/notify_one calls
  // (GPU command queue, audio buffers, etc.) are NOT in WaitMultiple and return instantly.
  const uint32_t bucket = CvBucket(cv);
  if (g_cv_bucket_refs[bucket].load(std::memory_order_seq_cst) == 0 &&
      g_overflow_waiters.load(std::memory_order_acquire) == 0 &&
      g_fallback_waiters.load(std::memory_order_acquire) == 0) {
    return;
  }

  uint64_t mask = g_active_slot_mask.load(std::memory_order_acquire);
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
      // Lock order is strictly acyclic: callers may hold handle->mutex_ -> s.mu;
      // waiters NEVER hold any handle->mutex_ when locking s.mu.
      {
        std::lock_guard<std::mutex> lk(s.mu);
        s.epoch.fetch_add(1, std::memory_order_release);
      }
      s.cv.notify_one();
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
      {
        std::lock_guard<std::mutex> lk(s.mu);
        s.apc_epoch.fetch_add(1, std::memory_order_release);
        s.epoch.fetch_add(1, std::memory_order_release);
      }
      s.cv.notify_one();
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

static void SafeUnresolvedGuestFunctionTrap(PPCContext& ctx, uint8_t* /*base*/) {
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
    // CommandProcessor::WorkerThreadMain just finished ExecutePrimaryBuffer + CP_RB_RPTR
    // writeback (0x25584c) and observed read_ptr == write_ptr: wake Presentation immediately!
    NotifyGpuProgressFutex();
  }
  t_last_yield_ns = now_ns;

  if (t_yield_streak <= 32u) {
#if defined(__aarch64__) || defined(_M_ARM64)
    asm volatile("yield; yield" ::: "memory");
#endif
    return;
  }
  if (t_yield_streak <= 48u) {
    sched_yield();
    return;
  }
  if (t_yield_streak <= 128u) {
    struct timespec req{0, 50000L};  // 50 us backoff
    nanosleep(&req, nullptr);
    return;
  }

  struct timespec req{0, 150000L};  // 150 us deep backoff for sustained spin-waits
  nanosleep(&req, nullptr);
}

static void HookedGpuMaybeYield() {
  // Dedicated backoff for librexgpu-xenosrd.so:
  // CommandProcessor::WorkerThreadMain spins 501 iterations calling MaybeYield() BEFORE
  // entering event-driven rex::thread::Wait(write_ptr_index_event_, 5ms).
  // Previously, sleeping 50-150us from iter 49..500 prevented WorkerThreadMain from EVER
  // reaching Wait(), wasting CPU and adding poll latency. Keeping iter 1..512 sleep-free
  // lets WorkerThreadMain finish its 501-iter spin in ~10 us and sleep event-driven on
  // write_ptr_index_event_, while still throttling unbounded WAIT_REG_MEM spins (>512).
  static thread_local int64_t t_last_yield_ns = 0;
  static thread_local uint32_t t_yield_streak = 0;

  struct timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  const int64_t now_ns = static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;

  if (t_last_yield_ns != 0 && (now_ns - t_last_yield_ns) < 1500000LL) {
    if (t_yield_streak < 10000u) ++t_yield_streak;
  } else {
    t_yield_streak = 1u;
    // CommandProcessor::WorkerThreadMain just finished ExecutePrimaryBuffer + CP_RB_RPTR
    // writeback (0x25584c) and observed read_ptr == write_ptr: wake Presentation immediately!
    NotifyGpuProgressFutex();
  }
  t_last_yield_ns = now_ns;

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
  if (t_yield_streak <= 560u) {
    struct timespec req{0, 50000L};  // 50 us backoff for unbounded WAIT_REG_MEM spin
    nanosleep(&req, nullptr);
    return;
  }

  struct timespec req{0, 150000L};  // 150 us deep backoff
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
          g_real_gpu_sleep(250);
          return;
        }
      }
    } else if (t_gpu_thread_role == 2) {
      // ExecutePacketType3_WAIT_REG_MEM sleeps 1000us (~1.07ms actual). Wait on lock-free
      // g_gpu_vblank_futex so VBlank interrupts wake GPU Commands in ~5us, using 150us/450us
      // slices so intra-frame guest CPU memory writes also resume without 1ms timer stalls.
      static thread_local int64_t t_last_wait_ns = 0;
      static thread_local uint32_t t_wait_polls = 0;
      struct timespec ts{};
      clock_gettime(CLOCK_MONOTONIC, &ts);
      const int64_t now_ns = static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
      if (t_last_wait_ns != 0 && (now_ns - t_last_wait_ns) < 2500000LL) {
        if (t_wait_polls < 1000u) ++t_wait_polls;
      } else {
        t_wait_polls = 1u;
      }
      t_last_wait_ns = now_ns;
      const int64_t wait_ns = (t_wait_polls <= 3u) ? 150000LL : 450000LL;
      const uint32_t seen_vb = g_gpu_vblank_futex.load(std::memory_order_acquire);
      WaitGpuVblankFutex(seen_vb, wait_ns);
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
      // every 25 ms (40 Hz safety sweep) instead of 2,837 Hz.
      if (!need_worker_wake) {
        struct timespec ts{};
        clock_gettime(CLOCK_MONOTONIC, &ts);
        const int64_t now_ns = static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
        int64_t prev_ns = g_xma_last_safety_wake_ns.load(std::memory_order_relaxed);
        if (now_ns - prev_ns >= 25000000LL &&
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

  // Catch any APC queued in the brief window before slot registration.
  if (g_global_apc_epoch.load(std::memory_order_acquire) != apc_before) {
    if (g_real_alertable_sleep(0) == rex::thread::SleepResult::kAlerted) {
      return rex::thread::SleepResult::kAlerted;
    }
  }

  for (;;) {
    const uint64_t seen_apc = slot.apc_epoch.load(std::memory_order_acquire);
    if (std::chrono::steady_clock::now() >= deadline) {
      return rex::thread::SleepResult::kSuccess;
    }
    std::unique_lock<std::mutex> lk(slot.mu);
    slot.cv.wait_until(lk, deadline, [&]() {
      return slot.apc_epoch.load(std::memory_order_acquire) != seen_apc;
    });
    lk.unlock();

    if (slot.apc_epoch.load(std::memory_order_acquire) != seen_apc) {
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
        g_cv_bucket_refs[reg_buckets[i]].fetch_add(1, std::memory_order_acq_rel);
      }
    } else {
      s.watched_count.store(0, std::memory_order_relaxed);
      s.overflow.store(1, std::memory_order_release);
      g_overflow_waiters.fetch_add(1, std::memory_order_acq_rel);
    }

    if (t_alertable_active) {
      s.target_thread_cond.store(CurrentThreadCond(), std::memory_order_relaxed);
      s.alertable.store(1, std::memory_order_release);
      g_alertable_slot_mask.fetch_or(1ULL << slot_idx, std::memory_order_acq_rel);
    } else {
      s.alertable.store(0, std::memory_order_relaxed);
    }
    g_active_slot_mask.fetch_or(1ULL << slot_idx, std::memory_order_seq_cst);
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
        g_active_slot_mask.fetch_and(~(1ULL << idx), std::memory_order_acq_rel);
        if (is_alertable) {
          g_alertable_slot_mask.fetch_and(~(1ULL << idx), std::memory_order_acq_rel);
          g_waiter_slots[idx].alertable.store(0, std::memory_order_release);
        }
        if (!is_overflow) {
          for (uint32_t i = 0; i < reg_count; ++i) {
            g_cv_bucket_refs[reg_buckets[i]].fetch_sub(1, std::memory_order_acq_rel);
          }
        } else {
          g_overflow_waiters.fetch_sub(1, std::memory_order_acq_rel);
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

  // Catch any APC queued between HookedRexWaitMultiple probe and slot registration.
  if (t_alertable_active &&
      g_global_apc_epoch.load(std::memory_order_acquire) != t_alertable_apc_epoch) {
    return {rex::thread::WaitResult::kUserCallback, 0};
  }

  for (;;) {
    const uint64_t seen_epoch = use_slot
                                    ? g_waiter_slots[slot_idx].epoch.load(std::memory_order_acquire)
                                    : g_fallback_epoch.load(std::memory_order_acquire);
    const uint64_t seen_apc = use_slot
                                  ? g_waiter_slots[slot_idx].apc_epoch.load(std::memory_order_acquire)
                                  : g_global_apc_epoch.load(std::memory_order_acquire);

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

    // Sleep cleanly on THIS waiter's dedicated condition_variable (zero thundering herd).
    auto slice_end = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
    auto wake_at = (!infinite && deadline < slice_end) ? deadline : slice_end;
    if (use_slot) {
      WaiterSlot& s = g_waiter_slots[slot_idx];
      std::unique_lock<std::mutex> lk(s.mu);
      if (s.epoch.load(std::memory_order_acquire) != seen_epoch) {
        continue;
      }
      s.cv.wait_until(lk, wake_at, [&]() {
        return s.epoch.load(std::memory_order_acquire) != seen_epoch;
      });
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
      return probe;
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
    return res;
  }
}

static rex::thread::WaitResult HookedRexWait(rex::thread::WaitHandle* handle,
                                             bool is_alertable,
                                             int64_t timeout_ms) {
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
  if (g_diag_last_log_ns == 0) {
    g_diag_last_log_ns = now_ns;
  } else if (now_ns - g_diag_last_log_ns >= 5000000000LL) {
    const double secs = static_cast<double>(now_ns - g_diag_last_log_ns) * 1e-9;
    const size_t qmin = (g_diag_q_min == SIZE_MAX) ? 0 : g_diag_q_min;
    const char* drv_name = SDL_GetCurrentAudioDriver();
    __android_log_print(ANDROID_LOG_INFO, "DantesAudioDiag",
                        "drv=%s cb/s=%.1f frames/s=%.1f underruns/s=%.1f q=%zu..%zu req=%dB",
                        drv_name ? drv_name : "?",
                        static_cast<double>(g_diag_cb_count) / secs,
                        static_cast<double>(g_diag_put_frames) / secs,
                        static_cast<double>(g_diag_underrun_frames) / secs,
                        qmin, g_diag_q_max, g_diag_last_req_bytes);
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

    const float* in = reinterpret_cast<const float*>(buf);
    bool all_zero = true;
    for (int i = 0; i < 512; i += 4) {
      if (in[i] != 0.0f || in[i + 1] != 0.0f || in[i + 2] != 0.0f || in[i + 3] != 0.0f) {
        all_zero = false;
        break;
      }
    }

    constexpr int kRampSamples = 64;  // 1.33 ms @ 48 kHz
    if (all_zero) {
      if (q_after == 0) {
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
      return g_real_sdl_put_audio_stream_data(stream, buf, len);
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
      }
    }
  };

  scan_relas(jmprel, pltrelsz);
  scan_relas(rela, relasz);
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
  __android_log_print(ANDROID_LOG_INFO, "BionicPthreadFix",
                      "Patched %s GOT v11 (notify=%p/%p, wait=%p/%p, yield=%p, sleep=%p, irq=%p)",
                      info->dlpi_name, slots.got_cv_notify_all, slots.got_cv_notify_one,
                      slots.got_rex_wait, slots.got_rex_wait_multiple, slots.got_maybe_yield,
                      slots.got_rex_sleep, slots.got_gpu_execute_interrupt);
  return 0;
}

static int DlIteratePatchCallback(struct dl_phdr_info* info, size_t, void*) {
  if (!info->dlpi_name) return 0;

  bool is_rexruntime = strstr(info->dlpi_name, "librexruntimerd.so") != nullptr;
  bool is_downpour = strstr(info->dlpi_name, "libdantes_inferno.so") != nullptr;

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
      if (slots.got_resolve_indirect) {
        PatchGotSlot(slots.got_resolve_indirect, (void*)&HookedResolveIndirectFunction,
                     (void**)&g_real_resolve_indirect);
        if (g_real_resolve_indirect && !g_invalid_function_trap_ptr.load(std::memory_order_acquire)) {
          g_invalid_function_trap_ptr.store(g_real_resolve_indirect(0), std::memory_order_release);
        }
      }
      __android_log_print(ANDROID_LOG_INFO, "BionicPthreadFix",
                          "Patched librexruntimerd.so GOT v11 (wait=%p, sleep=%p, yield=%p, qcb=%p, notify=%p/%p, sdl=%p/%p/%p/%p, pipe=%p, xma=%p[%p/%p], tq=%p/%p/%p)",
                          slots.got_wait_multiple, slots.got_alertable_sleep, slots.got_maybe_yield,
                          slots.got_queue_user_callback, slots.got_cv_notify_all, slots.got_cv_notify_one,
                          slots.got_sdl_open_audio_device_stream, slots.got_sdl_get_audio_device_format,
                          slots.got_sdl_put_audio_stream_data, slots.got_sdl_push_event,
                          slots.got_create_guest_output_paint_pipeline, slots.got_xma_write_register,
                          reinterpret_cast<void*>(g_real_xma_context_enable),
                          reinterpret_cast<void*>(g_real_xma_context_work),
                          slots.got_hardware_concurrency, slots.got_timer_queue_queue_timer,
                          slots.got_disruptor_wait_timed);
    } else if (is_downpour) {
      if (slots.got_pthread_create) {
        PatchGotSlot(slots.got_pthread_create, (void*)&HookedPthreadCreate, (void**)&g_real_pthread_create);
        __android_log_print(ANDROID_LOG_INFO, "BionicPthreadFix",
                            "Patched libdantes_inferno.so pthread_create GOT slot (%p)", slots.got_pthread_create);
      }
      if (slots.got_pthread_setname_np) {
        PatchGotSlot(slots.got_pthread_setname_np, (void*)&HookedPthreadSetNameNp, (void**)&g_real_pthread_setname_np);
        __android_log_print(ANDROID_LOG_INFO, "BionicPthreadFix",
                            "Patched libdantes_inferno.so pthread_setname_np GOT slot (%p)", slots.got_pthread_setname_np);
      }
      if (slots.got_resolve_indirect) {
        PatchGotSlot(slots.got_resolve_indirect, (void*)&HookedResolveIndirectFunction,
                     (void**)&g_real_resolve_indirect);
        if (g_real_resolve_indirect && !g_invalid_function_trap_ptr.load(std::memory_order_acquire)) {
          g_invalid_function_trap_ptr.store(g_real_resolve_indirect(0), std::memory_order_release);
        }
        __android_log_print(ANDROID_LOG_INFO, "BionicPthreadFix",
                            "Patched libdantes_inferno.so ResolveIndirectFunction GOT slot (%p, trap=%p)",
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
  VkResult res = g_vk_pipeline_cache.real_create_graphics(
      device, pipelineCache, createInfoCount, pCreateInfos, pAllocator, pPipelines);
  if (res == VK_SUCCESS && substituted && createInfoCount > 0) {
    g_vk_pipeline_cache.pipelines_created.fetch_add(createInfoCount, std::memory_order_relaxed);
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    g_vk_pipeline_cache.last_compile_ns.store(
        static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec, std::memory_order_relaxed);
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
  VkResult res = g_vk_pipeline_cache.real_create_compute(
      device, pipelineCache, createInfoCount, pCreateInfos, pAllocator, pPipelines);
  if (res == VK_SUCCESS && substituted && createInfoCount > 0) {
    g_vk_pipeline_cache.pipelines_created.fetch_add(createInfoCount, std::memory_order_relaxed);
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    g_vk_pipeline_cache.last_compile_ns.store(
        static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec, std::memory_order_relaxed);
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
  // Wait for 3s of shader-compile quiet and at least 60s between background saves so
  // vkGetPipelineCacheData never contends with active area shader bursts.
  const int64_t last_compile =
      g_vk_pipeline_cache.last_compile_ns.load(std::memory_order_relaxed);
  if (last_compile > 0 && (now_ns - last_compile) < 3000000000LL) {
    return;
  }
  const int64_t last_bg =
      g_vk_pipeline_cache.last_bg_flush_ns.load(std::memory_order_relaxed);
  if (last_bg > 0 && (now_ns - last_bg) < 60000000000LL) {
    return;
  }

  if (g_vk_pipeline_cache.bg_flush_running.exchange(true, std::memory_order_acq_rel)) {
    return;
  }
  g_vk_pipeline_cache.last_bg_flush_ns.store(now_ns, std::memory_order_relaxed);

  try {
    std::thread([]() {
      setpriority(PRIO_PROCESS, 0, 10);
      if (sysconf(_SC_NPROCESSORS_CONF) >= 8) {
        cpu_set_t cpuset;
        CPU_ZERO(&cpuset);
        for (int cpu = 0; cpu <= 3; ++cpu) {
          CPU_SET(cpu, &cpuset);
        }
        sched_setaffinity(0, sizeof(cpuset), &cpuset);
      }
      FlushPersistentVkPipelineCacheInternal();
      g_vk_pipeline_cache.bg_flush_running.store(false, std::memory_order_release);
    }).detach();
  } catch (...) {
    g_vk_pipeline_cache.bg_flush_running.store(false, std::memory_order_release);
  }
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkQueueSubmit(
    VkQueue queue,
    uint32_t submitCount,
    const VkSubmitInfo* pSubmits,
    VkFence fence) {
  VkResult res = g_vk_pipeline_cache.real_queue_submit(queue, submitCount, pSubmits, fence);
  // Wake Presentation immediately when GPU Commands submits work / advances fences.
  NotifyGpuProgressFutex();
  return res;
}

static VKAPI_ATTR VkResult VKAPI_CALL HookedVkQueuePresentKHR(
    VkQueue queue,
    const VkPresentInfoKHR* pPresentInfo) {
  ScopedAndroidTrace trace("Dantes Vulkan present");
  VkResult res = g_vk_pipeline_cache.real_queue_present(queue, pPresentInfo);
  AdpfOnFramePresented();
  if ((g_vk_pipeline_cache.present_count.fetch_add(1, std::memory_order_relaxed) & 63u) == 0u) {
    MaybeScheduleBackgroundVkCacheFlush();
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
  VkResult res = g_vk_pipeline_cache.real_acquire_next_image(
      device, swapchain, timeout, semaphore, fence, pImageIndex);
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
    }
    if (mutable_fns.vkAcquireNextImageKHR &&
        mutable_fns.vkAcquireNextImageKHR != &HookedVkAcquireNextImageKHR) {
      g_vk_pipeline_cache.real_acquire_next_image = mutable_fns.vkAcquireNextImageKHR;
      mutable_fns.vkAcquireNextImageKHR = &HookedVkAcquireNextImageKHR;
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
      cache_dir = "/data/user/0/com.dantesinferno.game/files/shader_cache";
    }
  }
  std::error_code ec;
  std::filesystem::create_directories(cache_dir, ec);

  const auto& props = vk_dev->properties();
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

void SetAdpfTargetFps(int target_fps) noexcept {
  int64_t target_ns = 15800000LL;  // 15.8 ms (60 FPS deadline with 0.8 ms PowerHAL boost margin)
  if (target_fps > 0 && target_fps <= 35) {
    target_ns = 31500000LL;  // 31.5 ms (30 FPS / severe thermal step-down)
  } else if (target_fps > 35 && target_fps < 55) {
    target_ns = (1000000000LL / static_cast<int64_t>(target_fps)) - 800000LL;
  }
  const int64_t prev = g_adpf.desired_target_ns.exchange(target_ns, std::memory_order_acq_rel);
  if (prev != target_ns) {
    g_adpf.target_dirty.store(true, std::memory_order_release);
  }
}

void SetAdpfPaused(bool paused) noexcept {
  g_adpf.paused.store(paused, std::memory_order_release);
}

void SignalSdlMainLoop() noexcept {
  {
    std::lock_guard<std::mutex> lk(g_sdl_loop_mutex);
    g_sdl_loop_epoch.fetch_add(1, std::memory_order_release);
  }
  g_sdl_loop_cv.notify_one();
}

uint64_t SnapshotSdlMainLoopEpoch() noexcept {
  return g_sdl_loop_epoch.load(std::memory_order_acquire);
}

void WaitSdlMainLoopSince(uint64_t seen_epoch, int timeout_ms) noexcept {
  if (g_sdl_loop_epoch.load(std::memory_order_acquire) != seen_epoch) {
    return;
  }
  std::unique_lock<std::mutex> lk(g_sdl_loop_mutex);
  if (g_sdl_loop_epoch.load(std::memory_order_acquire) != seen_epoch) {
    return;
  }
  g_sdl_loop_cv.wait_for(lk, std::chrono::milliseconds(timeout_ms), [&]() {
    return g_sdl_loop_epoch.load(std::memory_order_acquire) != seen_epoch;
  });
}

void FastGuestBarrierSpinWaitFixed(uint32_t& spin_count) noexcept {
  const uint32_t s = ++spin_count;
  if (s <= 16u) {
#if defined(__aarch64__) || defined(_M_ARM64)
    asm volatile("yield; yield" ::: "memory");
#endif
    return;
  }
  if (s <= 24u) {
    sched_yield();
    return;
  }
  if (s <= 48u) {
    struct timespec ts{0, 100000L};  // 100 us
    nanosleep(&ts, nullptr);
    return;
  }
  struct timespec ts{0, 300000L};  // 300 us deep barrier wait
  nanosleep(&ts, nullptr);
}

void FastGuestIdleSpinWaitFixed(uint32_t& spin_count) noexcept {
  // Adaptive idle backoff for Job Manager empty work-steal loop (sub_823AFA10):
  // stays instant during active frame bursts (resets to 0 on any job), then ramps
  // rapidly to 150us -> 400us -> 1000us to eliminate 830/s idle wakeups.
  const uint32_t s = ++spin_count;
  if (s <= 16u) {
#if defined(__aarch64__) || defined(_M_ARM64)
    asm volatile("yield; yield" ::: "memory");
#endif
    return;
  }
  if (s <= 24u) {
    sched_yield();
    return;
  }
  if (s <= 36u) {
    struct timespec ts{0, 150000L};  // 150 us
    nanosleep(&ts, nullptr);
    return;
  }
  if (s <= 52u) {
    struct timespec ts{0, 400000L};  // 400 us
    nanosleep(&ts, nullptr);
    return;
  }
  struct timespec ts{0, 1000000L};  // 1000 us sustained idle
  nanosleep(&ts, nullptr);
}

void FastGuestFenceSpinWaitFixed(uint32_t tracker_addr, uint32_t wait_state) noexcept {
  // sub_8265B390 writes a unique REX_QUERY_TIMEBASE() stamp at *(tracker_addr + 20), passed
  // here as wait_state. Comparing BOTH tracker_addr AND wait_state guarantees that every new
  // D3D fence / ring-buffer / swap check starts at t_spin=1 (0 ns, zero syscall!) instead of
  // inheriting t_spin=40+ from an earlier check at the same stack address (r1+80) and sleeping
  // 362-500us 39 times per frame (~14ms wasted per frame). When a fence genuinely spins (>24),
  // wait on lock-free g_gpu_progress_futex (180us max slice) woken in ~5us on GPU progress.
  static thread_local uint32_t t_last_tracker = 0;
  static thread_local uint32_t t_last_wait_state = 0;
  static thread_local uint32_t t_spin = 0;

  if (tracker_addr == t_last_tracker && wait_state == t_last_wait_state) {
    if (t_spin < 10000u) ++t_spin;
  } else {
    t_last_tracker = tracker_addr;
    t_last_wait_state = wait_state;
    t_spin = 1u;
  }

  if (t_spin <= 16u) {
#if defined(__aarch64__) || defined(_M_ARM64)
    asm volatile("yield; yield" ::: "memory");
#endif
    return;
  }
  if (t_spin <= 24u) {
    sched_yield();
    return;
  }

  const uint32_t seen = g_gpu_progress_futex.load(std::memory_order_acquire);
  WaitGpuProgressFutex(seen, 180000LL);  // 180 us max slice, woken in ~5 us by GPU progress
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
      auto msg = fmt::format("Entrypoint XEX not found: {}", xex_host.string());
      REXLOG_ERROR("{}", msg);
      rex::ShowSimpleMessageBox(rex::SimpleMessageBoxType::Error, msg);
      return false;
    }
  }

  status = runtime_->LoadXexImage(xex_image);
  if (XFAILED(status)) {
    auto msg = fmt::format("Failed to load XEX ({}): {:08X}", xex_image, status);
    REXLOG_ERROR("{}", msg);
    rex::ShowSimpleMessageBox(rex::SimpleMessageBoxType::Error, msg);
    return false;
  }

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
      REXLOG_ERROR("Graphics presentation setup failed: {:08X}", status);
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
  if (graphics_system && graphics_system->presenter()) {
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
  app_context().CallInUIThreadDeferred([this]() {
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
    __android_log_print(ANDROID_LOG_INFO, "DantesLaunch", "Calling runtime_->PrepareModuleLaunch()...");
#endif
    auto main_thread = runtime_->PrepareModuleLaunch();
    if (!main_thread) {
#if defined(__ANDROID__)
      __android_log_print(ANDROID_LOG_ERROR, "DantesLaunch", "PrepareModuleLaunch FAILED (null main_thread)");
#endif
      REXLOG_ERROR("Failed to launch module");
      app_context().QuitFromUIThread();
      return;
    }

#if defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_INFO, "DantesLaunch", "PrepareModuleLaunch succeeded! Thread=%p. Resuming main_thread...", main_thread.get());
#endif

    auto* graphics_system = runtime_->graphics_system();
    if (graphics_system && !runtime_->cache_root().empty()) {
      uint32_t title_id = runtime_->kernel_state()->title_id();
      if (title_id != 0) {
        REXLOG_INFO("Initializing shader storage for title {:08X}...", title_id);
        graphics_system->InitializeShaderStorage(runtime_->cache_root(), title_id, true);
      }
    }

    OnPostLaunchModule(main_thread.get());
    main_thread->Resume();

    module_thread_ = std::thread([this, main_thread = std::move(main_thread)]() mutable {
#if defined(__ANDROID__)
      __android_log_print(ANDROID_LOG_INFO, "DantesLaunch", "module_thread_ waiting for guest thread...");
#endif
      main_thread->Wait(0, 0, 0, nullptr);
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

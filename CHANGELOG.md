# 📋 Changelog

All notable releases of the **Dante's Inferno Native Android ARM64 Port** (Launcher & Native Runtime).

---

## `v1.0.28` — Adreno TBDR Batcher v2, Full ARM64 Audio DSP, Lifecycle & Multitouch HUD Overhaul
- **Vulkan GPU (`VkCmdBatcher` v2):** coalesces split `VkRenderPass` chains across mid-pass compute bindings and resident texture uploads (`LoadTextureDataFromResidentMemoryImpl`) with fail-closed `ImageView`/`Framebuffer`/`DescriptorSet` hazard tracking to cut Adreno GMEM tile flushes.
- **Hardware GPU Profiler:** adds non-blocking `VK_QUERY_TYPE_TIMESTAMP` GPU timing (`gpu_hw`) to live telemetry.
- **Complete Native ARM64 Audio DSP (`RwAudioCore Dac`):** accelerates all 12 hot PowerPC audio DSP kernels (PCM16/F32 channel mixers + Chamberlin SVF filters) using native AArch64 FMA fast paths, paired with `audio_maxqframes = 48` (~256 ms buffer reserve) and `lock`/`dac` latency diagnostics.
- **App-Switch Freeze Fixed:** replaced `AudioSystem::Pause()`/`XmaDecoder::Pause()` races with smooth anti-click soft mute (`SetAudioUserMuted`) + async `VkPipelineCache` flush, and eliminated redundant live-config mutations on ordinary app resume.
- **Volume Keys Lag/Crash Fixed:** stopped `SDLActivity.onWindowFocusChanged(false)` from tearing down the Vulkan swapchain on transient HyperOS/Android volume overlays and routed `VOLUME_UP`/`DOWN`/`MUTE` directly to `AudioManager.STREAM_MUSIC`.
- **Fullscreen Edge-to-Edge:** removed Xbox 360 10% CRT safe-area black margins (`present_safe_area = 100`).
- **Touch HUD & Ergonomics:**
  - Unified 4-way **Sliding Ability Button (`LB`)** with floating radial wheel (`AbilityWheelOverlayView`), circular Xbox key badges on every button, always-visible HUD hide/show eye toggle, and reliable Pause → Launcher → Resume flow.
  - Per-control `activePointerId` tracking + vanished-pointer safety release + global `releaseAllInputs()` on pause/focus loss eliminates stuck buttons and joysticks.
  - Corrected Z-order (`stick_left`/`stick_right` behind `LT`/`LB`), added forgiving invisible touch halos without bloating visuals, and raised HUD editor scale range to **60%–220%**.

---

## `v1.0.18` — Native ADPF, Direct `futex` Sync, 2 Curated Profiles & Etched Sigil HUD
- Added native Android **ADPF (`APerformanceHintSession`)** and `GameManager.setGameState` thread registration (`Presentation`, `GPU Commands`, `Main XThread`, `SDLThread`).
- Replaced blind microsecond spin-sleep polling between `Presentation` and `GPU Commands` with direct Linux `futex` (~5 µs) wakeups.
- Applied `clear_memory_page_state = false`, `vulkan_submit_on_primary_buffer_end = false`, `VK_SUBOPTIMAL_KHR` landscape swapchain suppression, persistent disk `VkPipelineCache`, async shader compilation on LITTLE cores, and event-driven `RexTimerQueue`.
- Consolidated settings into 2 tuned profiles (**Balanced · 720p** and **Quality · 1080p**) with redesigned full-bleed launcher, minimalist **Etched Sigil** touch HUD, and Android 15 **16 KB (`0x4000`) ELF page alignment**.

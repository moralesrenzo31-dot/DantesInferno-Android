# Dante's Inferno — Native Android Port (ARM64 / Vulkan)

<p align="center">
  <strong>🌐 Language / Idioma / Язык:</strong><br/>
  <strong>🇺🇸 English</strong> ·
  <a href="docs/README.es.md">🇪🇸 Español</a> ·
  <a href="docs/README.pt.md">🇧🇷 Português</a> ·
  <a href="docs/README.ru.md">🇷🇺 Русский</a>
</p>

<p align="center">
  <img src="docs/cover_banner.png" alt="Dante's Inferno Native Android ARM64 Port" width="860" />
</p>

<p align="center">
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/latest">
    <img src="https://img.shields.io/badge/⬇️_Download_Latest_APK-v1.0.29_(ARM64)-B92C20?style=for-the-badge" alt="Download Latest APK" />
  </a>
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1">
    <img src="https://img.shields.io/badge/🧪_Report_Your_Device_FPS-Issue_%231-D4A762?style=for-the-badge" alt="Report Your Device FPS" />
  </a>
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/discussions">
    <img src="https://img.shields.io/badge/💬_Community_Discussions-Join-2F6F4E?style=for-the-badge" alt="Community Discussions" />
  </a>
</p>

<p align="center">
  <a href="docs/FAQ.md"><strong>❓ FAQ & Turnip Setup Guide</strong></a> ·
  <a href="COMPATIBILITY.md"><strong>📱 Device Compatibility Matrix</strong></a> ·
  <a href="CHANGELOG.md"><strong>📋 Full Changelog</strong></a>
</p>

A native **Android (ARM64-v8a)** static recompilation port of **Dante's Inferno** (Xbox 360), powered by the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), SDL3, Vulkan, and optional AdrenoTools/Turnip custom drivers.

Unlike traditional emulators or JIT runtimes, static recompilation translates the Xbox 360 PowerPC executable ahead of time into optimized native AArch64 C++ (`-O3` + NEON + ThinLTO).

> [!IMPORTANT]
> **No game files are included in this repository or in the APK.**
> This project provides **only the Android launcher and native runtime**. You must supply your own legal backup of **Dante's Inferno (Xbox 360)** (`.iso` or extracted folder containing `default.xex` and `bigfile*.viv`).

---

## 📸 Gameplay Screenshots (`v1.0.29` · Native DiligentCore Vulkan on POCO F5 Pro)

<p align="center">
  <table>
    <tr>
      <td align="center"><img src="docs/screenshots/v1.0.29_intro_ea_60fps.jpg" alt="Dante's Inferno Android v1.0.29 Intro 60 FPS Fullscreen" width="290" /><br/><sub><b>60 FPS (17 ms)</b> — Fullscreen intro (no black borders)</sub></td>
      <td align="center"><img src="docs/screenshots/v1.0.29_title_screen_60fps.jpg" alt="Dante's Inferno Android v1.0.29 Title Screen 60 FPS" width="290" /><br/><sub><b>60 FPS (17 ms)</b> — Title screen, edge-to-edge 20:9</sub></td>
      <td align="center"><img src="docs/screenshots/v1.0.29_main_menu_60fps.jpg" alt="Dante's Inferno Android v1.0.29 Main Menu 60 FPS" width="290" /><br/><sub><b>60 FPS (17 ms)</b> — Main menu, full touch HUD</sub></td>
    </tr>
  </table>
  <table>
    <tr>
      <td align="center"><img src="docs/screenshots/v1.0.29_native_combat_cross_60fps.png" alt="Dante's Inferno Android v1.0.29 Native Vulkan 60 FPS Holy Cross Combat" width="440" /><br/><sub><b>60 FPS (17 ms)</b> — Greed combat & Holy Cross effects (Native Vulkan)</sub></td>
      <td align="center"><img src="docs/screenshots/v1.0.29_native_combat_boss_60fps.png" alt="Dante's Inferno Android v1.0.29 Native Vulkan 60 FPS Heavy Combat" width="440" /><br/><sub><b>60 FPS (17 ms)</b> — Heavy multi-enemy combat, 20:9 Ultrawide Hor+</sub></td>
    </tr>
    <tr>
      <td align="center"><img src="docs/screenshots/v1.0.29_native_greed_arena_60fps.png" alt="Dante's Inferno Android v1.0.29 Native Vulkan 60 FPS Greed Arena" width="440" /><br/><sub><b>60 FPS (17 ms)</b> — Greed golden wheel arena & Etched Sigil HUD</sub></td>
      <td align="center"><img src="docs/screenshots/v1.0.29_native_greed_door.png" alt="Dante's Inferno Android v1.0.29 Native Vulkan Greed Demon Door" width="440" /><br/><sub><b>Native Vulkan (`estabilidad`)</b> — Full edge-to-edge lighting & geometry parity</sub></td>
    </tr>
  </table>
</p>

---

## ✨ What's New in `v1.0.29`

### ⚡ Optional Native Vulkan Renderer (DiligentCore) & Frame-Pacing Overhaul
- **New Experimental Native Vulkan Renderer** *(Settings → Graphics → Native Renderer, requires restart; Xenos remains default)*: replaces Xenos GPU emulation with a direct D3D-to-DiligentCore Vulkan path featuring deferred swapchain image acquisition + async presentation (100% deferred/async on Adreno), `VK_SUBOPTIMAL_KHR` `IDENTITY` handling, partial `Clear`/`Resolve` + stencil/D24 depth parity, background pipeline cache & shader storage persistence, and per-material SRB/layout caching.
- **Measured on POCO F5 Pro (720p Native, Qualcomm System Vulkan, 249 s gameplay):** **56.10 FPS weighted avg** (56.73 median, 42.44 min), **0 stutters > 100 ms** (worst single frame 56.75 ms), **0 Vulkan/PSO errors**, **0.0 audio underruns/s**. *(Further GPU/TBDR dynamic-rendering optimization for locked 55–60 FPS is planned next.)*

### 🌐 Multi-Language Launcher & Community Compatibility Fixes (Issues #1 & #3)
- **4-Language Launcher UI:** switch seamlessly between **English, Español, Português, and Русский** inside Settings (`LocaleHelper`).
- **Turnip / Adreno Safe Mode (`noubwc,nolrz`):** toggle in *Settings → Graphics* disables UBWC/LRZ and Vulkan command batching to help mitigate black screens on Adreno 6xx / Turnip v27 (Issue #1).
- **Non-Adreno / Mali GPU Startup Fixes (Issue #3):** relaxed Vulkan initialization so `geometryShader` and `fillModeNonSolid` are no longer hard requirements, and added CPU BC1/BC2/BC3/BC5 → RGBA8 texture decoding in the native renderer when hardware BC is unavailable (e.g., Mali-G57 / Helio G99).
- **Android 13 / Handheld Surface Init & Volume Keys (Issues #1 & #3):** requests the surface size before first layout, ignores transient `0×0` sizes during `surfaceCreated` (targeting Odin 2 Portal Android 13 black screen at launch), and falls back cleanly to system volume handling if internal audio control fails.

---

## ✨ Highlights from `v1.0.28`

### 🚀 Deep Engine, Vulkan GPU & Audio Optimizations
- **Adreno TBDR `VkCmdBatcher` v2 + HW GPU Timestamps**: coalesces split `VkRenderPass` chains across mid-pass compute bindings and resident texture uploads (`LoadTextureDataFromResidentMemoryImpl`) with strict `ImageView`/`Framebuffer`/`DescriptorSet` hazard tracking, slashing Adreno GMEM tile flushes and adding non-blocking hardware GPU frame profiling (`VK_QUERY_TYPE_TIMESTAMP`).
- **Full Native ARM64 `RwAudioCore Dac` DSP Acceleration**: replaces all 12 hot PowerPC software audio DSP kernels (PCM16/F32 channel mixers + Chamberlin SVF filters) with native AArch64 FMA fast paths, paired with `audio_maxqframes = 48` (~256 ms reserve) and OpenSL ES `512`-frame playback to keep combat and late cutscenes glitch-free.
- **Native Android ADPF (`APerformanceHintSession`) + `GameManager.setGameState` + Direct `futex` Sync**: keeps Big/Prime CPU clocks boosted and eliminates blind CPU↔GPU fence/VBlank sleep stalls (`FastGuestFenceSpinWaitFixed` + `HookedVkQueueSubmit` + `HookedGpuExecuteInterrupt`).
- **Vulkan & Xenos Pipeline Stability**: `clear_memory_page_state = false`, `vulkan_submit_on_primary_buffer_end = false`, `VK_SUBOPTIMAL_KHR` suppression, edge-to-edge fullscreen (`present_safe_area = 100`), persistent `VkPipelineCache`, async shader compilation on LITTLE cores, and event-driven `RexTimerQueue`.

### 🛡️ Stability & Lifecycle Fixes
- **No Freeze on App Switch / Launcher Return**: replaces `AudioSystem::Pause()`/`XmaDecoder::Pause()` races with smooth soft-mute fading (`SetAudioUserMuted`) + async pipeline cache flush, and cleanly detaches/reattaches the Vulkan surface when switching apps or returning from the launcher.
- **Lag-Free & Crash-Free Hardware Volume Keys**: prevents transient HyperOS/Android volume overlays from triggering `SDLActivity.nativePause()` swapchain teardowns, routing `VOLUME_UP`/`DOWN`/`MUTE` directly to `AudioManager.STREAM_MUSIC`.

### 🎮 2 Curated Performance Profiles (Mid-High & Flagship)
Switch directly from the launcher in **1 tap**:
1. **Balanced · 720p (Mid-High Devices)**: tuned for maximum frame-rate stability and thermal headroom (`512/768 MB` texture cache, `0x` aniso, Auto 60 FPS with native 30 FPS fallback only under severe heat).
2. **Quality · 1080p (Flagship Devices)**: crisp 1080p output with enlarged `768/1024 MB` texture cache and 120 Hz display cadence.

### ⚔️ Redesigned Launcher & Minimalist "Etched Sigil" HUD
- **Unified Sliding Ability Button (`LB`)**: tap/hold for magic HUD or swipe in 4 directions (`Y`/`B`/`A`/`X`) with floating radial indicator to cast magic combos in one fluid thumb gesture.
- **Crisp Xbox Key Badges & Quick Toggle**: circular Xbox key badges on every button, always-accessible top-left HUD visibility toggle, and reliable Pause → Launcher → Resume flow.
- **Rock-Solid Multitouch & 220% Scaling**: per-control `activePointerId` tracking + vanished-pointer safety release (`releaseAllInputs()` on pause/focus loss) stops stuck sticks/buttons, enlarged invisible touch halos improve ergonomics without bloating visuals, corrected Z-order prevents sticks from stealing `LT`/`LB` taps, and HUD editor scale now reaches **60%–220%**.

---

## 📱 System Requirements

| Requirement | Minimum | Recommended |
|---|---|---|
| **OS** | Android 8.0 (API 26) | Android 12–15 (API 31+, ADPF supported) |
| **Architecture** | 64-bit ARM (`arm64-v8a`) | ARMv8.2-A / ARMv9 (Big + Prime cores) |
| **SoC** | Snapdragon 865 / 870 / Dimensity 8100 | Snapdragon 8+ Gen 1 / 8 Gen 2 / 8 Gen 3 / 8 Elite |
| **GPU** | Vulkan 1.1+ (Adreno 6xx / Mali / Xclipse) | Adreno 7xx / 8xx (System Vulkan or Turnip) |
| **RAM** | 6 GB | 8 GB or higher |
| **Free Storage** | ~8 GB for your own game backup | UFS 3.0+ internal storage |

---

## 🕹️ How to Install & Play

1. **Download the Launcher APK** (`dantes_inferno_arm64.apk`) from [Releases](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases).
2. **Install the APK** on your Android ARM64 device and grant storage access when prompted.
3. **Provide your own legal backup** of *Dante's Inferno (Xbox 360)*:
   - Either select your `.iso` file directly from the launcher (instant zero-copy SAF mount / built-in extractor), **or**
   - Place your extracted game folder (containing `default.xex` and `bigfile0.viv`) in `/sdcard/DantesInferno/game`.
4. **Choose a profile** (`Balanced · 720p` or `Quality · 1080p`) on the launcher screen and tap **Launch Game**.
5. **Controls**: full touch HUD (customizable position & scale via `Pause → Edit HUD`), right-half swipe camera, and Bluetooth/USB controller support.

---

## 💬 Community Feedback & Tested Devices

We need testers across **Snapdragon, Dimensity (Mali), Exynos (Xclipse), and handhelds** (Odin 2, Retroid Pocket 5, tablets, etc.)!

| Device | SoC / GPU | Driver | Profile | Status | Notes |
|---|---|---|---|---|---|
| **POCO F5 Pro** | Snapdragon 8+ Gen 1 / Adreno 730 | System Vulkan & Turnip | 720p / 1080p | ✅ Playable | Baseline dev device (Android 15 HyperOS, 56.1 FPS avg in 720p Native, 0.0 audio underruns) |
| **Snapdragon 8 Gen 2 / 3 / Elite** | Adreno 740 / 750 / 830 | System / Turnip | 720p / 1080p | 🧪 Testers wanted | Share your FPS in Issues or Discussions |
| **Snapdragon 865 / 870 / 7+ Gen 2** | Adreno 650 / 725 | System / Turnip | Balanced · 720p | 🧪 Testers wanted | Share your FPS in Issues or Discussions |
| **MediaTek Dimensity / Exynos / Tensor** | Mali / Immortalis / Xclipse | System Vulkan | Balanced · 720p | 🧪 Testers wanted | Help verify non-Adreno Vulkan compatibility |

If you test it on your phone or tablet, please **[open a Feedback Issue](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new?template=feedback_report.md)** or post in **[Discussions](https://github.com/moralesrenzo31-dot/DantesInferno-Android/discussions)** (EN / ES / PT / RU) with:
- **Device model & SoC** (e.g. POCO F5 Pro / Snapdragon 8+ Gen 1)
- **Android version** & GPU driver (**System Vulkan** vs **Turnip**)
- **Profile tested** (`Balanced · 720p` or `Quality · 1080p`)
- **Average FPS / drops / audio / HUD ergonomics / bugs**

---

## 🛠️ Building from Source

### Prerequisites
- Android SDK (`compileSdk = 34`, `targetSdk = 34`, `minSdk = 26`)
- Android NDK `26.1.10909125`
- CMake `3.22.1+`
- JDK 17

### Compile Release APK
```bash
git clone https://github.com/moralesrenzo31-dot/DantesInferno-Android.git
cd DantesInferno-Android/android
./gradlew :app:assembleRelease
```
The compiled 16 KB-aligned ARM64 APK is output to `android/app/build/outputs/apk/release/app-release.apk`.

---

## 🙏 Credits & Disclaimer
- Built on the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), SDL3, and [libadrenotools](https://github.com/bylaws/libadrenotools).
- Forked and heavily optimized from [vladector/Dantes-inferno-Android](https://github.com/vladector/Dantes-inferno-Android) and upstream community efforts (`florinp93`).
- *Dante's Inferno* is a trademark of Electronic Arts / Visceral Games. This repository contains **zero copyrighted game assets or binaries**.

# Dante's Inferno — Native Android Port (ARM64 / Vulkan)

<p align="center">
  <strong>🌐 Language / Idioma / Язык:</strong><br/>
  <strong>🇺🇸 English</strong> ·
  <a href="docs/README.es.md">🇪🇸 Español</a> ·
  <a href="docs/README.pt.md">🇧🇷 Português</a> ·
  <a href="docs/README.ru.md">🇷🇺 Русский</a>
</p>

<p align="center">
  <img src="android/app/src/main/res/drawable-nodpi/title_screen.jpg" alt="Dante's Inferno Android Port" width="640" />
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Platform-Android%20ARM64-3DDC84?style=for-the-badge&logo=android&logoColor=white" alt="Android ARM64" />
  <img src="https://img.shields.io/badge/Graphics-Vulkan%20%2B%20Turnip-E44D26?style=for-the-badge&logo=vulkan&logoColor=white" alt="Vulkan + Turnip" />
  <img src="https://img.shields.io/badge/Audio-OpenSL%20ES%20Zero--Underrun-007ACC?style=for-the-badge" alt="OpenSL ES" />
  <img src="https://img.shields.io/badge/Android%2015-16%20KB%20Page%20Aligned-8A2BE2?style=for-the-badge" alt="16 KB Aligned" />
  <img src="https://img.shields.io/badge/Recomp-ReXGlue%20v0.10.0-C83B30?style=for-the-badge" alt="ReXGlue" />
</p>

A native **Android (ARM64-v8a)** static recompilation port of **Dante's Inferno** (Xbox 360), powered by the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), SDL3, Vulkan, and optional AdrenoTools/Turnip custom drivers.

Unlike traditional emulators or JIT runtimes, static recompilation translates the Xbox 360 PowerPC executable ahead of time into optimized native AArch64 C++ (`-O3` + NEON + ThinLTO).

> [!IMPORTANT]
> **No game files are included in this repository or in the APK.**
> This project provides **only the Android launcher and native runtime**. You must supply your own legal backup of **Dante's Inferno (Xbox 360)** (`.iso` or extracted folder containing `default.xex` and `bigfile*.viv`).

---

## ✨ What's New in `v1.0.18`

### 🚀 Deep Engine & Performance Optimizations
- **Native Android ADPF (`APerformanceHintSession`) + `GameManager.setGameState`**: registers the exact Linux TIDs of `Presentation`, `GPU Commands`, `Main XThread`, and `SDLThread` with Android's PowerHAL so mobile SoCs boost Big/Prime clocks instead of idling at low frequencies during heavy 3D combat.
- **Direct Linux `futex` CPU↔GPU Wakeups**: replaces blind microsecond sleep polling between `Presentation` and `GPU Commands` (`FastGuestFenceSpinWaitFixed` + `HookedVkQueueSubmit` + `HookedGpuExecuteInterrupt`) with ~5 µs `FUTEX_WAIT_PRIVATE`/`FUTEX_WAKE_PRIVATE` wakeups.
- **Vulkan & Xenos SharedMemory Pipeline Fixes**:
  - `clear_memory_page_state = false` — stops wiping valid GPU shared-memory page state every submit while keeping ARM64 `ESR_EL1` write-watch tracking active.
  - `vulkan_submit_on_primary_buffer_end = false` — batches frame draws to avoid mid-frame tile/GMEM flushes on mobile Adreno GPUs.
  - `VK_SUBOPTIMAL_KHR` swapchain storm suppression on Android landscape surfaces.
  - Persistent disk-backed `VkPipelineCache` (`/files/shader_cache`) + decoupled async shader compilation (`async_shader_compilation = true`, `vulkan_async_skip_incomplete_frames = false`) pinned to LITTLE cores (`0..3`) so new areas do not stall or skip frames.
- **Event-Driven `RexTimerQueue`**: replaces the 1,000 Hz `disruptorplus` spin-wait loop (which burned 10–13% Big-core CPU in kernel sysfs opens) with an event-driven `condition_variable` pinned to LITTLE cores.
- **Underrun-Free Audio**: OpenSL ES `512`-frame stereo pipeline (`nice -18`) with `RwAudioCore Dac` isolated to cores `0..5` so DSP bursts never preempt `Presentation` or `GPU Commands` off Prime/Big cores.

### 🎮 2 Curated Performance Profiles (Mid-High & Flagship)
Switch directly from the launcher in **1 tap**:
1. **Balanced · 720p (Mid-High Devices)**: tuned for maximum frame-rate stability and thermal headroom (`512/768 MB` texture cache, `0x` aniso, Auto 60 FPS with native 30 FPS fallback only under severe heat).
2. **Quality · 1080p (Flagship Devices)**: crisp 1080p output with enlarged `768/1024 MB` texture cache and 120 Hz display cadence.

### ⚔️ Redesigned Launcher & Minimalist "Etched Sigil" HUD
- Full-bleed launcher with 1-tap profile selector and multi-language Android UI (**English**, **Español**, **Русский**).
- Brand-new **Etched Templar Sigil** touch HUD (`DanteSigilButtonView`): smoked glass (~88% transparent), fine antique-gold/crimson hairlines, custom Death's Scythe / Double Cleave / Flared Templar Cross / Winged Ascend glyphs, faceted gothic lancet triggers, floating astral analog sticks, unified single-contour Crusader Cross D-Pad, borderless FPS readout, and a single discreet top-left pause sigil (HUD Editor & Hide Controls inside Pause).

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

## 💬 Community Feedback & Testing

This port is actively being optimized using real device telemetry and community testing!
If you test it on your phone or tablet, please **[open a Feedback Issue](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new?template=feedback_report.md)** in English, Spanish, Portuguese, or Russian with:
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

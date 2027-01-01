# Dante's Inferno — Native Android Port (ARM64 / Vulkan)

Android build maintained by [@moralesrenzo31-dot](https://github.com/moralesrenzo31-dot). When sharing this version, please link to the [official APK and updates](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/latest). Game files are not included.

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
    <img src="https://img.shields.io/badge/⬇️_Download_Latest_APK-v1.0.31_build_37_(ARM64)-B92C20?style=for-the-badge" alt="Download Latest APK" />
  </a>
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new/choose">
    <img src="https://img.shields.io/badge/🧪_Report_Your_Device_FPS-GitHub-D4A762?style=for-the-badge" alt="Report Your Device FPS" />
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

## ✨ What's New in `v1.0.31` (`versionCode 37`)

**[Build 37](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/tag/v1.0.31-build.37)** · Install over your existing app (keeps saves, settings, drivers, and DLCs). Adds an optional **4:3 · Full screen** mode for 4:3 displays (`#24`, hidden on normal `16:9`/`20:9` phones), fixes external gamepad input & focus recovery (`#8`), adds the missing TU2 callback `0x822256A0` hit in *Trials of St. Lucia* (`#19`, `#8`), and flushes the shader/pipeline draw list (`pipelines.bin`) in the background every 120 ms with a 5 s PSO checkpoint so repeat-run startup warmup survives process exits (`#7`, `#4`).

- **APK SHA-256 (`dantes_inferno_arm64.apk`):** `63c667cd2e2cc31ca40e98690b6ba3b54689a93efe19896486e7dd7f84503300` (`39,806,753` bytes, `16 KiB` ELF alignment on Base & TU2, same v2 signing key as build 36).
- **Redesigned 4-Language Minimalist Console Launcher & Hardware Advisor (`DeviceAdvisor`, `SaveBackupManager`, `DiagnosticExporter`):**
  - Clean console-style layout (**English / Español / Português / Русский**) with **My Device** hardware inspection, clear per-GPU driver guidance, 1-tap **Auto-Configure**, automatic first-run defaults strictly on brand-new installs (preserving all existing settings & custom Turnip profiles on upgrades), and explicit **requested vs next-launch engine** display.
  - **Atomic Save Backup & Restore (`.zip`):** two-phase staging with overwrite confirmation and automatic rollback on failure — never touches DLCs, `default.xex`, or existing saves if an archive fails validation.
  - **Automatic GitHub Update Banner & Sanitized Diagnostic Export (`.txt`):** notifies when a new APK is available and lets you export a privacy-clean diagnostic report (`DI31` + shared session ID `sid=` linking `last_boot.log` and `last_abnormal_exit.log`, with personal paths redacted).
- **TU2 Startup & STFS/ZIP Importer Fixes ([#4](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/4), [#11](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/11), [#17](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/17), [#19](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/19)):**
  - Registers missing TU2 allocator & vtable thunks (`PhysicalAllocator::Alloc` `0x82531488`, `0x82531470`, `0x825B4998..E0`) and removes the erroneous `sub_8295BDB8` (`_purecall` destructor) replay that crashed TU2 after installing `default.xexp` (`#19`).
  - `PatchImport` now accepts raw `default.xexp`, Xbox 360 STFS Title Update containers (`LIVE`/`PIRS`/`CON `), and `.zip` archives with exact SHA-1 verification, plus a 1-tap non-destructive **Disable TU2 Patch (Return to Base 1.0)** option (`default.xexp` → `default.xexp.disabled`) that protects saves and DLCs.
- **Native Surface Recovery, Clean Relaunch & System Vulkan PSO Cache Fixes ([#18](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/18), [#7](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/7), [#12](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/12), [#15](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/15), [#16](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/16)):**
  - Fixes `SetAndroidSurfaceAttached(true)` silently marking the native surface attached when `ResumeSurface()` deferred during Android 14 surface transitions, adds 500 ms foreground reattach retry and bounded swapchain auto-recovery when backbuffer acquisition fails, keeps explicit `Native`/`Xenos` choices in safe/rescue mode instead of flipping to the other renderer, and relaunches in a clean process (`:restart`) when restarting a session.
  - Preserves Qualcomm System Vulkan `VkPipelineCache` across normal title-screen exits/backgrounding (`startup.lock` cleared at frame 30 / `SuspendSurface`), persists newly compiled PSOs asynchronously every 20 s, and logs exact per-slow-frame `psoNew`/`psoMs`/`texNew`/`texMs` attribution in `last_boot.log`.
  - Sets **Mali-G615** recommendations to `lowEndEffects = OFF` (`720p / 30 FPS` on Dimensity 7300; `720p / Auto` on Dimensity 8350) per community evidence (`#15`/`#16`), and recommends **Native 540p / 30 FPS / Light Effects / System Vulkan** for **Adreno 640 (`#12` POCO X3 Pro)** while keeping Xenos fallback intact.
  - **Verified on developer POCO F5 Pro (`Adreno 730`):** Base 1.0 rendering, Avarice, `SmokeGuard` r3 (white smoke `#6` gone), audio, HUD, controls, saves, and DLC costumes verified intact. External community devices (`#4`, `#7`, `#8`, `#11`, `#12`, `#15`, `#16`, `#18`, `#19`) remain **pending retest on `v1.0.31`**.

---

## ✨ What changed in 1.0.30 (`r3` · `versionCode 32`)

- **Exclusive Renderer Selector & One-Shot Safe Rescue:** choose between **Automatic**, **Native**, and **Emulated (Xenos)** in *Settings → Graphics* (preserving your previous choice on upgrade), see the **actual active renderer** in the Pause menu, and use **Next-Launch Recovery** (or automatic 1-shot rescue after two interrupted launches at `540p / 30 FPS / System Vulkan / alternate renderer`) without overwriting your saved settings.
- **Expanded Save-Load Menu Smoke Filter (`SmokeGuard` r3 · [#6](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/6), [#16](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/16)):** covers advancing menu backdrops behind 3D scenes, inverted luma planes, split overlay passes, and draw batches up to 384 indices in both Native and Xenos. Verified on POCO F5 Pro; remains open pending confirmation on external community devices (`START` → `B` remains available as a fallback).
- **Automatic GPU Cache Isolation (`GraphicsCacheEpoch`), Local DLC Manager & `default.xexp` Importer ([#8](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/8), [#14](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/14), [#17](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/17)):** automatically retires stale shader/pipeline caches across APK/OS updates without touching saves, DLCs, or settings; imports compatible Xbox 360 DLC packages (Base 1.0 costumes verified on POCO F5 Pro; *The Dark Forest* confirmed by community; *Trials of St. Lucia* is offline-only and may still prompt for Xbox Live); and adds **Install default.xexp** for an already-extracted matching TU2 patch file.
- **TU2 `0xD02` Startup Fix, POCO X3 Pro Memory Guard & Mali Texture Staging ([#4](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/4), [#7](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/7), [#11](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/11), [#12](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/12), [#15](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/15)):** restores TU2 allocator initialization before `sub_82412530`, recommits recycled guest thread-stack pages and rejects shifted fixed `mmap` ranges on Android 12 kernels, skips large `mip 0` CPU BC staging when *Light Effects* is enabled, reuses up to 4 MiB of BC decode memory, and widens worker affinity on true `6+2` SoCs.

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

> [!WARNING]
> **Read before downloading:** *Dante's Inferno* is a demanding **Xbox 360** title. **Entry-level / low-end phones (e.g., Helio G99 / Mali-G57) will NOT run the game smoothly** (community reports around **~7 FPS** even when it boots). Even capable mid-range chips can drop FPS during heavy real-time cutscenes. Meeting the minimum specs allows testing, **not** guaranteed 30 or 60 FPS.

| Requirement | Minimum (Experimental / Testing) | Recommended (Playable 720p–1080p) |
|---|---|---|
| **OS** | Android 8.0+ (API 26) | Android 12–15+ (API 31+, ADPF support) |
| **Architecture** | 64-bit ARM (`arm64-v8a`) + Touchscreen | ARMv8.2-A / ARMv9 (Big + Prime cores) |
| **SoC / CPU** | Mid-range 64-bit (e.g. Dimensity 7300 / Snapdragon 7+ Gen 2 / 860 class) | Snapdragon 8+ Gen 1 / 8 Gen 2+ or Dimensity 8350+ |
| **GPU** | Vulkan 1.1+ (Adreno 6xx / Mali-G68 / Mali-G615 MC2) | Adreno 7xx+ or Mali-G615 MC6+ (System Vulkan or Turnip) |
| **RAM** | 6–8 GB | **8 GB or higher** |
| **Storage** | ~8 GB for your game copy + extra space for shader cache & extraction | Internal UFS 3.0+ storage |

**Recommended starting settings:** Start with **System Vulkan** at **720p** (try **540p** on slower devices; only move up to **1080p** once a demanding area runs smoothly). On **Mali**, test the optional **Light Effects** toggle in **Native Renderer** and restart to compare. On **Adreno**, compare a compatible Turnip driver separately.

---

## 🕹️ How to Install & Play

1. **Download the Launcher APK** (`dantes_inferno_arm64.apk`) from [Releases](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases).
2. **Install the APK** on your Android ARM64 device and grant storage access when prompted.
3. **Provide your own legal backup** of *Dante's Inferno (Xbox 360)*:
   - Either select your `.iso` file directly from the launcher (instant zero-copy SAF mount / built-in extractor), **or**
   - Place your extracted game folder (containing `default.xex`, `bigfile0.viv` and `bigfile1.viv`) in `/sdcard/DantesInferno/game`.
4. **Choose a profile** (`Balanced · 720p` or `Quality · 1080p`) on the launcher screen and tap **Launch Game**.
5. **Controls**: full touch HUD (customizable position & scale via `Pause → Edit HUD`), right-half swipe camera, and Bluetooth/USB controller support.

---

## 💬 Tested Devices & Real Community Results

Below are **actual test results** from our developer baseline and community issue reports so you can check realistic expectations for your hardware **before downloading**. External devices were tested on earlier builds (`v1.0.28`–`v1.0.30 r3`) and are **pending retest on `v1.0.31`**.

| Device | SoC / GPU | Driver / Renderer | Observed Result (Version) | Status & Notes |
|---|---|---|---|---|
| **POCO F5 Pro** | Snapdragon 8+ Gen 1 · Adreno 730 | System Vulkan · Native 720p | **56.1 FPS avg** (42.4 min, 249 s, `v1.0.29`); Base 1.0, Avarice, DLC costumes & white-smoke fix (`#6`) confirmed on `v1.0.31` local baseline | ✅ Developer baseline (verified) |
| **Tecno Pova 7 Ultra** | Dimensity 8350 · Mali-G615 MC6 (8 GB) | System Vulkan | **60 FPS** & *The Dark Forest* DLC confirmed (`v1.0.30`) | ✅ Playable (retest TU2 `default.xexp` on `v1.0.31` · [#8](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/8)) |
| **Xiaomi Pad 7** | Snapdragon 7+ Gen 3 · Adreno 732 | Turnip Mr. Purple T31 v1 / System | **~60 FPS smooth** w/ Mr. Purple T31 v1 (minor area hitch); **0–10 FPS stutters** in cutscenes/enemies/area transitions on System driver (`v1.0.30 r3`) | ✅ Playable w/ Turnip · 🔧 System driver PSO/stutter retest pending on `v1.0.31` ([#7](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/7)) |
| **POCO F5** | Snapdragon 7+ Gen 2 · Adreno 725 | Turnip / System | Playable on Base; PT-BR TU2 crash (`#4`) & menu smoke (`#6`) reported (`v1.0.28–29`) | ⚠️ Playable w/ caveats ([#1](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1), [#4](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/4), [#6](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/6) · retest `v1.0.31`) |
| **Motorola Edge 60 Fusion** | Dimensity 7300 · Mali-G615 MC2 (8 GB) | System Vulkan · Native 720p (30 FPS cap, Light Effects OFF) | **30 FPS stable in combat**, drops to **7–8 FPS** in heavy Beatrice cutscene (`v1.0.30`; Light Effects ON performed worse) | ⚠️ Mid-range Mali ([#15](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/15), [#16](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/16) · retest `v1.0.31`) |
| **REDMAGIC 9 Pro** | Snapdragon 8 Gen 3 · Adreno 750 | System Vulkan · Native 720p | Boots on System driver; intermittent black screen on relaunch/resume & post-reward gate freeze reported (`v1.0.30`) | 🔧 Pending retest on `v1.0.31` ([#18](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/18)) |
| **POCO X3 Pro** | Snapdragon 860 · Adreno 640 (Android 12) | System Vulkan | `v1.0.30 r3` fixed `AllocateStack` crash & reached intro (`errors=0`, ~6 FPS on Xenos); Native 540p/30 recommended on `v1.0.31` | 🔧 Pending retest on `v1.0.31` ([#12](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/12)) |
| **TU2 (`default.xexp`) devices** | Adreno / Mali (Base + `default.xexp` or standalone TU2) | System / Turnip | Crash after installing TU2 (`#19`) / TU2 `0xD02` (`#4`, `#11`) | 🔧 Pending retest of `v1.0.31` TU2 thunks & safe rollback ([#19](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/19), [#11](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/11), [#4](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/4)) |
| **Samsung Galaxy M35 5G** | Exynos · Mali-G68 | System Vulkan | Confirmed booting after Mali fix (sustained FPS not measured yet) | 🧪 Boots ([#3](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/3) · gameplay FPS pending) |
| **Helio G99 device** | MediaTek Helio G99 · Mali-G57 MC2 | System Vulkan | **~7 FPS reported** (community) | ❌ Low-end GPU — not playable smoothly ([#3](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/3)) |
| **Odin 2 Portal** | Snapdragon 8 Gen 2 · Adreno 740 (Android 13) | 720p | Crash during opening cutscene (`v1.0.29`) | 🔧 Pending retest on `v1.0.31` ([#10](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/10)) |
| **Samsung Galaxy M55** | Snapdragon 7 Gen 1 · Adreno 644 (Android 16) | System / Turnip | Crash on launch (`v1.0.28`) | 🔧 Pending retest on `v1.0.31` ([#5](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/5)) |

[Full device compatibility & test settings](COMPATIBILITY.md) · [Report your device results](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new/choose)

Include your phone model, SoC/GPU, Android version, driver, Base or TU2, renderer, resolution, FPS cap, and scene (cold vs warm run).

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

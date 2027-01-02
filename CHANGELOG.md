# 📋 Changelog

All notable releases of the **Dante's Inferno Native Android ARM64 Port** (Launcher & Native Runtime).

---

## [v1.0.31 · Build 39](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/tag/v1.0.31-build.39)

- **Native resolution (#12, #30)** — 360p draws at 640 × 360. The optional **Reduce 540p GPU load** switch draws at 960 × 540. Recovery mode retains the previous internal scale. The quick presets now respect a selected 360p or 540p resolution and frame limit.
- **Moto G51 (#30)** — recommend Native, system Vulkan, 360p, light effects and 30 FPS on the reported low-memory Adreno 619 configuration. Existing manual settings are preserved.
- **Startup (#7, #12, #18)** — wait for pending graphics preparation before the game clock starts. After an interrupted start, allow one single-worker retry of a small saved draw list while bypassing the suspect driver cache.
- **Cutscenes and effects (#6, #31)** — handle a missing TU2 cutscene state check and prefer a newer complete depth image over stale color data in 4:3 Ver+.
- **Diagnostics (#19)** — retain startup milestones for matching Android exit reports across retries. The black screen in Trials of St. Lucia still needs confirmation. No changes to DLC, saves or online services.
- **Testing** — tested on POCO F5 Pro in Native mode. Please confirm results on other devices, especially cutscene transitions, 4:3 fog and sustained frame rates.
- ARM64 APK · 39,816,373 bytes · SHA-256 `405581953930a2e6a897a4dc9b6ed0ac6c2429fa0a0407ca3043fea5388d7194`

---

## [v1.0.31 · Build 38](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/tag/v1.0.31-build.38)

- **Native Ver+ (#24)** — recognize additional video plane formats and menu backgrounds over live 3D. Keep the mask on repeated frames. Original, Full screen, 16:9 and 20:9 settings remain available as before.
- **Base game (#24)** — return through the existing unlock path if the queue allocator fails after a movie. This targets the reported null write.
- **Trials of St. Lucia (#19)** — register the verified TU2 load listener for direct lookups and record the first eight callbacks to help diagnose repeat loads.
- **Graphics (#6, #7, #12, #30)** — allow a single compiler thread to rebuild known graphics after an interrupted start only when preparation completed. Continue bypassing suspect driver caches. Further reduce dense particle batches when using Native 540p with light effects.
- **Touch (#28)** — release the START pulse on focus loss and transfer it to a held touch without an extra release.
- **Needs device confirmation** — menu and movie transitions, the first boss, repeat arena editing, freezes when opening upgrades or saving, and frame times on affected devices.
- ARM64 APK · 39,799,569 bytes · SHA-256 `84714cd602cfbed8ba667404376958bb3bd9a3b9efc3bdfcd1d92ce10d9272cd`

---

## [v1.0.31 · Build 37](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/tag/v1.0.31-build.37)

- **Optional 4:3 Full Screen & Ver+ Pause Transitions (#24):** added manual **4:3 · Full screen** in *Options → Display → Aspect Ratio* for 4:3 panels (`1.30–1.37`, OFF by default, stored separately in `full_frame_4_3` so `16:9`/`20:9` phones including POCO F5 Pro never see the option or alter saved presets). Fills gameplay, pause, menus, and cutscenes in both Native and Xenos (Base 1.0 & TU2) with live toggle support and `FrontMenuTouch` alignment, and fixes Ver+ 2-frame fade/shadow depth bleed during pause transitions.
- **External Gamepad Input & Focus Recovery (#8):** fixed `SDLGenericMotionListener` checking `event.isFromSource(SOURCE_JOYSTICK)` instead of exact `==` (which dropped combined gamepad+joystick analog axes/triggers), added gameplay focus recovery and direct SDL key/joystick fallback when `SDLSurface` loses focus, guarded null unplugged devices during discovery, and logged `Android pad events` in clean diagnostics.
- **TU2 Callback `0x822256A0` (#19, #8):** added validated TU2 indirect callback handler for `0x822256A0` (`lr=0x825252C4`, observed in *Trials of St. Lucia* "Create your level" and TU2 gameplay logs on build 36).
- **Persistent Draw-List Flushing & PSO Warmup Matching (#7, #4, #12):** added an asynchronous background writer for `pipelines.bin` (coalesced `fwrite` + `fflush` every 120 ms) so recorded shaders/pipelines survive process kills and warm up automatically on the next launch, tightened the first PSO cache checkpoint to 5 s, added `Native draw list` / `Native PSO checkpoint` boot telemetry, and canonicalized unused color-target and inactive back-stencil state in `HostPipelineKey` to prevent duplicate PSO recompilations.
- **Mali-G52 Path & Official Release Attribution:** routes entry-level Mali-G52 (distinct from G520/G720) to the shared-memory vertex path and 540p/Xenos defaults, displays the build number (`1.0.31 · 37`) and maintainer credit in the launcher, and adds a **Share Official Link** button.
- **4:3 Ver+ Fullscreen VP6 Masking & Base 1.0 Stability Parity (#24, #7, #28):** fixed delayed black bars and white borders in **4:3 · Ver+** during mixed 3D + VP6 pause/transition frames (`FlatMaskState::has_fullscreen_video`), brought Base 1.0 (`libdantes_inferno.so`) to full stability-hook parity with TU2 (audio no-decoder `sub_823756A8`, damaged stream block `sub_8239F950`, asset lookup + Brent cycle guard `sub_8241D428`, torn-down movie vtable guard `sub_826BF1D8`, animation blend-graph guards `sub_824D6F68`/`sub_824D7458`, live-PPC thunk recovery), and added `SIGABRT` fault context logging to `last_boot.log`.
- **TU2 Trials of St. Lucia `XSessionLeave` & Upstream `v0.8.9-beta` Guards (#19):** implemented `XGISessionLeave` (`0x000B0013` -> `X_E_SUCCESS`) via `XgiApp::DispatchMessageSync` (called on arena exit in *Trials of St. Lucia*), added one-shot boot-log reporting for any other unhandled `XGI`/`XLiveBase` messages, and ported upstream `v0.8.9-beta` damaged audio stream (`sub_82460DB0`) and null menu-selection (`sub_822FC898`) guards to TU2.
- **Verification:** build 37 confirmed working by community on Tecno Pova 7 Ultra (`#8`, external gamepad + TU2), POCO X8 Pro (`#23`, TU2), and POCO F5 Pro (Native, updated in-place over build 37). Still awaiting device confirmation on Retroid Pocket Nova (`#24`), *Trials of St. Lucia* post-arena exit & AYN Thor (`#19`), Xiaomi Pad 7 (`#7`), and OnePlus Pad Go 2 (`#28`).
- ARM64 APK · 39,806,753 bytes · SHA-256 `63c667cd2e2cc31ca40e98690b6ba3b54689a93efe19896486e7dd7f84503300`

## [v1.0.31 · Build 36](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/tag/v1.0.31-build.36)

- Corrected a video decoding error behind green blocks in TU2. Fixed a crash when starting or loading a game with TU2 (#4, #8, #11, #19, #23, #25).
- Updated the smoke filter for in-game cutscenes. Touch controls now get a fresh visibility timer after a video, and the first tap can reach the button immediately (#6, #16, #26).
- Fixed delayed and white borders in Native 4:3 Ver+ during menus and videos (#24). Fixed repeated refreshes that moved controller focus in Files (#19).
- Improved handling of the Android display when returning to the app. Reuse valid graphics preparation lists after clean runs and skip an extra clear before complete color copies. Diagnostics now distinguish time spent waiting for an image and submitting it (#7, #12, #18, #26).
- Tested on POCO F5 Pro in Native mode. Retests are still needed for TU2, cutscene performance and the first boss on Retroid Pocket Nova.
- ARM64 APK · 39,778,125 bytes · SHA-256 `b2efcc626e77740ab73cacf17fdb1a5fc86463bdd703689f5467df675a738de6`

## [v1.0.31 · Build 35](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/tag/v1.0.31-build.35)

- Fixed missing startup steps for Title Update 2, both integrated and installed over Base. Reports #4, #8, #11, #19 and #22 reached the same failure during loading.
- Fixed a crash in the base game when an object was missing (#12). Prepared 13 fixed graphics programs when building the APK to avoid the startup crash seen in a REDMAGIC 9 Pro log (#18).
- Reuse equivalent graphics settings and avoid duplicate work across threads. Refresh graphics state when returning to the app. Frame rate and cutscene results still need device tests (#7, #12, #15, #16).
- Added an optional Native 4:3 Ver+ view (#24) and experimental checks for compatible Android Mesa packages for Mali and Xclipse (#23). Drivers are not bundled.
- Diagnostics now distinguish the current run from an earlier crash and show which driver was used. Please attach a fresh diagnostic after a failed test.
- POCO F5 Pro tested in Native mode. Other devices and TU2 need confirmation. The Android version name remains 1.0.31.
- ARM64 APK · 39,778,517 bytes · SHA-256 `3004355f68dd6be519d2c21d0f5159ebc28ffe9506b6f5b45a0725cbfbb6dff1`

## `v1.0.31` (`versionCode 33` · `DI31`) · Console Launcher, Atomic Saves, TU2 Thunks, Surface Recovery & System Vulkan PSO Cache

- **APK SHA-256 (`dantes_inferno_arm64.apk`):** `73945f65a74295a3551dea66e62b0283bf115a341feb02b9ba9ef0ed84d750e2` (`versionName = 1.0.31`, `versionCode = 33`, `40,799,529` bytes, 16 KiB ELF `LOAD` alignment on both `libdantes_inferno.so` and `libdantes_inferno_tu2.so`, matching v2 signing certificate for in-place upgrade over `v1.0.28`–`v1.0.30`).
- **Audit Reliability & Data-Safety Fixes:**
  - **Atomic Save Backup & Restore (`SaveBackupManager`):** strictly two-phase staging with full ZIP validation (`<=256` entries, `<=64 MB`, path/DLC isolation), conflict confirmation dialog, and full rollback on any failure so existing saves stay byte-identical if an archive is rejected.
  - **Migration-Safe Fresh-Install Auto-Config (`DeviceAdvisor.initializeForInstall`):** runs legacy preference migrations *before* applying fresh-install hardware recommendations so `540p / 30 FPS` defaults (e.g. POCO X3 Pro, Helio G99) are not overwritten back to `720p / Auto`, while upgrades from `v1.0.30 r3` never overwrite existing user settings or custom Turnip profiles.
  - **Side-Effect-Free Next-Launch Preview (`RendererSession.preview`):** fixes `DeviceAdvisor.matchesCurrentConfig` falsely treating `AUTO` as optimized when a learned fallback (`auto_working_* = XENOS`) or pending `RESCUE` targets a different renderer, and separates **requested vs planned/effective renderer & driver** across the launcher and Options UI without promising unmeasured FPS ranges.
  - **`DI31` Session Diagnostics & Sanitized Export (`GameExitReport`, `DiagnosticExporter`):** replaces stale `DI30r3` marker with `DI31 sid=<hex> engine=... req=... eff=... drv=... edge=... profile=...` linked to `last_boot.log`, and adds **Export Clean Diagnostic (.txt)** in *Updates & Support* with personal paths redacted.
- **TU2 Startup Fixes & Non-Destructive Rollback ([#4](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/4), [#11](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/11), [#17](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/17), [#19](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/19)):**
  - Registers missing TU2 allocator and vtable thunks (`0x82531488`, `0x82531470`, `0x825B4998..E0`) validated against guest PPC instructions and removes the broken `sub_8295BDB8` (`_purecall` destructor) replay from `tu2_runtime_hooks.cpp`.
  - Extends `PatchImport` to accept raw `default.xexp`, Xbox 360 STFS Title Update containers (`LIVE`/`PIRS`/`CON `), and `.zip` archives with exact SHA-1 validation, and adds 1-tap non-destructive **Disable TU2 Patch (Return to Base 1.0)** (`default.xexp` → `default.xexp.disabled`) protecting saves and DLCs.
- **#18 REDMAGIC 9 Pro / Android 14 Native Surface Lifecycle & Visibility Diagnostics:**
  - `renderer::ResumeSurface()` now returns real `bool` status; `SetAndroidSurfaceAttached(true)` no longer marks the surface attached when swapchain creation defers, and SDL retries foreground reattach every 500 ms.
  - `VulkanDevice::PresentTexture` tracks consecutive null-backbuffer failures and runs bounded in-place swapchain recovery (`SuspendSurface` + `ResumeSurface`), while `Frame check` and `Watchdog VdSwap stall` log `guest`, `present`, `surf`, `pfail`, `audio`, and `muted` counters to `last_boot.log`.
  - Keeps explicit `Native`/`Xenos` renderer selections in safe/rescue mode (alternating only in `AUTO`), and relaunches in a clean process (`RestartActivity.restartAndLaunchGame`) when starting a new session after an engine was loaded.
- **#7 Xiaomi Pad 7, #12 POCO X3 Pro & #15/#16 Mali-G615 Improvements:**
  - Clears `startup.lock` at frame 30 and on `SuspendSurface()` (when `g_frame >= 1`) so normal title-screen exits/backgrounding never wipe Qualcomm System Vulkan's `VkPipelineCache`, lowers async PSO save cooldown from 45 s to 20 s, and logs `Native PSO cache loaded=...` plus per-slow-frame `psoNew`/`psoMs`/`texNew`/`texMs` in `last_boot.log`.
  - Updates `DeviceAdvisor` for Mali-G615 (`lowEndEffects = false` per `#15`/`#16`, `720p/30` on Dimensity 7300, `720p/Auto` on Dimensity 8350), adds optional `Mr. Purple T31 v1` hint for Adreno 732 (`#7`), and recommends Native `540p / 30 FPS / Light Effects / System Vulkan` for Adreno 640 (`#12`).
- **4-Language Minimalist Console Launcher & Silent Update Check (`TitleActivity`, `SettingsActivity`, `AppUpdater`):** redesigned console UI in **English, Español, Português, and Русский** with non-intrusive GitHub release badge and 1-tap update dialog.
- **Verification Status:** Base 1.0 rendering, Avarice, `SmokeGuard` r3 (white smoke `#6` resolved), audio, HUD, controls, saves, and DLC costumes verified on developer **POCO F5 Pro (`Adreno 730`)**. All external community device reports (`#4`, `#5`, `#7`, `#8`, `#10`, `#11`, `#12`, `#15`, `#16`, `#18`, `#19`) remain **pending retest on `v1.0.31`**.

---

## `v1.0.30` (`r3` · `versionCode 32`) · Renderer recovery, `SmokeGuard` r3, TU2 `0xD02`, `default.xexp` & Android compatibility

- **APK SHA-256 (`dantes_inferno_arm64.apk` · `1.0.30 r3`):** `3e2c5df3e98d1dbd3ca3d8df0bd973fa6348a8d7fbbbcb31b7f072e48bad219d` (`versionName = 1.0.30`, `versionCode = 32`, `40,657,724` bytes, 16 KiB ELF `LOAD` alignment on Base & TU2, matching `v1.0.29`/`v1.0.30` v2 signing certificate for in-place upgrade).
- **Exclusive Renderer Selector & Non-Destructive Safe Recovery (`RendererPolicy`, `RendererSession`):** replace the ambiguous native toggle with **Automatic / Native / Emulated (Xenos)** (preserving prior user selection on upgrade), confirm and display the actual active renderer in the Pause summary via `nativePresentedState`, filter incompatible Panfrost drivers on Adreno hardware, and add manual **Next-Launch Recovery** plus automatic 1-shot safe rescue (`540p / 30 FPS / System Vulkan / alternate renderer`, no command batching) after two consecutive interrupted launches without overwriting saved preferences.
- **Expanded Save-Load Menu Smoke Filter (`SmokeGuard` r3 · [#6](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/6), [#16](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/16)):** extend per-swapchain backdrop detection across both Native and Xenos to handle advancing menu videos behind 3D gameplay, vertically inverted luma planes, split overlay passes, and draw batches up to 384 indices with `640x360` chroma verification, plus off-render-thread `SMOKE` and `NATIVE-SLOW` diagnostics in `last_boot.log`. Verified on POCO F5 Pro; remains open pending confirmation on external devices (`START` → `B` remains available if needed).
- **TU2 `0xD02` Startup Fix & POCO X3 Pro Memory Guard ([#4](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/4), [#11](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/11), [#12](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/12)):** restore TU2 call path `0x8282E980` and replay TU2 allocator initializer `sub_8295BDB8` when `0x82B64998` arrives uninitialized at `sub_82412530`; recommit recycled guest thread-stack pages in `[0x70000000, 0x7F000000)` and repair/reject shifted fixed `mmap` results on older Android 12 kernels.
- **Mali Texture Staging & 6+2 CPU Topology ([#7](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/7), [#15](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/15), [#16](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/16)):** batch native tiled texture conversion, skip `mip 0` CPU untiling/staging up front on `>=512x512` mipped SW-decoded BC textures when *Light Effects* is enabled (preserving execution button glyph hashes), reuse up to 4 MiB of BC decode staging memory, shorten resource-read cache locks, and include CPUs `6..7` for audio/worker threads on true `6+2` SoCs.
- **Automatic GPU Cache Isolation (`GraphicsCacheEpoch`), Local DLC Manager & Direct `default.xexp` Importer ([#8](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/8), [#14](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/14), [#17](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/17)):** isolate generated Vulkan shader/pipeline caches across APK/OS updates without touching saves (`user_data`), DLCs, game data, drivers, or settings; import/manage compatible Xbox 360 DLC packages (Base 1.0 costumes verified on POCO F5 Pro; *The Dark Forest* confirmed by community; *Trials of St. Lucia* is offline-only and may prompt for Xbox Live); and add **Install default.xexp** (`PatchImport`) with exact SHA-1 validation against the installed `default.xex` RSA signature.
- See [device reports](COMPATIBILITY.md) for verified baseline observations and pending community retests (`DI30` / `compat30-r3`).

---

## `v1.0.29` — Optional Native DiligentCore Vulkan Renderer, Multi-Language UI & Community Compatibility Fixes (#1, #3)
- **APK SHA-256 (`dantes_inferno_arm64.apk`):** `7621c0088be3392a49dd4db008b5c0fa32599deee99b0aa65d85d37dc5f7ab17` (versionCode `29`, matching `v1.0.28` signing certificate for in-place upgrade).
- **Optional Native Vulkan Renderer (DiligentCore)** *(Settings → Graphics → Native Renderer, requires restart; Xenos remains default)*:
  - Direct D3D-to-DiligentCore Vulkan translation path with `sub_826769A0` (`D3DDevice_Clear`) hook, partial-rect `Clear`/`Resolve` handling, `Resolve` stencil preservation, and `D24FS8`/`D24S8` depth scale/rounding fixes (visually verified intact in Greed on POCO F5 Pro).
  - Deferred swapchain image acquisition + overlapped async presentation (max 1 in-flight) with `VK_SUBOPTIMAL_KHR` acceptance on `IDENTITY` surfaces (`100%` deferred/async, `0` errors on Adreno 730).
  - Off-render-thread pipeline storage & periodic Vulkan PSO cache persistence, direct register capture, per-material SRB caching, texture layout reuse, `FirstIndexLocation` index ring binding, and `PACE`/`WSI`/`PSO slow` telemetry.
  - **Live 249 s gameplay benchmark on POCO F5 Pro (720p Native, Qualcomm OEM Vulkan):** **56.10 FPS weighted avg** (56.73 median, 42.44 min), **0 stutters > 100 ms** (worst frame 56.75 ms), **0 PSO slow stalls**, **0.0 audio underruns/s**, battery 36.5 → 39.0 °C.
- **Multi-Language Launcher (4 Languages):** added full **English, Español, Português, and Русский** localization with in-app language switching (`LocaleHelper`).
- **Community Compatibility Fixes (Pending Confirmation on Affected Devices):**
  - **Issue #1 (POCO F5 / Turnip v27.0.0-R3):** added optional Native Vulkan renderer, **Turnip/Adreno Safe Mode (`noubwc,nolrz`)** toggle in *Settings → Graphics*, and system fallback if hardware volume control fails.
  - **Issue #3 (Xiaomi 2510DRA23L / MT6789 / Mali-G57):** relaxed Vulkan startup so `geometryShader` and `fillModeNonSolid` are optional instead of hard requirements, and added CPU BC1/BC2/BC3/BC5 → RGBA8 decoding in the native renderer when hardware BC is absent.
  - **Issue #3 (Odin 2 Portal / Android 13):** requests surface dimensions prior to first layout, avoids re-applying size inside `surfaceCreated`, and ignores transient `0×0` sizes to prevent black-screen startup.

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

# Android device reports · v1.0.31

[English](README.md) · [Español](docs/README.es.md) · [Português](docs/README.pt.md) · [Русский](docs/README.ru.md)

## System requirements & choosing a starting point

> [!WARNING]
> **Low-end GPU notice:** This is an **Xbox 360** static recompilation. Low-end chips (such as **Helio G99 / Mali-G57 MC2**) have only reached around **~7 FPS** in community testing even when they boot, and entry-level devices should not be expected to play smoothly. Meeting minimum requirements does not guarantee 30 or 60 FPS.

| Requirement | Minimum (Experimental / Boot Test) | Recommended (Playable 720p–1080p) |
|---|---|---|
| **OS** | Android 8.0+ (API 26) | Android 12–15+ (API 31+, ADPF support) |
| **Architecture** | 64-bit ARM (`arm64-v8a`) + Touchscreen | ARMv8.2-A / ARMv9 (Big + Prime cores) |
| **SoC / CPU** | Mid-range 64-bit (Dimensity 7300 / Snapdragon 7+ Gen 2 / 860 class) | Snapdragon 8+ Gen 1 / 8 Gen 2+ or Dimensity 8350+ |
| **GPU** | Vulkan 1.1+ (Adreno 6xx / Mali-G68 / Mali-G615 MC2) | Adreno 7xx+ or Mali-G615 MC6+ (System Vulkan or Turnip) |
| **RAM** | 6–8 GB | **8 GB or higher** |
| **Storage** | ~8 GB for game data + cache & extraction space | Internal UFS 3.0+ |

- **Upgrading from `v1.0.28`–`v1.0.30 r3`:** your saved settings, custom Turnip driver profile, saves, and DLCs are preserved intact. `GraphicsCacheEpoch` automatically retires stale generated GPU shader/pipeline caches on first launch after updating the APK or Android OS.
- **Fresh installs:** `DeviceAdvisor` runs once after migrations finish to apply a conservative hardware-matched starting point (never promising unmeasured FPS). You can change any setting manually in *Options* or revert with 1-tap *Auto-Configure*.
- **On Mali-G615 (Dimensity 7300 / 8350):** keep System Vulkan + Native with **Light Effects OFF** (`#15`/`#16` community testing showed Light Effects ON lowered performance on Edge 60 Fusion).
- **On Adreno 732 (Xiaomi Pad 7):** keep your working custom Turnip profile (e.g. Mr. Purple T31 v1) if installed; on System Vulkan, `v1.0.31` preserves `VkPipelineCache` across exits and adds `psoNew`/`texNew` stutter attribution in the clean diagnostic export.
- **On Adreno 750 (REDMAGIC 9 Pro):** stay on **System Vulkan + Native 720p** (avoid Turnip on Adreno 750).

## Device evidence & pending v1.0.31 retests

**[Build 37](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/tag/v1.0.31-build.37)** builds directly on the community-confirmed build 36 baseline (POCO F5 Pro, POCO X7 Pro, POCO X8 Pro, Tecno Pova 7 Ultra, POCO F5 PT-BR, Galaxy M55 boot, POCO X3 Pro gameplay) without modifying working paths on normal phones.

- **Confirmed working on build 36:**
  - **POCO X7 Pro (Dimensity 8400 Ultra · Mali-G720 MC7):** TU2 green blocks and load crash resolved; reaches menus and gameplay cleanly (`#11` closed, `#25` confirmed).
  - **POCO X8 Pro (Dimensity 8500 Ultra):** TU2 graphical glitches resolved; screenshots confirmed clean (`#23`).
  - **Tecno Pova 7 Ultra (Dimensity 8350 · Mali-G615 MC6):** TU2 and graphics confirmed clean (`#8`); build 37 addresses the external gamepad and `0x822256A0` callback logged there.
  - **POCO F5 (Adreno 725 · Turnip):** Tokyo Games PT-BR ROM works cleanly (`#4`); build 37 improves draw-list persistence (`pipelines.bin`) so startup warmup retains recorded shaders across exits.
  - **POCO X3 Pro (Snapdragon 860 · Adreno 640):** `psoNew=0` on repeat runs, **30 FPS constant** in gameplay and **~20 FPS** in Beatrice cutscene on `@nightxxxxxxxxxxxx`; `@Arsalan7869` still sees a temporary dip to ~9 FPS during the 1,408-draw Beatrice intro before returning to 30 FPS (`#12`).
  - **Samsung Galaxy M55 (Snapdragon 7 Gen 1 · Adreno 644):** launch crash fixed, runs at 15–20 FPS (`#5`); try **540p + 30 FPS + Light Effects ON + Native + System Vulkan** on build 37.
- **Pending real-device confirmation on build 37:**
  - **Retroid Pocket Nova (4:3):** test the new optional **4:3 · Full screen** mode (Native and Xenos) and updated **4:3 · Ver+** pause/fade borders (`#24`).
  - **Trials of St. Lucia ("Create your level"):** retest on TU2 after registering the missing `0x822256A0` callback (`#19`, `#8`).
  - **External Bluetooth/USB gamepads:** retest sticks, triggers, and buttons on Pova 7 Ultra and other Android 15/16 devices (`#8`).
  - **Xiaomi Pad 7 (Adreno 732):** run two sessions on the same driver without clearing cache to verify `Native draw list` and `Native PSO cache loaded` persistence (`#7`).
  - **Motorola Edge 60 Fusion (Dimensity 7300 · Mali-G615 MC2):** still awaiting build 36/37 retest at Gates of Hell (`#26`).

| Device · GPU | Conditions | Observed result | Status on `v1.0.31` (`versionCode 37` · `DI31`) |
|---|---|---|---|
| **POCO F5 Pro · Adreno 730** | Developer baseline: System Vulkan · Native 720p/1080p | 1.0.29: 56.1 FPS avg (min 42.4, 249 s, 0.0 audio underruns/s). `v1.0.31` build 36 verified at 1080p Native; Base 1.0, Avarice, white smoke (`#6`), audio, HUD, controls, saves, and DLC costumes intact. | Developer baseline verified; build 37 preserves identical behavior on `20:9` screens |
| **POCO X7 Pro · Mali-G720 MC7** | Dimensity 8400 Ultra, build 36 (Native, System Vulkan, 720p, TU2) | Standalone TU2 & patched TU2 confirmed working without green blocks or load crashes. | [#11](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/11) (closed) · [#25](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/25) confirmed |
| **POCO X8 Pro · Dimensity 8500 Ultra** | Build 36 (TU2 + System Vulkan / PanVK) | TU2 graphical artifacts confirmed gone; DLCs load. | [#23](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/23) · [#22](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/22) confirmed |
| **Tecno Pova 7 Ultra · Mali-G615 MC6** | Dimensity 8350, Android 16, build 36 (TU2, 1080p, System Vulkan) | TU2 graphics and gameplay confirmed clean; external controller did not respond in build 36 and log hit `0x822256A0`. | [#8](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/8) · retest external controller on build 37 |
| **Vivo I2220 (iQOO 12) · Adreno 750** | Snapdragon 8 Gen 3, Android 15, build 36 (TU2, System Vulkan, 720p) | Main game, TU2, and Dark Forest DLC confirmed working at max performance; *Trials of St. Lucia* "Create your level" hit unresolved `0x822256A0`. | [#19](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/19) · retest *Trials of St. Lucia* on build 37 |
| **POCO F5 · Adreno 725** | Turnip, build 36 (TU2 Tokyo Games PT-BR) | Tokyo Games PT-BR ROM works cleanly without green blocks; requested faster repeat-run shader warmup. | [#4](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/4) · [#6](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/6) · test build 37 async draw-list warmup on repeat runs |
| **Xiaomi Pad 7 · Adreno 732** | Snapdragon 7+ Gen 3, Android 16, build 36 (System & PurpleVK) | Both runs had `stored=0` in build 36 because `pipelines.bin` was not flushed before process exit (`psoMs` spikes up to 1.3–2.8 s on first-pass compiles). | [#7](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/7) · test two runs on same driver in build 37 and check `Native draw list` / `Native PSO cache loaded` |
| **POCO X3 Pro · Adreno 640** | Snapdragon 860, Android 12, build 36 (Native, 540p, 30 FPS, Light Effects) | `psoNew=0` after warmup; constant **30 FPS** in gameplay; **~20 FPS** (`@nightxxxxxxxxxxxx`) to **9 FPS** dip (`@Arsalan7869`, 1,408 draws / 13 resolves) in Beatrice cutscene intro. | [#12](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/12) · gameplay playable at 30 FPS; cutscene GPU load remains hardware-bound on Adreno 640 |
| **Samsung Galaxy M55 · Adreno 644** | Snapdragon 7 Gen 1, Android 16, build 36 | Launch crash resolved; currently 15–20 FPS. | [#5](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/5) · try build 37 at **540p · 30 FPS · Light Effects ON · Native · System Vulkan** |
| **Retroid Pocket Nova · 4:3** | Build 36 (Native 4:3 Ver+) | Pause bleed-through persisted on build 36; requested full 4:3 option. | [#24](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/24) · test **4:3 · Full screen** and updated **Ver+** on build 37 |
| **Motorola Edge 60 Fusion · Mali-G615 MC2** | Dimensity 7300, 8 GB, build 35 (Native 720p, 40 FPS, Light Effects OFF) | 40 FPS stable in gameplay; 7–9 FPS in Virgil in-engine cutscene (`12–18 resolves`) and smoke/touch lock reported on build 35. | [#15](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/15) · [#16](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/16) · [#26](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/26) · retest Gates of Hell on build 37 |
| **REDMAGIC 9 Pro · Adreno 750** | Snapdragon 8 Gen 3, Android 14, `v1.0.30` (System Vulkan, Native 720p) | Intermittent black screen on relaunch/resume and freeze at gate after *Path of Righteousness* in `v1.0.30`. | [#18](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/18) · awaiting retest on build 37 |
| **Odin 2 Portal · Adreno 740** | Snapdragon 8 Gen 2, Android 13, `v1.0.29` | Crash during opening cutscene at 720p. | [#10](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/10) · awaiting retest on build 37 |
| **Samsung Galaxy M35 5G · Mali-G68** | Exynos, earlier build | Confirmed startup after Mali fix (sustained FPS unknown). | [#3](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/3) (closed) |
| **Helio G99 · Mali-G57 MC2 / Mali-G52** | Entry-level Mali | ~7 FPS on Helio G99; build 37 routes Mali-G52 to shared vertex path + 540p/Xenos safe defaults. | Experimental only |

## Reporting a result

[Open an issue](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new/choose) or reply to the original thread. In `v1.0.31`, open **Updates & Support → Export Clean Diagnostic (.txt)** to attach a sanitized diagnostic summary (`DI31` + `sid=`, paths redacted) without exposing saves, game files, or personal directories.

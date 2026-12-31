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

**[Build 36](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/tag/v1.0.31-build.36)** was tested on a POCO F5 Pro with Native, 1080p and System Vulkan. 60 FPS was the selected limit. The tester reported a good result. Earlier measurements below belong to the builds indicated.

- **TU2 on POCO X7 Pro, POCO X8 Pro, iQOO 12, AYN Thor and Tecno Pova 7 Ultra** · Check for green blocks in the intro, then try starting and loading a game. Keep the same driver for your first test (#8, #11, #19, #23, #25).
- **Motorola Edge 60 Fusion** · Build 35 reached 40 FPS in gameplay but dropped to 7–9 FPS in the scene with Virgil. Check smoke, picture and controls separately at the Gates of Hell, then share the build 36 diagnostic if the slowdown persists (#26).
- **Retroid Pocket Nova** · Compare pause and video borders in Native 4:3 Ver+ and Original 16:9. The first boss report still needs a short recording or steps to reproduce (#24).

### Earlier observations

- On build 33 the REDMAGIC 9 Pro hit a graphics startup crash (#18). Build 35 prepares the affected graphics programs before installation. Check repeated launches and the upgrades screen separately.
- Build 33 logs from the POCO F5, Tecno Pova 7 Ultra, POCO X7 Pro, iQOO 12 and POCO X8 Pro showed a shared startup problem with TU2 (#4, #8, #11, #19, #22). Build 35 restores missing startup steps. Please test the same files. Only use Disable TU2 Patch if you installed a separate patch over Base.
- On the POCO X3 Pro, Native mode ran on build 33 but cutscenes still slowed down (#12). Try Native, System Vulkan, 540p and 30 FPS. Stable 30 FPS is a target.

| Device · GPU | Conditions | Observed result | Retest on `v1.0.31` (`versionCode 36` · `DI31`) |
|---|---|---|---|
| **POCO F5 Pro · Adreno 730** | Developer baseline: System Vulkan · Native 720p (Base 1.0) | 1.0.29: 56.1 FPS avg (min 42.4, 249 s, 0.0 audio underruns/s). `v1.0.31` local baseline: Base 1.0, Avarice, white smoke (`#6`) gone, audio, HUD, controls, saves, and DLC costumes verified. | Developer baseline verified; TU2 expansion testing pending external confirmation |
| **REDMAGIC 9 Pro · Adreno 750** | Snapdragon 8 Gen 3, Android 14, `v1.0.30` (System Vulkan, Native 720p) | Booted on System driver; recordings showed intermittent black screen at 48–60 guest FPS on relaunch/resume and a freeze at the gate after *Path of Righteousness* reward. | [#18](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/18) · test clean relaunch, pause/resume, and export clean `.txt` diagnostic (`DI31`) if it recurs |
| **Xiaomi Pad 7 · Adreno 732** | Snapdragon 7+ Gen 3, `v1.0.30 r3` | Mr. Purple T31 v1 ran smoothly (~60 FPS, minor area hitch); System driver dropped to 0–10 FPS in cutscenes and stuttered on enemies/area transitions. | [#7](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/7) · custom Turnip profile preserved on upgrade; optional second-pass System driver test + clean diagnostic export |
| **POCO X3 Pro · Adreno 640** | Snapdragon 860, Android 12, `v1.0.30 r3` | `AllocateStack` crash resolved (`errors=0`, reached intro); ~6 FPS under Xenos. Native DiligentCore initialized cleanly on Adreno 640 (`warmup ms=23`). | [#12](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/12) · test `v1.0.31` Native + 540p + 30 FPS + Light Effects (System Vulkan) |
| **Motorola Edge 60 Fusion · Mali-G615 MC2** | Dimensity 7300, 8 GB, `v1.0.30` (Native 720p, 30 FPS, Light Effects OFF) | 30 FPS stable in combat; 7–8 FPS in Beatrice close-up; Light Effects ON performed worse; save-load smoke also reported on `r2`. | [#15](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/15) · [#16](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/16) · [#26](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/26) · retest Native 720p at 40 FPS with Light Effects off |
| **Tecno Pova 7 Ultra · Mali-G615 MC6** | Dimensity 8350, Android 16, 8 GB, `v1.0.30` | Reporter confirmed 60 FPS and *The Dark Forest* DLC working. | [#8](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/8) · keep working setup; optional TU2 patch test on `v1.0.31` |
| **TU2 (`default.xexp` / standalone TU2)** | Base + `default.xexp` (`#19`), POCO X7 Pro (`#11`), Adreno 725 PT-BR (`#4`) | Crash after installing `default.xexp` (`#19`) / TU2 `0xD02` (`#4`, `#11`) in earlier builds. | [#19](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/19) · [#11](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/11) · [#4](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/4) · retest TU2 videos and starting a game on build 36; **Disable TU2 Patch** applies only to a separate patch over Base |
| **POCO F5 · Adreno 725** | `v1.0.28–29`, Turnip | Frame pacing, black screen, and lingering menu smoke reported in different runs. | [#1](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1) · [#6](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/6) · retest `v1.0.31` |
| **Odin 2 Portal · Adreno 740** | Snapdragon 8 Gen 2, Android 13, `v1.0.29` | Crash during opening cutscene at 720p. | [#10](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/10) · retest `v1.0.31` System Vulkan 720p |
| **Samsung Galaxy M55 · Adreno 644** | Snapdragon 7 Gen 1, Android 16, `v1.0.28` | Crash on launch with System and Turnip. | [#5](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/5) · retest `v1.0.31` System Vulkan + clean diagnostic export |
| **Samsung Galaxy M35 5G · Mali-G68** | Exynos, earlier build | Confirmed startup after Mali fix (sustained FPS unknown). | [#3](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/3) · check gameplay |
| **Helio G99 · Mali-G57 MC2** | MediaTek Helio G99, community report | ~7 FPS even when booting — below minimum for smooth play. | [#3](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/3) · experimental only |

## Reporting a result

[Open an issue](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new/choose) or reply to the original thread. In `v1.0.31`, open **Updates & Support → Export Clean Diagnostic (.txt)** to attach a sanitized diagnostic summary (`DI31` + `sid=`, paths redacted) without exposing saves, game files, or personal directories.

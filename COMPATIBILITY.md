# 📱 Community Device Compatibility Matrix

Help grow this list! Test the **[Latest APK](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/latest)** on your Android phone, tablet, or handheld and submit your results in **[Issue #1 (Device Compatibility Thread)](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1)** or via Pull Request.

### Legend
- ✅ **Playable** — Boots into gameplay, controls & audio work cleanly
- 🟡 **In-Game (Issues)** — Boots into gameplay with noticeable drops, graphical glitches, or driver quirks
- 🧪 **Testers Wanted** — Waiting for community reports on this hardware

---

## 🔥 Qualcomm Snapdragon (Adreno)

| Device | SoC / GPU | Android / OS | Driver | Profile | Avg FPS | Audio | Status | Tester |
|---|---|---|---|---|---|---|---|---|
| **POCO F5 Pro** | Snapdragon 8+ Gen 1 / Adreno 730 | Android 15 (HyperOS) | System Vulkan & Turnip | 720p Native (`v1.0.29`) | **56.1 FPS avg** (42.4 min, 0 stutters >100 ms) | Clean (`0.0` underruns) | ✅ Playable | Maintainer (`v1.0.29`) |
| **POCO F5** | Snapdragon 7+ Gen 2 / Adreno 725 | Android 15 | Turnip v27.0.0-R3 | Balanced · 720p | Unstable (`v1.0.28`) | Clean | 🧪 Retesting `v1.0.29` | [Issue #1](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1) (Native + Safe Mode) |
| **Odin 2 Portal** | Snapdragon 8 Gen 2 / Adreno 740 | Android 13 | System / Turnip | 720p / 1080p | Black screen (`v1.0.28`) | — | 🧪 Retesting `v1.0.29` | [Issue #3](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/3) (Surface init fix) |
| *Your Snapdragon 8 Elite device* | Snapdragon 8 Elite / Adreno 830 | Android 15 | System / Turnip | 1080p | — | — | 🧪 Testers Wanted | [Report here](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1) |
| *Your Snapdragon 8 Gen 3 device* | Snapdragon 8 Gen 3 / Adreno 750 | Android 14–15 | System / Turnip | 1080p | — | — | 🧪 Testers Wanted | [Report here](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1) |
| *Retroid Pocket 5 / SD 865 / 870* | Snapdragon 865/870 / Adreno 650 | Android 13–14 | Turnip | 720p | — | — | 🧪 Testers Wanted | [Report here](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1) |

## ⚡ MediaTek Dimensity / Helio / Samsung Exynos / Google Tensor (Non-Adreno)

| Device | SoC / GPU | Android / OS | Driver | Profile | Avg FPS | Audio | Status | Tester |
|---|---|---|---|---|---|---|---|---|
| **Xiaomi 2510DRA23L** | MediaTek MT6789 (Helio G99) / Mali-G57 | Android 16 (API 37) | System Vulkan | Balanced · 720p | Crash on Play (`v1.0.28`) | — | 🧪 Retesting `v1.0.29` | [Issue #3](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/3) (Mali Vulkan + SW BC) |
| *Dimensity 8100 / 8300 / 9200 / 9300 / 9400* | Mali / Immortalis | Android 13–15 | System Vulkan | 720p | — | — | 🧪 Testers Wanted | [Report here](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1) |
| *Galaxy S22 / S24 (Exynos 2200 / 2400)* | Xclipse (RDNA) | Android 14–15 | System Vulkan | 720p | — | — | 🧪 Testers Wanted | [Report here](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1) |
| *Google Pixel 7 / 8 / 9* | Tensor G2–G4 / Mali | Android 14–15 | System Vulkan | 720p | — | — | 🧪 Testers Wanted | [Report here](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1) |

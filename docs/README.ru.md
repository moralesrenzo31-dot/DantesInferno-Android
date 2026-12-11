# Dante's Inferno — Нативный порт для Android (ARM64 / Vulkan)

<p align="center">
  <strong>🌐 Language / Idioma / Язык:</strong><br/>
  <a href="../README.md">🇺🇸 English</a> ·
  <a href="README.es.md">🇪🇸 Español</a> ·
  <a href="README.pt.md">🇧🇷 Português</a> ·
  <strong>🇷🇺 Русский</strong>
</p>

<p align="center">
  <img src="../android/app/src/main/res/drawable-nodpi/title_screen.jpg" alt="Dante's Inferno Android Port" width="640" />
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Платформа-Android%20ARM64-3DDC84?style=for-the-badge&logo=android&logoColor=white" alt="Android ARM64" />
  <img src="https://img.shields.io/badge/Графика-Vulkan%20%2B%20Turnip-E44D26?style=for-the-badge&logo=vulkan&logoColor=white" alt="Vulkan + Turnip" />
  <img src="https://img.shields.io/badge/Аудио-OpenSL%20ES-007ACC?style=for-the-badge" alt="OpenSL ES" />
  <img src="https://img.shields.io/badge/Android%2015-16%20КБ%20выравнивание-8A2BE2?style=for-the-badge" alt="16 KB" />
  <img src="https://img.shields.io/badge/Recomp-ReXGlue%20v0.10.0-C83B30?style=for-the-badge" alt="ReXGlue" />
</p>

Нативный порт **Dante's Inferno** (Xbox 360) для **Android (ARM64-v8a)** на основе статической рекомпиляции с использованием [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), SDL3, Vulkan и опциональной поддержкой драйверов Turnip/Mesa через AdrenoTools.

В отличие от традиционных эмуляторов и JIT, статическая рекомпиляция заранее переводит код PowerPC Xbox 360 в оптимизированный нативный код AArch64 (`-O3` + NEON + ThinLTO).

> [!IMPORTANT]
> **Файлы игры НЕ включены в этот репозиторий и APK.**
> Проект содержит **только лаунчер и нативную среду выполнения для Android**. Игровые файлы **Dante's Inferno (Xbox 360)** (`.iso` или распакованную папку с `default.xex` и `bigfile*.viv`) пользователь предоставляет отдельно из собственной легальной копии.

---

## ✨ Что нового в `v1.0.18`

### 🚀 Глубокие оптимизации производительности
- **Нативный Android ADPF (`APerformanceHintSession`) + `GameManager.setGameState`**: регистрирует критические потоки (`Presentation`, `GPU Commands`, `Main XThread`, `SDLThread`) в системном PowerHAL для повышения частот Big/Prime-ядер в бою.
- **Прямое пробуждение CPU↔GPU через Linux `futex` (~5 мкс)**: устраняет тысячи слепых ожиданий по таймеру между `Presentation` и `GPU Commands`.
- **Оптимизации конвейера Vulkan Xenos**:
  - `clear_memory_page_state = false` — сохраняет кэш страниц геометрии и текстур в `SharedMemory` между кадрами (с рабочими ARM64 `ESR_EL1` write-watch).
  - `vulkan_submit_on_primary_buffer_end = false` — объединяет отрисовку кадра и снижает лишние сбросы тайловой памяти (GMEM) на мобильных GPU Adreno.
  - Подавление бесконечного пересоздания swapchain (`VK_SUBOPTIMAL_KHR`) в альбомном режиме Android.
  - Постоянный дисковый `VkPipelineCache` + асинхронная компиляция шейдеров на LITTLE-ядрах (`0..3`) без фризов и пропусков кадров.
- **Событийный `RexTimerQueue`** и **стабильное аудио OpenSL ES `512` сэмплов** с изоляцией `RwAudioCore Dac` на ядрах `0..5`.

### 🎮 2 оптимизированных профиля
Переключение в **1 касание** прямо в лаунчере:
1. **Сбалансированный · 720p** (средне-высокий класс): максимальная плавность и температурный запас.
2. **Качество · 1080p** (флагманы): чёткие 1080p, увеличенный кэш текстур (`768/1024 МБ`) и частота экрана 120 Гц.

### ⚔️ Обновлённый лаунчер и минималистичный HUD
- Полноэкранный лаунчер, локализация интерфейса приложения на **Русский**, **Английский** и **Испанский**.
- Новый минималистичный сенсорный HUD (`DanteSigilButtonView`): дымчатое стекло (~88% прозрачности), тонкие золотые/багровые контуры, гравированные символы Косы и Креста, готические триггеры, лёгкие стики, цельная крестовина и счётчик FPS без рамки.

---

## 📱 Системные требования

| Параметр | Минимум | Рекомендуется |
|---|---|---|
| **ОС** | Android 8.0 (API 26) | Android 12–15 (API 31+, поддержка ADPF) |
| **Архитектура** | ARM 64-bit (`arm64-v8a`) | ARMv8.2-A / ARMv9 |
| **SoC** | Snapdragon 865 / 870 / Dimensity 8100 | Snapdragon 8+ Gen 1 / 8 Gen 2 / 8 Gen 3 / 8 Elite |
| **GPU** | Vulkan 1.1+ (Adreno 6xx / Mali / Xclipse) | Adreno 7xx / 8xx (системный Vulkan или Turnip) |
| **ОЗУ** | 6 ГБ | 8 ГБ и выше |
| **Память** | ~8 ГБ свободно для вашей копии игры | UFS 3.0+ |

---

## 🕹️ Установка и запуск

1. **Скачайте APK лаунчера** (`dantes_inferno_arm64.apk`) из раздела [Releases](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases).
2. **Установите APK** на устройство Android ARM64 и выдайте разрешение на доступ к файлам.
3. **Добавьте собственную легальную копию** *Dante's Inferno (Xbox 360)* отдельно:
   - Выберите `.iso` прямо в лаунчере, **либо**
   - Поместите распакованную папку игры (`default.xex` и `bigfile0.viv`) в `/sdcard/DantesInferno/game`.
4. **Выберите профиль** (`720p` или `1080p`) и нажмите **Запустить игру**.

---

## 💬 Обратная связь

Если вы протестировали порт на своём устройстве, **[создайте Issue с отзывом](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new?template=feedback_report.md)** — укажите модель телефона, процессор (SoC), версию Android, драйвер GPU, выбранный профиль и ваши наблюдения по FPS, звуку и HUD!

---

## 🙏 Благодарности и правовая информация
- Построен на базе [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), SDL3, [libadrenotools](https://github.com/bylaws/libadrenotools) и форка [vladector/Dantes-inferno-Android](https://github.com/vladector/Dantes-inferno-Android).
- *Dante's Inferno* является торговой маркой Electronic Arts / Visceral Games. Данный репозиторий **не содержит защищённых авторским правом файлов игры**.

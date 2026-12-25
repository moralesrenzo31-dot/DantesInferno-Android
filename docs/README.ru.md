# Dante's Inferno — Нативный порт для Android (ARM64 / Vulkan)

<p align="center">
  <strong>🌐 Language / Idioma / Язык:</strong><br/>
  <a href="../README.md">🇺🇸 English</a> ·
  <a href="README.es.md">🇪🇸 Español</a> ·
  <a href="README.pt.md">🇧🇷 Português</a> ·
  <strong>🇷🇺 Русский</strong>
</p>

<p align="center">
  <img src="cover_banner.png" alt="Dante's Inferno Нативный порт Android ARM64" width="860" />
</p>

<p align="center">
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/latest">
    <img src="https://img.shields.io/badge/⬇️_Скачать_APK-v1.0.29_(ARM64)-B92C20?style=for-the-badge" alt="Скачать APK" />
  </a>
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1">
    <img src="https://img.shields.io/badge/🧪_Сообщить_FPS-Issue_%231-D4A762?style=for-the-badge" alt="Сообщить FPS" />
  </a>
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/discussions">
    <img src="https://img.shields.io/badge/💬_Обсуждения-Перейти-2F6F4E?style=for-the-badge" alt="Обсуждения" />
  </a>
</p>

<p align="center">
  <a href="FAQ.md"><strong>❓ FAQ и гайд по Turnip</strong></a> ·
  <a href="../COMPATIBILITY.md"><strong>📱 Таблица совместимости</strong></a> ·
  <a href="../CHANGELOG.md"><strong>📋 История изменений</strong></a>
</p>

Нативный порт **Dante's Inferno** (Xbox 360) для **Android (ARM64-v8a)** на основе статической рекомпиляции с использованием [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), SDL3, Vulkan и опциональной поддержкой драйверов Turnip/Mesa через AdrenoTools.

В отличие от традиционных эмуляторов и JIT, статическая рекомпиляция заранее переводит код PowerPC Xbox 360 в оптимизированный нативный код AArch64 (`-O3` + NEON + ThinLTO).

> [!IMPORTANT]
> **Файлы игры НЕ включены в этот репозиторий и APK.**
> Проект содержит **только лаунчер и нативную среду выполнения для Android**. Игровые файлы **Dante's Inferno (Xbox 360)** (`.iso` или распакованную папку с `default.xex` и `bigfile*.viv`) пользователь предоставляет отдельно из собственной легальной копии.

---

## 📸 Скриншоты из игры (`v1.0.29` · Нативный Vulkan на POCO F5 Pro)

<p align="center">
  <table>
    <tr>
      <td align="center"><img src="screenshots/v1.0.29_intro_ea_60fps.jpg" alt="Dante's Inferno Android v1.0.29 Заставка 60 FPS" width="290" /><br/><sub><b>60 FPS (17 мс)</b> — Заставка на весь экран без чёрных рамок</sub></td>
      <td align="center"><img src="screenshots/v1.0.29_title_screen_60fps.jpg" alt="Dante's Inferno Android v1.0.29 Титульный экран 60 FPS" width="290" /><br/><sub><b>60 FPS (17 мс)</b> — Титульный экран 20:9</sub></td>
      <td align="center"><img src="screenshots/v1.0.29_main_menu_60fps.jpg" alt="Dante's Inferno Android v1.0.29 Главное меню 60 FPS" width="290" /><br/><sub><b>60 FPS (17 мс)</b> — Главное меню и сенсорный HUD</sub></td>
    </tr>
  </table>
  <table>
    <tr>
      <td align="center"><img src="screenshots/v1.0.29_native_combat_cross_60fps.png" alt="Dante's Inferno Android v1.0.29 Нативный Vulkan 60 FPS" width="440" /><br/><sub><b>60 FPS (17 мс)</b> — Бой в круге Жадности с эффектами Креста (Нативный Vulkan)</sub></td>
      <td align="center"><img src="screenshots/v1.0.29_native_combat_boss_60fps.png" alt="Dante's Inferno Android v1.0.29 Нативный Vulkan 60 FPS Бой" width="440" /><br/><sub><b>60 FPS (17 мс)</b> — Тяжёлый бой с несколькими врагами, 20:9 Ultrawide Hor+</sub></td>
    </tr>
    <tr>
      <td align="center"><img src="screenshots/v1.0.29_native_greed_arena_60fps.png" alt="Dante's Inferno Android v1.0.29 Нативный Vulkan 60 FPS Арена" width="440" /><br/><sub><b>60 FPS (17 мс)</b> — Золотое колесо Жадности и сенсорный HUD</sub></td>
      <td align="center"><img src="screenshots/v1.0.29_native_greed_door.png" alt="Dante's Inferno Android v1.0.29 Нативный Vulkan" width="440" /><br/><sub><b>Нативный Vulkan</b> — Полный экран без рамок и корректное освещение</sub></td>
    </tr>
  </table>
</p>

---

## ✨ Что нового в `v1.0.29`

### ⚡ Опциональный нативный рендерер Vulkan (DiligentCore) и плавность кадров
- **Новый экспериментальный нативный рендерер Vulkan** *(Настройки → Графика → Нативный рендерер, требуется перезапуск; по умолчанию остаётся Xenos)*: отложенный захват изображения и асинхронная презентация, корректная обработка `VK_SUBOPTIMAL_KHR` (`IDENTITY`), частичные `Clear`/`Resolve`, трафарет и глубина `D24`, сохранение кэша пайплайнов в фоне и кэширование SRB/текстур.
- **Измерено на POCO F5 Pro (720p Нативный):** в среднем **56,10 FPS** (медиана 56,73), **0 фризов > 100 мс** и чистый звук (`0,0 underruns/s`).

### 🌐 Мультиязычный лаунчер и исправления совместимости (Issues #1 и #3)
- **4 языка интерфейса лаунчера:** **Русский, English, Español и Português**.
- **Безопасный режим Turnip / Adreno (`noubwc,nolrz`):** переключатель в *Настройки → Графика* против чёрных экранов на Adreno 6xx и Turnip v27 (Issue #1).
- **Исправления для Mali / без аппаратного BC и Android 13 (Issue #3):** снято обязательное требование `geometryShader`/`fillModeNonSolid` при инициализации Vulkan, добавлено декодирование текстур BC1/2/3/5 на CPU в нативном рендерере, исправлен порядок задания размера поверхности (Odin 2 Portal Android 13) и добавлен безопасный откат кнопок громкости.

---

## ✨ Изменения `v1.0.28`

### 🚀 Глубокие оптимизации движка, Vulkan GPU и аудио
- **`VkCmdBatcher` v2 для Adreno TBDR + аппаратные таймстампы GPU**: объединяет раздробленные `VkRenderPass` через привязки compute и загрузки текстур со строгим отслеживанием зависимостей, снижая лишние сбросы GMEM на Adreno и измеряя реальное время GPU (`VK_QUERY_TYPE_TIMESTAMP`).
- **Нативное ARM64-ускорение всех DSP-ядер `RwAudioCore Dac`**: все 12 тяжёлых программных аудиоядер (микшеры PCM16/F32 и фильтры Chamberlin SVF) переведены на нативный AArch64 FMA, плюс резерв `48` блоков (~256 мс) и OpenSL ES `512` сэмплов для чистого звука в бою и кат-сценах.
- **Нативный Android ADPF + `futex`-синхронизация + полный экран**: удержание частот Big/Prime, прямое пробуждение CPU↔GPU, полноэкранный вывод без чёрной рамки (`present_safe_area = 100`), постоянный `VkPipelineCache` и асинхронная компиляция шейдеров на LITTLE-ядрах.

### 🛡️ Исправления переключения приложений и кнопок громкости
- **Без зависания при сворачивании и возврате в игру**: вместо остановки `AudioSystem`/`XmaDecoder` используется плавное приглушение звука (`SetAudioUserMuted`) и асинхронное сохранение кэша пайплайнов с чистым переподключением Vulkan-поверхности.
- **Кнопки громкости без лагов и вылетов**: панель громкости HyperOS/Android больше не вызывает `SDLActivity.nativePause()` и пересоздание swapchain, а кнопки громкости напрямую управляют `AudioManager.STREAM_MUSIC`.

### 🎮 2 оптимизированных профиля
Переключение в **1 касание** прямо в лаунчере:
1. **Сбалансированный · 720p** (средне-высокий класс): максимальная плавность и температурный запас.
2. **Качество · 1080p** (флагманы): чёткие 1080p, увеличенный кэш текстур (`768/1024 МБ`) и частота экрана 120 Гц.

### ⚔️ Обновлённый лаунчер и минималистичный HUD
- **Единая свайп-кнопка магии (`LB`)**: выбор и применение 4 способностей (`Y`/`B`/`A`/`X`) одним свайпом, круглые метки клавиш Xbox на каждой кнопке и быстрая кнопка скрытия/показа HUD.
- **Надёжный мультитач и масштаб до 220%**: отслеживание `activePointerId` и автосброс `releaseAllInputs()` устраняют залипание стиков и кнопок, расширенные невидимые зоны касания, исправленный Z-порядок (`LT`/`LB` поверх стика) и настройка размера кнопок **60%–220%**.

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

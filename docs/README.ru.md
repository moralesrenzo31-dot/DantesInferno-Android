# Dante's Inferno — Нативный порт для Android (ARM64 / Vulkan)

Эту сборку для Android поддерживает [@moralesrenzo31-dot](https://github.com/moralesrenzo31-dot). Пожалуйста, делитесь [официальной ссылкой на APK и обновления](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/latest). Файлы игры в APK не входят.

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
    <img src="https://img.shields.io/badge/⬇️_Скачать_APK-v1.0.31_build_37_(ARM64)-B92C20?style=for-the-badge" alt="Скачать APK" />
  </a>
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new/choose">
    <img src="https://img.shields.io/badge/🧪_Сообщить_FPS-GitHub-D4A762?style=for-the-badge" alt="Сообщить FPS" />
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

## ✨ Что нового в `v1.0.31` (`versionCode 37`)

**[Сборка 37](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/tag/v1.0.31-build.37)** · Установите APK поверх текущей версии (сохраняет сейвы, настройки, драйверы и DLC). Добавлен опциональный режим **4:3 · Во весь экран** только для экранов 4:3 (`#24`, скрыт на обычных телефонах `16:9`/`20:9`), исправлены ввод и фокус внешних геймпадов (`#8`), добавлен отсутствующий колбэк TU2 `0x822256A0` из *Trials of St. Lucia* (`#19`, `#8`), а список шейдеров/пайплайнов (`pipelines.bin`) теперь асинхронно сохраняется каждые 120 мс вместе с контрольной точкой PSO через 5 с для прогрева при следующем запуске (`#7`, `#4`).

- **SHA-256 APK (`dantes_inferno_arm64.apk`):** `63c667cd2e2cc31ca40e98690b6ba3b54689a93efe19896486e7dd7f84503300` (`39 806 753` байт, выравнивание ELF `16 KiB` для Base и TU2, совместимая подпись v2).
- **Обновлённый лаунчер в консольном стиле (4 языка), «Моё устройство», атомарный бэкап сохранений и экспорт чистой диагностики (`DI31` + `sid=`):** автонастройка только при чистой установке с сохранением настроек и Turnip при обновлении, проверка конфликтов и откат при ошибке восстановления `.zip`.
- **Исправления TU2 (#4, #11, #17, #19) и восстановления поверхности/кэша PSO (#18, #7, #12, #15, #16):** регистрация отсутствующих функций TU2 (`0x82531488`, `0x82531470`, `0x825B4998..E0`), удаление ошибочного `sub_8295BDB8`, импорт STFS/`.zip`, безопасное отключение `default.xexp` без потери сохранений, исправление восстановления Vulkan swapchain на Android 14 и сохранение `VkPipelineCache` на системном драйвере. Проверено на POCO F5 Pro; внешние устройства ожидают повторной проверки.

---

## ✨ Изменения в версии 1.0.30 (`r3` · `versionCode 32`)

- **Единый селектор рендерера и безопасное восстановление:** выбор между **Авто**, **Нативным** и **Эмуляцией (Xenos)** в *Настройки → Графика* (с сохранением прежнего выбора при обновлении), отображение реально активного рендерера в меню паузы и **Восстановление при следующем запуске** (или автоматический разовый запуск в `540p / 30 FPS / системный Vulkan / альтернативный рендерер` после двух прерванных стартов) без перезаписи ваших настроек.
- **Расширенный фильтр белого дыма при загрузке сохранения (`SmokeGuard` r3 · [#6](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/6), [#16](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/16)):** обрабатывает движущийся видеофон меню позади 3D-сцены, перевёрнутые плоскости яркости, раздельные проходы и батчи до 384 индексов в обоих рендерерах. Проверено на POCO F5 Pro; тикет остаётся открытым до подтверждения на устройствах сообщества (`START` → `B` сохраняется как запасной вариант).
- **Изоляция GPU-кэша (`GraphicsCacheEpoch`), менеджер DLC и установка `default.xexp` ([#8](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/8), [#14](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/14), [#17](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/17)):** автоматическая ротация старых кэшей шейдеров при обновлении APK или ОС без удаления сохранений, DLC и настроек; импорт DLC (костюмы Base 1.0 проверены на POCO F5 Pro, *The Dark Forest* подтверждён сообществом; *Trials of St. Lucia* работает только офлайн и может запрашивать Xbox Live); добавлена кнопка **Установить default.xexp** для заранее распакованного патча TU2.
- **Исправление старта TU2 `0xD02`, защита памяти POCO X3 Pro и оптимизации Mali ([#4](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/4), [#7](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/7), [#11](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/11), [#12](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/12), [#15](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/15)):** восстанавливает инициализатор TU2 перед `sub_82412530`, защищает страницы стека и смещённые `mmap` на Android 12, пропускает подготовку крупных `mip 0` в режиме *Лёгкие эффекты*, переиспользует до 4 МиБ буфера декодирования BC и расширяет потоки на чипах `6+2`.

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

> [!WARNING]
> **Прочитайте перед загрузкой:** *Dante's Inferno* — требовательная игра для **Xbox 360**. **Бюджетные смартфоны (например, Helio G99 / Mali-G57) НЕ обеспечивают плавную игру** (по отчётам сообщества около **~7 FPS**, даже если игра запускается). Даже на среднебюджетных чипах возможны сильные просадки в тяжёлых кат-сценах. Соответствие минимальным требованиям не гарантирует 30 или 60 FPS.

| Требование | Минимум (экспериментально / тесты) | Рекомендуется (играбельно 720p–1080p) |
|---|---|---|
| **ОС** | Android 8.0+ (API 26) | Android 12–15+ (API 31+, поддержка ADPF) |
| **Архитектура** | ARM 64-bit (`arm64-v8a`) + сенсорный экран | ARMv8.2-A / ARMv9 (ядра Big + Prime) |
| **Процессор (SoC)** | Средний класс 64-bit (уровень Dimensity 7300 / Snapdragon 7+ Gen 2 / 860) | Snapdragon 8+ Gen 1 / 8 Gen 2+ или Dimensity 8350+ |
| **GPU** | Vulkan 1.1+ (Adreno 6xx / Mali-G68 / Mali-G615 MC2) | Adreno 7xx+ или Mali-G615 MC6+ (системный Vulkan или Turnip) |
| **ОЗУ** | 6–8 ГБ | **8 ГБ и выше** |
| **Память** | ~8 ГБ под вашу копию игры + запас для кэша и распаковки | Внутренняя память UFS 3.0+ |

**Начальная настройка:** начните с **системного Vulkan** в **720p** (на слабых устройствах попробуйте **540p**; переходите на **1080p** только после проверки тяжёлой сцены). На **Mali** протестируйте **Лёгкие эффекты** в **Нативном рендерере** и перезапустите игру. На **Adreno** совместимый драйвер Turnip проверяйте отдельно.

---

## 🕹️ Установка и запуск

1. **Скачайте APK лаунчера** (`dantes_inferno_arm64.apk`) из раздела [Releases](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases).
2. **Установите APK** на устройство Android ARM64 и выдайте разрешение на доступ к файлам.
3. **Добавьте собственную легальную копию** *Dante's Inferno (Xbox 360)* отдельно:
   - Выберите `.iso` прямо в лаунчере, **либо**
   - Поместите распакованную папку игры (`default.xex`, `bigfile0.viv` и `bigfile1.viv`) в `/sdcard/DantesInferno/game`.
4. **Выберите профиль** (`720p` или `1080p`) и нажмите **Запустить игру**.

---

## 💬 Проверенные устройства и реальные отчёты сообщества

Ниже приведены **реальные результаты** с устройства разработчика и отчётов сообщества, чтобы вы могли оценить возможности своего телефона **до загрузки**. Сторонние устройства проверялись на более ранних сборках (`v1.0.28`–`v1.0.29`) и ждут повторной проверки на `v1.0.30`.

| Устройство | SoC / GPU | Драйвер / Рендерер | Наблюдаемый результат (версия) | Статус и заметки |
|---|---|---|---|---|
| **POCO F5 Pro** | Snapdragon 8+ Gen 1 · Adreno 730 | Системный Vulkan · Нативный 720p | **56,1 FPS в среднем** (мин. 42,4 за 249 с, `v1.0.29`); DLC-костюмы Base 1.0 и `1.0.30 r3` проверены | ✅ База разработки (обновление `1.0.30 r3` проверено) |
| **Tecno Pova 7 Ultra** | Dimensity 8350 · Mali-G615 MC6 (8 ГБ) | Системный Vulkan | **60 FPS** и DLC *The Dark Forest* подтверждены (`v1.0.30`) | ✅ Играбельно (проверить `default.xexp` на `1.0.30 r3` · [#8](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/8)) |
| **Xiaomi Pad 7** | Adreno 732 | Turnip Mr Purple T31v1 / Системный | **~60 FPS большую часть времени** с Turnip; статтеры на системном (`v1.0.29`) | ✅ Играбельно с Turnip ([#7](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/7) · ждём `1.0.30 r3`) |
| **POCO F5** | Snapdragon 7+ Gen 2 · Adreno 725 | Turnip / Системный | Работает на Base; чёрный экран с PT-BR TU2 (`#4`) и дым меню (`#6`) (`v1.0.28–29`) | ⚠️ Играбельно с оговорками ([#1](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1), [#4](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/4), [#6](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/6) · проверить `1.0.30 r3`) |
| **Motorola Edge 60 Fusion** | Dimensity 7300 · Mali-G615 MC2 (8 ГБ) | Системный Vulkan · Нативный 720p (лимит 30 FPS, Лёгкие эффекты ВЫКЛ) | **Стабильные 30 FPS в бою**, падения до **7–8 FPS** в тяжёлой сцене с Беатриче (`v1.0.30`) | ⚠️ Средний Mali ([#15](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/15), [#16](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/16) · проверить `1.0.30 r3`) |
| **REDMAGIC 9 Pro** | Snapdragon 8 Gen 3 · Adreno 750 | Системный Vulkan · 720p | Запускается на системном драйвере; периодический чёрный экран / зависание при прокачке (`v1.0.30`) | 🔧 Расследуется ([#18](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/18) · проверить восстановление в `1.0.30 r3`) |
| **Samsung Galaxy M35 5G** | Exynos · Mali-G68 | Системный Vulkan | Подтверждён запуск после исправления для Mali (длительный FPS не измерен) | 🧪 Запускается ([#3](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/3) · нужны тесты геймплея) |
| **Устройство на Helio G99** | MediaTek Helio G99 · Mali-G57 MC2 | Системный Vulkan | **Сообщалось о ~7 FPS** (сообщество) | ❌ Бюджетный GPU — неиграбельно плавно ([#3](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/3)) |
| **POCO X7 Pro** | Dimensity 8400 Ultra · Mali-G720 MC7 | Системный / Panfrost (TU2) | Чёрный экран (Xenos) / вылет (Нативный) на `v1.0.29` | 🔧 Расследуется ([#11](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/11) · перепроверить `v1.0.30`) |
| **POCO X3 Pro** | Snapdragon 860 · Adreno 640 (Android 12) | Системный / Custom | Зависание после логотипа EA (Системный) / чёрный экран (Custom) на `v1.0.29` | 🔧 Расследуется ([#12](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/12) · перепроверить `v1.0.30`) |
| **Odin 2 Portal** | Snapdragon 8 Gen 2 · Adreno 740 (Android 13) | 720p | Вылет во вступительной кат-сцене (`v1.0.29`) | 🔧 Расследуется ([#10](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/10) · перепроверить `v1.0.30`) |
| **Samsung Galaxy M55** | Snapdragon 7 Gen 1 · Adreno 644 (Android 16) | Системный / Turnip | Вылет при запуске (`v1.0.28`) | 🔧 Расследуется ([#5](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/5) · перепроверить `v1.0.30`) |

[Полная таблица совместимости и настройки](../COMPATIBILITY.md) · [Отправить свой отчёт](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new/choose)

Укажите модель, SoC/GPU, Android, драйвер, Base или TU2, рендерер, разрешение, лимит FPS и сцену (первый и повторный запуск).

---

## 🙏 Благодарности и правовая информация
- Построен на базе [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), SDL3, [libadrenotools](https://github.com/bylaws/libadrenotools) и форка [vladector/Dantes-inferno-Android](https://github.com/vladector/Dantes-inferno-Android).
- *Dante's Inferno* является торговой маркой Electronic Arts / Visceral Games. Данный репозиторий **не содержит защищённых авторским правом файлов игры**.

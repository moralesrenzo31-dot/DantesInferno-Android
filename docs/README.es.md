# Dante's Inferno — Port Nativo para Android (ARM64 / Vulkan)

<p align="center">
  <strong>🌐 Language / Idioma / Язык:</strong><br/>
  <a href="../README.md">🇺🇸 English</a> ·
  <strong>🇪🇸 Español</strong> ·
  <a href="README.pt.md">🇧🇷 Português</a> ·
  <a href="README.ru.md">🇷🇺 Русский</a>
</p>

<p align="center">
  <img src="../android/app/src/main/res/drawable-nodpi/title_screen.jpg" alt="Dante's Inferno Android Port" width="640" />
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Plataforma-Android%20ARM64-3DDC84?style=for-the-badge&logo=android&logoColor=white" alt="Android ARM64" />
  <img src="https://img.shields.io/badge/Gráficos-Vulkan%20%2B%20Turnip-E44D26?style=for-the-badge&logo=vulkan&logoColor=white" alt="Vulkan + Turnip" />
  <img src="https://img.shields.io/badge/Audio-OpenSL%20ES%20Sin%20Cortes-007ACC?style=for-the-badge" alt="OpenSL ES" />
  <img src="https://img.shields.io/badge/Android%2015-Alineación%2016%20KB-8A2BE2?style=for-the-badge" alt="16 KB" />
  <img src="https://img.shields.io/badge/Recomp-ReXGlue%20v0.10.0-C83B30?style=for-the-badge" alt="ReXGlue" />
</p>

Port nativo para **Android (ARM64-v8a)** mediante recompilación estática de **Dante's Inferno** (Xbox 360), impulsado por [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), SDL3, Vulkan y soporte opcional de drivers personalizados Turnip/Mesa vía AdrenoTools.

A diferencia de los emuladores tradicionales o JIT, la recompilación estática traduce el código PowerPC de Xbox 360 de forma anticipada a código nativo AArch64 (`-O3` + NEON + ThinLTO).

> [!IMPORTANT]
> **Este repositorio y el APK NO incluyen los archivos del juego.**
> Aquí se distribuye **únicamente el launcher y el motor nativo para Android**. Debes aportar tu propia copia legal de **Dante's Inferno (Xbox 360)** aparte (en formato `.iso` o carpeta extraída con `default.xex` y `bigfile*.viv`).

---

## ✨ Novedades de `v1.0.18`

### 🚀 Optimizaciones Profundas de Rendimiento
- **Android ADPF nativo (`APerformanceHintSession`) + `GameManager.setGameState`**: registra los hilos críticos (`Presentation`, `GPU Commands`, `Main XThread` y `SDLThread`) directamente ante el PowerHAL de Android para desbloquear frecuencias Big/Prime durante combate en vez de quedar capados a baja frecuencia.
- **Despertar directo CPU↔GPU por `futex` (~5 µs)**: elimina miles de esperas ciegas por temporizador entre `Presentation` y `GPU Commands` (`FastGuestFenceSpinWaitFixed` + `HookedVkQueueSubmit` + `HookedGpuExecuteInterrupt`).
- **Correcciones en el pipeline Vulkan Xenos**:
  - `clear_memory_page_state = false` — evita borrar en cada envío la caché de páginas de geometría/texturas de `SharedMemory` (manteniendo activos los write-watches ARM64 `ESR_EL1`).
  - `vulkan_submit_on_primary_buffer_end = false` — agrupa los draws del cuadro para evitar vaciados de memoria tile (GMEM) a RAM en GPUs móviles Adreno.
  - Supresión de recreación infinita de swapchain (`VK_SUBOPTIMAL_KHR`) en horizontal en Android.
  - Caché persistente `VkPipelineCache` (`/files/shader_cache`) + compilación asíncrona de shaders desacoplada (`async_shader_compilation = true`, `vulkan_async_skip_incomplete_frames = false`) en núcleos LITTLE (`0..3`) para eliminar congelamientos en zonas nuevas sin saltar cuadros.
- **`RexTimerQueue` por eventos**: reemplaza el bucle de 1,000 Hz que consumía 10–13 % de CPU Big en kernel.
- **Audio limpio sin cortes**: OpenSL ES estéreo de `512` frames (`nice -18`) con `RwAudioCore Dac` aislado en núcleos `0..5` para no expulsar a `GPU Commands` ni `Presentation` del núcleo Prime.

### 🎮 2 Perfiles Curados (Gama Media-Alta y Alta)
Cambia en **1 toque** desde el launcher:
1. **Equilibrado · 720p (Gama Media-Alta)**: máxima fluidez y margen térmico (`512/768 MB` caché de texturas, `0x` anisotrópico, Auto 60 FPS con paso a 30 FPS nativo solo ante calor severo).
2. **Calidad · 1080p (Gama Alta)**: máxima nitidez a 1080p con caché ampliada de `768/1024 MB` y cadencia de pantalla de 120 Hz.

### ⚔️ Launcher Rediseñado y HUD Minimalista "Sigilo Grabado"
- Launcher con carátula a pantalla completa, selector rápido de 2 perfiles e interfaz de la app en **Español**, **Inglés** y **Ruso**.
- Nuevo HUD táctil minimalista (`DanteSigilButtonView`): vidrio ahumado (~88 % transparente), trazos finos en oro envejecido/carmesí, glifos grabados de **Guadaña**, **Doble tajo**, **Cruz templaria hueca** y **Alas**, gatillos tipo lanceta gótica, sticks flotantes astrales, cruceta templaria de un solo trazo continuo, FPS sin caja y un único botón discreto de pausa arriba a la izquierda (Editor de HUD y Ocultar controles dentro del menú de Pausa).

---

## 📱 Requisitos del Sistema

| Requisito | Mínimo | Recomendado |
|---|---|---|
| **Sistema** | Android 8.0 (API 26) | Android 12–15 (API 31+, soporte ADPF) |
| **Arquitectura** | ARM 64-bit (`arm64-v8a`) | ARMv8.2-A / ARMv9 (núcleos Big + Prime) |
| **Procesador** | Snapdragon 865 / 870 / Dimensity 8100 | Snapdragon 8+ Gen 1 / 8 Gen 2 / 8 Gen 3 / 8 Elite |
| **GPU** | Vulkan 1.1+ (Adreno 6xx / Mali / Xclipse) | Adreno 7xx / 8xx (Vulkan del sistema o Turnip) |
| **RAM** | 6 GB | 8 GB o superior |
| **Almacenamiento** | ~8 GB libres para tu copia del juego | UFS 3.0+ interno |

---

## 🕹️ Cómo Instalar y Jugar

1. **Descarga el APK del launcher** (`dantes_inferno_arm64.apk`) desde la pestaña [Releases](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases).
2. **Instala el APK** en tu Android ARM64 y concede permiso de almacenamiento cuando se solicite.
3. **Consigue y carga tu propia copia legal** de *Dante's Inferno (Xbox 360)* aparte:
   - Selecciona tu archivo `.iso` directamente desde el launcher (montaje instantáneo sin duplicar / extractor integrado), **o**
   - Copia tu carpeta extraída del juego (con `default.xex` y `bigfile0.viv`) en `/sdcard/DantesInferno/game`.
4. **Elige tu perfil** (`Equilibrado · 720p` o `Calidad · 1080p`) en el launcher y pulsa **INICIAR JUEGO**.
5. **Controles**: HUD táctil personalizable (`Pausa → Editar HUD`), cámara táctil en la mitad derecha y soporte completo de mandos Bluetooth/USB.

---

## 💬 Feedback de la Comunidad

¡Queremos tu opinión para seguir optimizando el port!
Si lo pruebas en tu dispositivo, abre un **[Issue de Feedback](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new?template=feedback_report.md)** indicando:
- **Modelo de teléfono y SoC** (ej. POCO F5 Pro / Snapdragon 8+ Gen 1)
- **Versión de Android** y driver GPU (**Vulkan del sistema** o **Turnip**)
- **Perfil probado** (`Equilibrado · 720p` o `Calidad · 1080p`)
- **FPS promedio, tirones, audio, comodidad del HUD o errores**

---

## 🛠️ Compilar desde el Código Fuente

```bash
git clone https://github.com/moralesrenzo31-dot/DantesInferno-Android.git
cd DantesInferno-Android/android
./gradlew :app:assembleRelease
```
Requisitos: Android SDK 34, Android NDK `26.1.10909125`, CMake `3.22.1+` y JDK 17.

---

## 🙏 Créditos y Aviso Legal
- Basado en [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), SDL3 y [libadrenotools](https://github.com/bylaws/libadrenotools).
- Fork optimizado a partir de [vladector/Dantes-inferno-Android](https://github.com/vladector/Dantes-inferno-Android) y el trabajo previo de la comunidad (`florinp93`).
- *Dante's Inferno* es marca registrada de Electronic Arts / Visceral Games. Este repositorio **no contiene archivos ni binarios protegidos por derechos de autor del juego**.

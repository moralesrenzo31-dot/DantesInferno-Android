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

<p align="center">
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/latest">
    <img src="https://img.shields.io/badge/⬇️_Descargar_Último_APK-v1.0.28_(ARM64)-B92C20?style=for-the-badge" alt="Descargar APK" />
  </a>
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new?template=feedback_report.md">
    <img src="https://img.shields.io/badge/🧪_Reportar_Tus_FPS-Feedback-D4A762?style=for-the-badge" alt="Reportar FPS" />
  </a>
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/discussions">
    <img src="https://img.shields.io/badge/💬_Comunidad_y_Pruebas-Unirse-2F6F4E?style=for-the-badge" alt="Comunidad" />
  </a>
</p>

Port nativo para **Android (ARM64-v8a)** mediante recompilación estática de **Dante's Inferno** (Xbox 360), impulsado por [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), SDL3, Vulkan y soporte opcional de drivers personalizados Turnip/Mesa vía AdrenoTools.

A diferencia de los emuladores tradicionales o JIT, la recompilación estática traduce el código PowerPC de Xbox 360 de forma anticipada a código nativo AArch64 (`-O3` + NEON + ThinLTO).

> [!IMPORTANT]
> **Este repositorio y el APK NO incluyen los archivos del juego.**
> Aquí se distribuye **únicamente el launcher y el motor nativo para Android**. Debes aportar tu propia copia legal de **Dante's Inferno (Xbox 360)** aparte (en formato `.iso` o carpeta extraída con `default.xex` y `bigfile*.viv`).

---

## ✨ Novedades de `v1.0.28`

### 🚀 Optimizaciones Profundas de Motor, GPU Vulkan y Audio
- **`VkCmdBatcher` v2 para Adreno TBDR + Telemetría GPU por Hardware**: fusiona `VkRenderPass` divididos por enlaces `COMPUTE` y subidas de texturas (`LoadTextureDataFromResidentMemoryImpl`) con seguimiento estricto de `ImageView`/`Framebuffer`/`DescriptorSet`, reduciendo flushes GMEM en Adreno y midiendo tiempos reales de GPU con `VK_QUERY_TYPE_TIMESTAMP`.
- **Aceleración ARM64 Nativa de Todo `RwAudioCore Dac`**: reemplaza los 12 kernels DSP de audio más pesados (mezcladores PCM16/F32 y filtros Chamberlin SVF) por rutas nativas AArch64 FMA, junto con reserva de `48` bloques (~256 ms) y OpenSL ES de `512` frames para mantener el audio estable en combates y cinemáticas.
- **Android ADPF nativo (`APerformanceHintSession`) + `GameManager.setGameState` + `futex` directo**: desbloquea frecuencias Big/Prime y elimina esperas ciegas entre `Presentation` y `GPU Commands`.
- **Estabilidad Vulkan Xenos y Pantalla Completa**: `clear_memory_page_state = false`, `vulkan_submit_on_primary_buffer_end = false`, supresión de `VK_SUBOPTIMAL_KHR`, pantalla completa borde a borde (`present_safe_area = 100`), `VkPipelineCache` persistente, shaders asíncronos en núcleos LITTLE y `RexTimerQueue` por eventos.

### 🛡️ Estabilidad al Cambiar de App y Botones de Volumen
- **Sin congelamientos al cambiar de app o volver del launcher**: sustituye las pausas forzadas de `AudioSystem`/`XmaDecoder` por silencio suave con fade (`SetAudioUserMuted`) y guardado asíncrono del caché de pipelines, manteniendo los hilos del juego sincronizados y reconectando la superficie Vulkan de forma limpia.
- **Botones de volumen sin lag ni crashes**: evita que el panel flotante de volumen de HyperOS/Android active `SDLActivity.nativePause()` y destruya el swapchain Vulkan, gestionando `VOLUME_UP`/`DOWN`/`MUTE` directamente sobre `AudioManager.STREAM_MUSIC`.

### 🎮 2 Perfiles Curados (Gama Media-Alta y Alta)
Cambia en **1 toque** desde el launcher:
1. **Equilibrado · 720p (Gama Media-Alta)**: máxima fluidez y margen térmico (`512/768 MB` caché de texturas, `0x` anisotrópico, Auto 60 FPS con paso a 30 FPS nativo solo ante calor severo).
2. **Calidad · 1080p (Gama Alta)**: máxima nitidez a 1080p con caché ampliada de `768/1024 MB` y cadencia de pantalla de 120 Hz.

### ⚔️ Launcher Rediseñado y HUD Minimalista "Sigilo Grabado"
- **Botón Deslizante de Habilidades (`LB`)**: mantén pulsado para abrir el HUD de magia o desliza en 4 direcciones (`Y`/`B`/`A`/`X`) para lanzar magias en un solo movimiento limpio del pulgar.
- **Insignias de Tecla Xbox y Botón de Ocultar HUD**: indicador circular de tecla Xbox en cada botón, acceso rápido superior izquierdo para mostrar/ocultar controles y reanudación limpia desde el menú del launcher.
- **Multitouch Blindado y Escala hasta 220%**: rastreo de `activePointerId` por botón/joystick y liberación automática `releaseAllInputs()` para eliminar controles pegados, áreas táctiles más cómodas sin agrandar visualmente los íconos, orden Z corregido para que los sticks no tapen `LT`/`LB` y editor de HUD con escala de **60% a 220%**.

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

## 💬 Comunidad y Dispositivos Probados

¡Buscamos testers en **Snapdragon, Dimensity (Mali), Exynos (Xclipse) y consolas Android** (Odin 2, Retroid Pocket 5, tablets, etc.)!

| Dispositivo | SoC / GPU | Driver | Perfil | Estado | Notas |
|---|---|---|---|---|---|
| **POCO F5 Pro** | Snapdragon 8+ Gen 1 / Adreno 730 | System Vulkan y Turnip | 720p / 1080p | ✅ Jugable | Equipo base de desarrollo (Android 15 HyperOS, 120 Hz) |
| **Snapdragon 8 Gen 2 / 3 / Elite** | Adreno 740 / 750 / 830 | System / Turnip | 720p / 1080p | 🧪 Se buscan pruebas | Comparte tus FPS en Issues o Discussions |
| **Snapdragon 865 / 870 / 7+ Gen 2** | Adreno 650 / 725 | System / Turnip | Equilibrado · 720p | 🧪 Se buscan pruebas | Comparte tus FPS en Issues o Discussions |
| **MediaTek Dimensity / Exynos / Tensor** | Mali / Immortalis / Xclipse | System Vulkan | Equilibrado · 720p | 🧪 Se buscan pruebas | Ayúdanos a validar GPUs fuera de Adreno |

Si lo pruebas en tu dispositivo, abre un **[Issue de Feedback](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new?template=feedback_report.md)** o comenta en **[Discussions](https://github.com/moralesrenzo31-dot/DantesInferno-Android/discussions)** indicando:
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

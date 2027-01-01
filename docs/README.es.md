# Dante's Inferno — Port Nativo para Android (ARM64 / Vulkan)

[@moralesrenzo31-dot](https://github.com/moralesrenzo31-dot) mantiene esta versión para Android. Si la compartes, incluye el [enlace oficial al APK y a las actualizaciones](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/latest). El APK se distribuye sin los archivos del juego.

<p align="center">
  <strong>🌐 Language / Idioma / Язык:</strong><br/>
  <a href="../README.md">🇺🇸 English</a> ·
  <strong>🇪🇸 Español</strong> ·
  <a href="README.pt.md">🇧🇷 Português</a> ·
  <a href="README.ru.md">🇷🇺 Русский</a>
</p>

<p align="center">
  <img src="cover_banner.png" alt="Dante's Inferno Port Nativo Android ARM64" width="860" />
</p>

<p align="center">
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/latest">
    <img src="https://img.shields.io/badge/⬇️_Descargar_Último_APK-v1.0.31_build_37_(ARM64)-B92C20?style=for-the-badge" alt="Descargar APK" />
  </a>
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new/choose">
    <img src="https://img.shields.io/badge/🧪_Reportar_Tus_FPS-GitHub-D4A762?style=for-the-badge" alt="Reportar FPS" />
  </a>
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/discussions">
    <img src="https://img.shields.io/badge/💬_Comunidad_y_Pruebas-Unirse-2F6F4E?style=for-the-badge" alt="Comunidad" />
  </a>
</p>

<p align="center">
  <a href="FAQ.md"><strong>❓ Guía Rápida, FAQ y Turnip</strong></a> ·
  <a href="../COMPATIBILITY.md"><strong>📱 Lista de Compatibilidad</strong></a> ·
  <a href="../CHANGELOG.md"><strong>📋 Historial de Cambios</strong></a>
</p>

Port nativo para **Android (ARM64-v8a)** mediante recompilación estática de **Dante's Inferno** (Xbox 360), impulsado por [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), SDL3, Vulkan y soporte opcional de drivers personalizados Turnip/Mesa vía AdrenoTools.

A diferencia de los emuladores tradicionales o JIT, la recompilación estática traduce el código PowerPC de Xbox 360 de forma anticipada a código nativo AArch64 (`-O3` + NEON + ThinLTO).

> [!IMPORTANT]
> **Este repositorio y el APK NO incluyen los archivos del juego.**
> Aquí se distribuye **únicamente el launcher y el motor nativo para Android**. Debes aportar tu propia copia legal de **Dante's Inferno (Xbox 360)** aparte (en formato `.iso` o carpeta extraída con `default.xex` y `bigfile*.viv`).

---

## 📸 Capturas Reales en Juego (`v1.0.29` · Vulkan Nativo en POCO F5 Pro)

<p align="center">
  <table>
    <tr>
      <td align="center"><img src="screenshots/v1.0.29_intro_ea_60fps.jpg" alt="Dante's Inferno Android v1.0.29 Intro 60 FPS Pantalla Completa" width="290" /><br/><sub><b>60 FPS (17 ms)</b> — Intro a pantalla completa sin bordes negros</sub></td>
      <td align="center"><img src="screenshots/v1.0.29_title_screen_60fps.jpg" alt="Dante's Inferno Android v1.0.29 Pantalla de Título 60 FPS" width="290" /><br/><sub><b>60 FPS (17 ms)</b> — Pantalla de título borde a borde 20:9</sub></td>
      <td align="center"><img src="screenshots/v1.0.29_main_menu_60fps.jpg" alt="Dante's Inferno Android v1.0.29 Menú Principal 60 FPS" width="290" /><br/><sub><b>60 FPS (17 ms)</b> — Menú principal con HUD táctil completo</sub></td>
    </tr>
  </table>
  <table>
    <tr>
      <td align="center"><img src="screenshots/v1.0.29_native_combat_cross_60fps.png" alt="Dante's Inferno Android v1.0.29 Vulkan Nativo 60 FPS Combate Cruz" width="440" /><br/><sub><b>60 FPS (17 ms)</b> — Combate en Avaricia con efectos de Cruz (Vulkan nativo)</sub></td>
      <td align="center"><img src="screenshots/v1.0.29_native_combat_boss_60fps.png" alt="Dante's Inferno Android v1.0.29 Vulkan Nativo 60 FPS Combate Intenso" width="440" /><br/><sub><b>60 FPS (17 ms)</b> — Combate con múltiples enemigos en 20:9 Ultrawide Hor+</sub></td>
    </tr>
    <tr>
      <td align="center"><img src="screenshots/v1.0.29_native_greed_arena_60fps.png" alt="Dante's Inferno Android v1.0.29 Vulkan Nativo 60 FPS Arena Avaricia" width="440" /><br/><sub><b>60 FPS (17 ms)</b> — Rueda dorada de Avaricia y HUD Sigilo Grabado</sub></td>
      <td align="center"><img src="screenshots/v1.0.29_native_greed_door.png" alt="Dante's Inferno Android v1.0.29 Vulkan Nativo Puerta Demoníaca" width="440" /><br/><sub><b>Vulkan Nativo (`estabilidad`)</b> — Pantalla completa borde a borde e iluminación íntegra</sub></td>
    </tr>
  </table>
</p>

---

## ✨ Novedades de `v1.0.31` (`versionCode 37`)

**[Compilación 37](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/tag/v1.0.31-build.37)** · Instala el APK sobre tu versión actual (conserva partidas, ajustes, drivers y DLCs). Añade el modo opcional **4:3 · Pantalla completa** solo para pantallas 4:3 (`#24`, oculto en teléfonos `16:9`/`20:9`), corrige el enrutamiento y foco de mandos externos (`#8`), registra el callback TU2 `0x822256A0` encontrado en *Los Juicios de Santa Lucía* (`#19`, `#8`) y guarda en segundo plano cada 120 ms la lista de shaders/pipelines (`pipelines.bin`) junto con un checkpoint PSO a los 5 s para que el precalentamiento al inicio funcione en sesiones siguientes (`#7`, `#4`).

- **SHA-256 del APK (`dantes_inferno_arm64.apk`):** `7d0136d683988022c8a526f3db66c98be96f832a48d0d3c455cd07a75c9f31b9` (`39,788,753` bytes, alineación ELF `16 KiB` en Base y TU2, misma firma v2 para actualizar sin borrar datos).
- **Launcher minimalista estilo consola (4 idiomas), Mi Dispositivo, Respaldo Atómico de Partidas y Diagnóstico Limpio:** nueva interfaz con guía por GPU, autoajuste seguro solo en instalaciones limpias (sin tocar perfiles ni drivers Turnip al actualizar), separación explícita de motor pedido vs planificado/efectivo, respaldo/restauración `.zip` atómica con rollback ante errores y botón **Exportar diagnóstico limpio (.txt)** (`DI31` con `sid=` compartido y rutas privadas redactadas).
- **Correcciones TU2 ([#4](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/4), [#11](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/11), [#17](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/17), [#19](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/19)):** registra los thunks faltantes de TU2 (`PhysicalAllocator::Alloc` `0x82531488`, `0x82531470`, `0x825B4998..E0`), elimina la llamada errónea a `sub_8295BDB8`, acepta contenedores STFS y `.zip` en `PatchImport` y añade **Desactivar parche TU2 (volver a Base 1.0)** sin tocar partidas ni DLCs.
- **Recuperación de superficie nativa, relanzamiento limpio y caché PSO ([#18](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/18), [#7](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/7), [#12](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/12), [#15](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/15), [#16](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/16)):** corrige reanclaje diferido de superficie y auto-recuperación de swapchain en Android 14, mantiene el renderizador elegido manualmente en modo seguro, evita borrados prematuros del caché `VkPipelineCache` en Vulkan del sistema, añade atribución `psoNew`/`texNew` en `NATIVE-SLOW`, ajusta Mali-G615 a `Efectos ligeros = OFF` y recomienda Nativo 540p/30 en Adreno 640 (`#12`). Verificado en POCO F5 Pro; los reportes externos siguen pendientes de confirmación en sus equipos.

---

## ✨ Novedades de la 1.0.30 (`r3` · `versionCode 32`)

- **Selector exclusivo de renderizador y rescate seguro:** elige entre **Automático**, **Nativo** y **Emulado (Xenos)** en *Ajustes → Gráficos* (conservando tu modo anterior al actualizar), consulta en pausa qué motor se está presentando realmente y usa **Recuperación en el próximo inicio** (o rescate automático de un intento a `540p / 30 FPS / Vulkan del sistema / motor alterno` tras dos inicios interrumpidos) sin sobrescribir tus ajustes guardados.
- **Filtro ampliado contra el humo blanco al cargar partida (`SmokeGuard` r3 · [#6](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/6), [#16](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/16)):** cubre vídeo de menú en movimiento detrás de escenas 3D, planos luma invertidos, pases divididos y lotes de hasta 384 índices en Nativo y Xenos. Verificado en POCO F5 Pro; sigue abierto hasta confirmarse en los dispositivos externos reportados (`START` → `B` sigue disponible como respaldo).
- **Aislamiento de cachés GPU (`GraphicsCacheEpoch`), Gestor de DLC e importador `default.xexp` ([#8](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/8), [#14](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/14), [#17](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/17)):** retira cachés antiguas de shaders/pipelines al actualizar APK o Android sin tocar partidas, DLCs ni ajustes; importa DLCs compatibles (trajes Base 1.0 verificados en POCO F5 Pro y *El Bosque Oscuro* confirmado por la comunidad; *Los Juicios de Santa Lucía* es solo sin conexión y puede pedir Xbox Live); e incluye **Instalar default.xexp** para parches TU2 ya extraídos.
- **Arranque TU2 `0xD02`, protección de memoria en POCO X3 Pro y carga Mali ([#4](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/4), [#7](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/7), [#11](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/11), [#12](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/12), [#15](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/15)):** restaura la inicialización TU2 antes de `sub_82412530`, re-compromete páginas de pila recicladas y corrige reservas `mmap` desplazadas en Android 12, evita preparar `mip 0` grandes en modo *Efectos ligeros*, reutiliza hasta 4 MiB de decodificación BC y amplía afinidad de tareas en SoCs reales `6+2`.

---

## ✨ Novedades de `v1.0.29`

### ⚡ Renderizador Nativo Vulkan (DiligentCore) y Estabilidad de Fotogramas
- **Nuevo Renderizador Nativo opcional (DiligentCore Vulkan)** *(Ajustes → Gráficos → Renderizador nativo, requiere reiniciar; Xenos sigue activo por defecto)*: reemplaza la emulación Xenos con renderizado directo a Vulkan, adquisición diferida + presentación asíncrona (100% activa en Adreno), manejo de `VK_SUBOPTIMAL_KHR` (`IDENTITY`), borrados parciales `Clear`/`Resolve`, esténcil y profundidad `D24`, persistencia de caché fuera del hilo de dibujo y reutilización de SRBs/texturas.
- **Medido en POCO F5 Pro (720p Nativo, Vulkan Qualcomm, 249 s):** **56,10 FPS de media** (mediana 56,73, mín 42,44), **0 tirones > 100 ms** (peor frame 56,75 ms), **0 errores Vulkan** y **audio limpio (`0,0 underruns/s`)**.

### 🌐 Launcher Multi-Idioma y Correcciones para la Comunidad (Issues #1 y #3)
- **Launcher en 4 idiomas:** **Español, English, Português y Русский** seleccionables desde Ajustes.
- **Modo Seguro Turnip / Adreno (`noubwc,nolrz`):** opción en *Ajustes → Gráficos* para mitigar pantallas negras en Adreno 6xx o Turnip v27 (Issue #1).
- **Compatibilidad Mali / GPUs sin compresión BC (Issue #3):** Vulkan ya no exige `geometryShader` ni `fillModeNonSolid` al arrancar, y el renderizador nativo decodifica texturas BC1/BC2/BC3/BC5 por CPU a RGBA8 cuando falta soporte por hardware (p. ej. Mali-G57 / MT6789).
- **Arranque de superficie en Android 13 y teclas de volumen (Issues #1 y #3):** solicita las dimensiones antes del primer layout, ignora tamaños transitorios `0×0` en `surfaceCreated` (dirigido a Odin 2 Portal en Android 13) y devuelve la pulsación de volumen al sistema si falla el control interno.

---

## ✨ Novedades heredadas de `v1.0.28`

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

> [!WARNING]
> **Lee esto antes de descargar:** *Dante's Inferno* es un juego exigente de **Xbox 360**. **Los celulares de gama baja (ej. Helio G99 / Mali-G57) NO lo corren de forma fluida** (en pruebas reportadas apenas alcanzan **~7 FPS** aunque logren abrir). Incluso en gama media capaz puede haber caídas fuertes en cinemáticas en tiempo real. Cumplir los requisitos mínimos sirve para probar si arranca, **no** garantiza 30 ni 60 FPS.

| Requisito | Mínimo (Experimental / Pruebas) | Recomendado (Jugable 720p–1080p) |
|---|---|---|
| **Sistema** | Android 8.0+ (API 26) | Android 12–15+ (API 31+, soporte ADPF) |
| **Arquitectura** | ARM 64-bit (`arm64-v8a`) + Pantalla táctil | ARMv8.2-A / ARMv9 (núcleos Big + Prime) |
| **Procesador (SoC)** | Gama media 64-bit (clase Dimensity 7300 / Snapdragon 7+ Gen 2 / 860) | Snapdragon 8+ Gen 1 / 8 Gen 2+ o Dimensity 8350+ |
| **GPU** | Vulkan 1.1+ (Adreno 6xx / Mali-G68 / Mali-G615 MC2) | Adreno 7xx+ o Mali-G615 MC6+ (Vulkan del sistema o Turnip) |
| **RAM** | 6–8 GB | **8 GB o superior** |
| **Almacenamiento** | ~8 GB para tu copia del juego + espacio extra para caché y extracción | UFS 3.0+ interno |

**Configuración inicial sugerida:** empieza con **Vulkan del sistema** a **720p** (en equipos modestos prueba **540p**; sube a **1080p** solo si una zona exigente va bien). En **Mali**, prueba la opción **Efectos ligeros** en el **Renderizador Nativo** y reinicia para comparar. En **Adreno**, prueba un driver Turnip compatible por separado.

---

## 🕹️ Cómo Instalar y Jugar

1. **Descarga el APK del launcher** (`dantes_inferno_arm64.apk`) desde la pestaña [Releases](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases).
2. **Instala el APK** en tu Android ARM64 y concede permiso de almacenamiento cuando se solicite.
3. **Consigue y carga tu propia copia legal** de *Dante's Inferno (Xbox 360)* aparte:
   - Selecciona tu archivo `.iso` directamente desde el launcher (montaje instantáneo sin duplicar / extractor integrado), **o**
   - Copia tu carpeta extraída del juego (con `default.xex`, `bigfile0.viv` y `bigfile1.viv`) en `/sdcard/DantesInferno/game`.
4. **Elige tu perfil** (`Equilibrado · 720p` o `Calidad · 1080p`) en el launcher y pulsa **INICIAR JUEGO**.
5. **Controles**: HUD táctil personalizable (`Pausa → Editar HUD`), cámara táctil en la mitad derecha y soporte completo de mandos Bluetooth/USB.

---

## 💬 Dispositivos Probados y Resultados Reales

Aquí tienes **pruebas reales** de nuestro dispositivo base y de reportes de la comunidad para que sepas qué esperar en tu equipo **antes de descargar el juego**. Los dispositivos externos fueron probados en versiones anteriores (`v1.0.28`–`v1.0.29`) y quedan pendientes de volver a probarse en `v1.0.30`.

| Dispositivo | SoC / GPU | Driver / Renderizador | Resultado Observado (Versión) | Estado y Notas |
|---|---|---|---|---|
| **POCO F5 Pro** | Snapdragon 8+ Gen 1 · Adreno 730 | Vulkan sistema · Nativo 720p | **56,1 FPS media** (mín. 42,4 en 249 s, `v1.0.29`); trajes DLC Base 1.0 y `1.0.30 r3` verificados | ✅ Equipo base de desarrollo (actualización `1.0.30 r3` verificada) |
| **Tecno Pova 7 Ultra** | Dimensity 8350 · Mali-G615 MC6 (8 GB) | Vulkan sistema | **60 FPS** y DLC *El Bosque Oscuro* confirmados (`v1.0.30`) | ✅ Jugable (pendiente retest de `default.xexp` en `1.0.30 r3` · [#8](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/8)) |
| **Xiaomi Pad 7** | Adreno 732 | Turnip Mr Purple T31v1 / Sistema | **~60 FPS casi todo el tiempo** con Turnip; tirones con driver del sistema (`v1.0.29`) | ✅ Jugable con Turnip ([#7](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/7) · pendiente `1.0.30 r3`) |
| **POCO F5** | Snapdragon 7+ Gen 2 · Adreno 725 | Turnip / Sistema | Jugable en Base; pantalla negra en TU2 PT-BR (`#4`) y humo en menú (`#6`) reportados (`v1.0.28–29`) | ⚠️ Jugable con salvedades ([#1](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1), [#4](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/4), [#6](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/6) · retest `1.0.30 r3`) |
| **Motorola Edge 60 Fusion** | Dimensity 7300 · Mali-G615 MC2 (8 GB) | Vulkan sistema · Nativo 720p (tope 30 FPS, Efectos ligeros OFF) | **30 FPS estables en combate**, caídas a **7–8 FPS** en escena pesada de Beatriz (`v1.0.30`) | ⚠️ Mali gama media ([#15](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/15), [#16](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/16) · retest `1.0.30 r3`) |
| **REDMAGIC 9 Pro** | Snapdragon 8 Gen 3 · Adreno 750 | Vulkan sistema · 720p | Inicia con driver del sistema; pantalla negra intermitente / bloqueo al mejorar habilidad (`v1.0.30`) | 🔧 En investigación ([#18](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/18) · probar rescate en `1.0.30 r3`) |
| **Samsung Galaxy M35 5G** | Exynos · Mali-G68 | Vulkan sistema | Confirmado que arranca tras corrección Mali (FPS sostenidos aún sin medir) | 🧪 Arranca ([#3](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/3) · falta prueba en combate) |
| **Equipo con Helio G99** | MediaTek Helio G99 · Mali-G57 MC2 | Vulkan sistema | **~7 FPS reportados** (comunidad) | ❌ GPU gama baja — no jugable de forma fluida ([#3](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/3)) |
| **POCO X7 Pro** | Dimensity 8400 Ultra · Mali-G720 MC7 | Sistema / Panfrost (TU2) | Pantalla negra (Xenos) / cierre (Nativo) en `v1.0.29` | 🔧 En investigación ([#11](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/11) · retest `v1.0.30`) |
| **POCO X3 Pro** | Snapdragon 860 · Adreno 640 (Android 12) | Sistema / Custom | Se congela tras logo EA (Sistema) / pantalla negra (Custom) en `v1.0.29` | 🔧 En investigación ([#12](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/12) · retest `v1.0.30`) |
| **Odin 2 Portal** | Snapdragon 8 Gen 2 · Adreno 740 (Android 13) | 720p | Cierre en la cinemática inicial (`v1.0.29`) | 🔧 En investigación ([#10](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/10) · retest `v1.0.30`) |
| **Samsung Galaxy M55** | Snapdragon 7 Gen 1 · Adreno 644 (Android 16) | Sistema / Turnip | Cierre al abrir (`v1.0.28`) | 🔧 En investigación ([#5](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/5) · retest `v1.0.30`) |

[Ver tabla completa de compatibilidad y consejos](../COMPATIBILITY.md) · [Compartir tus resultados](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new/choose)

Indica modelo, SoC/GPU, Android, controlador, Base o TU2, renderizador, resolución, límite de FPS y escena (primera carga vs segunda carga).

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

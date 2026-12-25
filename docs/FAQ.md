# ❓ FAQ & Quick-Start Guide / Preguntas Frecuentes (EN / ES)

> **⚠️ Legal Notice / Aviso Legal:**
> This repository and its APK contain **only the Android launcher and native runtime**. No copyrighted game files are included. Supply your own legal Xbox 360 copy of *Dante's Inferno* (`.iso` or extracted folder with `default.xex`).

---

## 🇺🇸 English

### 1. How is this different from Xenia or Winlator?
This is a **native ARM64 static recompilation** powered by the ReXGlue SDK. Instead of translating Xbox 360 PowerPC instructions on the fly with a JIT, the executable is compiled ahead of time into native AArch64 C++ (`-O3`, NEON, ThinLTO) with a native Vulkan renderer and OpenSL ES audio backend.

### 2. ISO vs. Extracted Folder — which should I use?
Both work:
- **`.iso` file:** Select your Xbox 360 `.iso` directly from the launcher (built-in extractor / direct setup).
- **Extracted folder (recommended for fastest startup):** Place the folder containing `default.xex` and `bigfile*.viv` in `/sdcard/DantesInferno/game` (or link any custom folder via the launcher).

### 3. Which Profile & Driver should I choose for my phone?
| SoC / GPU | Recommended Profile | Recommended Driver |
|---|---|---|
| **Snapdragon 8 Gen 2 / 8 Gen 3 / 8 Elite** (Adreno 740/750/830) | **Quality · 1080p** (or Balanced · 720p for max FPS) | System Vulkan or latest **Mesa Turnip** |
| **Snapdragon 8+ Gen 1 / 8 Gen 1 / 7+ Gen 2** (Adreno 730/725) | **Balanced · 720p** (or Quality · 1080p) | System Vulkan or **Mesa Turnip** |
| **Snapdragon 865 / 870 / 888** (Adreno 650/660) | **Balanced · 720p** | **Mesa Turnip** (enable Adreno 6xx compat if needed) |
| **MediaTek Dimensity / Samsung Exynos / Google Tensor** (Mali / Xclipse) | **Balanced · 720p** | **System Vulkan** *(Turnip is Adreno-only)* |

### 4. How do I enable the Native Vulkan Renderer or Turnip Safe Mode (`v1.0.29+`)?
- **Native Vulkan Renderer (DiligentCore, Experimental):** open **Settings → Graphics → Native Renderer (DiligentCore Vulkan)**, save, and **restart the app**. This bypasses Xenos GPU emulation for smoother frame pacing (and includes CPU BC texture decoding for Mali GPUs). Xenos remains the default if disabled.
- **Turnip / Adreno Safe Mode (`noubwc,nolrz`):** if you see a black screen on Adreno 6xx or Turnip v27, enable **Turnip / Adreno Safe Mode** in *Settings → Graphics* and restart.

### 5. How do I load a custom Mesa Turnip driver?
1. Download a standard **AdrenoTools `.zip`** Turnip driver package for your Adreno GPU.
2. Open the launcher → **Settings → GPU Driver** → import the `.zip` and enable **Custom Turnip Driver**.
3. If a driver crashes during Vulkan init, the launcher automatically recovers and falls back to System Vulkan on the next launch.

### 5. How do the Touch HUD & Sliding Magic Button (`LB`) work?
- **Hold `LB`** to open the in-game magic HUD (or combine manually with `RB` for Redemption).
- **Touch & slide `LB`** Up (`Y`), Right (`B`), Down (`A`), or Left (`X`) to cast abilities in a single thumb swipe.
- Tap the **top-left pencil icon** (or `Pause → Edit HUD`) to move and resize any control from **60% to 220%** and adjust opacity.
- Tap the **top-left eye icon** to hide/show touch controls (ideal if you play with a Bluetooth/USB controller).

### 6. Why does the app request "All Files Access"?
Android scoped storage blocks direct high-speed POSIX reads on multi-gigabyte `.viv` archives (`bigfile0.viv` is several GB). Granting storage access lets the native C++ runtime stream game data directly without copying gigabytes twice.

---

## 🇪🇸 Español

### 1. ¿En qué se diferencia de un emulador como Xenia o Winlator?
Es una **recompilación estática nativa para ARM64** hecha con ReXGlue SDK. En lugar de emular PowerPC en tiempo real con JIT, el ejecutable de Xbox 360 ya está compilado a código nativo AArch64 (`-O3`, NEON, ThinLTO) con renderizador Vulkan nativo y audio OpenSL ES.

### 2. ¿Conviene usar `.iso` o carpeta extraída?
Ambas opciones funcionan:
- **Archivo `.iso`:** selecciónalo directamente desde el launcher (trae extractor integrado).
- **Carpeta extraída (recomendado para arrancar más rápido):** coloca la carpeta con `default.xex` y `bigfile*.viv` en `/sdcard/DantesInferno/game` (o vincúlala con el botón de carpeta del launcher).

### 3. ¿Qué perfil y driver conviene según mi procesador?
- **Snapdragon 8 Gen 2 / 3 / Elite:** `Calidad · 1080p` o `Equilibrado · 720p`, con Vulkan del sistema o **Mesa Turnip**.
- **Snapdragon 8+ Gen 1 / 8 Gen 1 / 7+ Gen 2:** `Equilibrado · 720p` (máxima fluidez) o `Calidad · 1080p`.
- **Snapdragon 865 / 870 / 888:** `Equilibrado · 720p` con **Mesa Turnip**.
- **MediaTek Dimensity / Exynos / Tensor (Mali / Xclipse):** `Equilibrado · 720p` con **Vulkan del sistema** *(Turnip es solo para Adreno)*.

### 4. ¿Cómo activo el Renderizador Nativo o el Modo Seguro Turnip (`v1.0.29+`)?
- **Renderizador Nativo (DiligentCore Vulkan, Experimental):** entra a **Ajustes → Gráficos → Renderizador nativo (DiligentCore Vulkan)**, guarda y **reinicia la app**. Evita la emulación GPU Xenos para mejorar la estabilidad de fotogramas (e incluye decodificación BC por CPU para GPUs Mali). Xenos sigue siendo el modo por defecto si está desactivado.
- **Modo Seguro Turnip / Adreno (`noubwc,nolrz`):** si sufres pantalla negra en Adreno 6xx o Turnip v27, activa **Modo Seguro Turnip / Adreno** en *Ajustes → Gráficos* y reinicia.

### 5. ¿Cómo funciona el HUD táctil y el botón deslizante de habilidades (`LB`)?
- **Mantén `LB`** para mostrar tus magias o combinar con `RB`.
- **Desliza desde `LB`** hacia arriba (`Y`), derecha (`B`), abajo (`A`) o izquierda (`X`) para lanzar habilidades con un solo gesto.
- En el **ícono de lápiz** (arriba a la izquierda) puedes mover cualquier control y escalarlo de **60% a 220%**.
- Con el **ícono del ojo** ocultas o muestras los botones táctiles si usas mando Bluetooth/USB.

### 5. ¿Cómo reporto mis FPS o un fallo?
Deja tu modelo, procesador, driver y FPS en el **[Issue #1 de Compatibilidad](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1)** o abre un **[Reporte de Feedback](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new/choose)**.

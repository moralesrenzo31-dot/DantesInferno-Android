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
- **Extracted folder (recommended for fastest startup):** Place the folder containing `default.xex` and `bigfile0.viv` + `bigfile1.viv` in `/sdcard/DantesInferno/game` (or link any custom folder via the launcher).

### 3. Which Profile & Driver should I choose for my phone?
Start with system Vulkan and 720p. Try 540p on slower devices, or raise the resolution to 1080p once a demanding area runs well. On Mali, test the optional Light Effects setting in Native. Restart and compare. On Adreno, compare a compatible Turnip driver separately.

[See device reports and test settings](../COMPATIBILITY.md)

### 4. How do I enable the Native Vulkan Renderer or Turnip Safe Mode (`v1.0.29+`)?
- **Native Vulkan Renderer (DiligentCore, Experimental):** open **Settings → Graphics → Native Renderer (DiligentCore Vulkan)**, save, and **restart the app**. This bypasses Xenos GPU emulation for smoother frame pacing (and includes CPU BC texture decoding for Mali GPUs). Xenos remains the default if disabled.
- **Turnip / Adreno Safe Mode (`noubwc,nolrz`):** if you see a black screen on Adreno 6xx or Turnip v27, enable **Turnip / Adreno Safe Mode** in *Settings → Graphics* and restart.

### 5. How do I load a custom Mesa Turnip driver?
1. Get a compatible **AdrenoTools ZIP** for your Adreno GPU from a source you trust. Keep it zipped. If you saved it with [Driver Driver](https://github.com/chosen-man/driver-driver/blob/main/docs/start/en.md), look in the creator’s folder.
2. Open **Settings → Graphics → Install Turnip Driver (.zip)...** and select the ZIP. A successful import turns on **Custom Turnip Driver**. Tap **Save & Apply Settings**.
3. To switch back, tap **Restore System Driver (Qualcomm)** in **Graphics** and save. If the launcher detects a failed Turnip startup, it can also restore the system driver automatically.

### 6. How do the Touch HUD & Sliding Magic Button (`LB`) work?
- **Hold `LB`** to open the in-game magic HUD (or combine manually with `RB` for Redemption).
- **Touch & slide `LB`** Up (`Y`), Right (`B`), Down (`A`), or Left (`X`) to cast abilities in a single thumb swipe.
- Tap the **top-left pencil icon** (or `Pause → Edit HUD`) to move and resize any control from **60% to 220%** and adjust opacity.
- Tap the **top-left eye icon** to hide/show touch controls (ideal if you play with a Bluetooth/USB controller).

### 7. Why does the app request "All Files Access"?
Android scoped storage blocks direct high-speed POSIX reads on multi-gigabyte `.viv` archives (`bigfile0.viv` is several GB). Granting storage access lets the native C++ runtime stream game data directly without copying gigabytes twice.

---

## 🇪🇸 Español

### 1. ¿En qué se diferencia de un emulador como Xenia o Winlator?
Es una **recompilación estática nativa para ARM64** hecha con ReXGlue SDK. En lugar de emular PowerPC en tiempo real con JIT, el ejecutable de Xbox 360 ya está compilado a código nativo AArch64 (`-O3`, NEON, ThinLTO) con renderizador Vulkan nativo y audio OpenSL ES.

### 2. ¿Conviene usar `.iso` o carpeta extraída?
Ambas opciones funcionan:
- **Archivo `.iso`:** selecciónalo directamente desde el launcher (trae extractor integrado).
- **Carpeta extraída (recomendado para arrancar más rápido):** coloca la carpeta con `default.xex` y `bigfile0.viv` + `bigfile1.viv` en `/sdcard/DantesInferno/game` (o vincúlala con el botón de carpeta del launcher).

### 3. ¿Qué perfil y driver conviene según mi procesador?
Empieza a 720p con Vulkan del sistema. En equipos modestos prueba 540p. Sube a 1080p si una zona exigente va bien. En Mali, prueba Efectos ligeros en nativo y reinicia para comparar. En Adreno puedes comparar por separado un controlador Turnip compatible.

[Ver dispositivos, configuraciones y reportes](../COMPATIBILITY.md)

### 4. ¿Cómo activo el Renderizador Nativo o el Modo Seguro Turnip (`v1.0.29+`)?
- **Renderizador Nativo (DiligentCore Vulkan, Experimental):** entra a **Ajustes → Gráficos → Renderizador nativo (DiligentCore Vulkan)**, guarda y **reinicia la app**. Evita la emulación GPU Xenos para mejorar la estabilidad de fotogramas (e incluye decodificación BC por CPU para GPUs Mali). Xenos sigue siendo el modo por defecto si está desactivado.
- **Modo Seguro Turnip / Adreno (`noubwc,nolrz`):** si sufres pantalla negra en Adreno 6xx o Turnip v27, activa **Modo Seguro Turnip / Adreno** en *Ajustes → Gráficos* y reinicia.

### 5. ¿Cómo instalo un driver Mesa Turnip?
1. Descarga de una fuente de confianza un **ZIP de AdrenoTools** compatible con tu GPU Adreno. Si lo guardaste con [Driver Driver](https://github.com/chosen-man/driver-driver/blob/main/docs/start/es.md), búscalo en la carpeta del creador.
2. Abre **Ajustes → Gráficos → Instalar Driver Turnip (.zip)...** y elige el ZIP sin descomprimirlo. Al instalarlo se activa **Driver Turnip Personalizado**. Pulsa **Guardar y Aplicar**.
3. Para volver al driver del sistema, pulsa **Restaurar Driver del Sistema (Qualcomm)** en **Gráficos** y guarda los cambios. Si el lanzador detecta que Turnip falló al iniciar, también puede restaurar el driver del sistema automáticamente.

### 6. ¿Cómo funciona el HUD táctil y el botón deslizante de habilidades (`LB`)?
- **Mantén `LB`** para mostrar tus magias o combinar con `RB`.
- **Desliza desde `LB`** hacia arriba (`Y`), derecha (`B`), abajo (`A`) o izquierda (`X`) para lanzar habilidades con un solo gesto.
- En el **ícono de lápiz** (arriba a la izquierda) puedes mover cualquier control y escalarlo de **60% a 220%**.
- Con el **ícono del ojo** ocultas o muestras los botones táctiles si usas mando Bluetooth/USB.

### 7. ¿Cómo reporto mis FPS o un fallo?

Consulta los [resultados por dispositivo](../COMPATIBILITY.md). Si tu caso ya existe, responde en el mismo hilo. Si es nuevo, [abre un reporte](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new/choose) con la versión exacta, Base o TU2, controlador, renderizador y escena. Compara el primer intento con el segundo. Oculta los datos personales de los registros antes de compartirlos.

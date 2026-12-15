# Dante's Inferno — Port Nativo para Android (ARM64 / Vulkan)

<p align="center">
  <strong>🌐 Language / Idioma / Язык:</strong><br/>
  <a href="../README.md">🇺🇸 English</a> ·
  <a href="README.es.md">🇪🇸 Español</a> ·
  <strong>🇧🇷 Português</strong> ·
  <a href="README.ru.md">🇷🇺 Русский</a>
</p>

<p align="center">
  <img src="../android/app/src/main/res/drawable-nodpi/title_screen.jpg" alt="Dante's Inferno Android Port" width="640" />
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Plataforma-Android%20ARM64-3DDC84?style=for-the-badge&logo=android&logoColor=white" alt="Android ARM64" />
  <img src="https://img.shields.io/badge/Gráficos-Vulkan%20%2B%20Turnip-E44D26?style=for-the-badge&logo=vulkan&logoColor=white" alt="Vulkan + Turnip" />
  <img src="https://img.shields.io/badge/Áudio-OpenSL%20ES%20Estável-007ACC?style=for-the-badge" alt="OpenSL ES" />
  <img src="https://img.shields.io/badge/Android%2015-Alinhado%2016%20KB-8A2BE2?style=for-the-badge" alt="16 KB" />
  <img src="https://img.shields.io/badge/Recomp-ReXGlue%20v0.10.0-C83B30?style=for-the-badge" alt="ReXGlue" />
</p>

<p align="center">
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/latest">
    <img src="https://img.shields.io/badge/⬇️_Baixar_Último_APK-v1.0.28_(ARM64)-B92C20?style=for-the-badge" alt="Baixar APK" />
  </a>
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new?template=feedback_report.md">
    <img src="https://img.shields.io/badge/🧪_Enviar_Seus_FPS-Feedback-D4A762?style=for-the-badge" alt="Enviar FPS" />
  </a>
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/discussions">
    <img src="https://img.shields.io/badge/💬_Discussões_da_Comunidade-Entrar-2F6F4E?style=for-the-badge" alt="Discussões" />
  </a>
</p>

Port nativo para **Android (ARM64-v8a)** por recompilação estática de **Dante's Inferno** (Xbox 360), baseado no [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), SDL3, Vulkan e suporte opcional a drivers customizados Turnip/Mesa via AdrenoTools.

Diferente de emuladores tradicionais ou JIT, a recompilação estática traduz previamente o executável PowerPC do Xbox 360 para código nativo AArch64 otimizado (`-O3` + NEON + ThinLTO).

> [!IMPORTANT]
> **Nenhum arquivo do jogo está incluído neste repositório ou no APK.**
> Este projeto fornece **apenas o launcher e o motor nativo Android**. Você precisa fornecer separadamente sua própria cópia legal de **Dante's Inferno (Xbox 360)** (`.iso` ou pasta extraída contendo `default.xex` e `bigfile*.viv`).

---

## ✨ Novidades da `v1.0.28`

### 🚀 Otimizações Profundas de Motor, GPU Vulkan e Áudio
- **`VkCmdBatcher` v2 para Adreno TBDR + Timestamps de GPU**: agrupa `VkRenderPass` divididos por binds de computação e uploads de texturas com controle rigoroso de hazards, reduzindo flushes de GMEM em GPUs Adreno e medindo o tempo real de GPU por quadro (`VK_QUERY_TYPE_TIMESTAMP`).
- **Aceleração ARM64 Nativa de Todo o `RwAudioCore Dac`**: substitui os 12 kernels DSP de áudio mais pesados (mixers PCM16/F32 e filtros Chamberlin SVF) por rotas nativas AArch64 FMA, combinado com reserva de `48` blocos (~256 ms) e áudio OpenSL ES `512` frames estável em combates e cutscenes.
- **Android ADPF nativo + sincronização `futex` + Tela Cheia**: mantém clocks Big/Prime ativos, elimina esperas cegas CPU↔GPU, tela cheia sem bordas pretas (`present_safe_area = 100`), `VkPipelineCache` persistente e shaders assíncronos nos núcleos LITTLE.

### 🛡️ Correções de Estabilidade e Botões de Volume
- **Sem congelamento ao alternar de app ou voltar do launcher**: usa mute suave com fade (`SetAudioUserMuted`) e flush assíncrono do cache de pipelines em vez de pausar `AudioSystem`/`XmaDecoder`, reconectando a superfície Vulkan sem travar o jogo.
- **Botões físicos de volume sem lag nem crashes**: impede que o painel de volume do HyperOS/Android acione `SDLActivity.nativePause()` e recrie o swapchain, roteando volume diretamente para `AudioManager.STREAM_MUSIC`.

### 🎮 2 Perfis Otimizados (Intermediário-Avançado e Topo de Linha)
Troque com **1 toque** direto no launcher:
1. **Equilibrado · 720p**: máxima estabilidade de FPS e folga térmica.
2. **Qualidade · 1080p**: resolução 1080p nítida, cache de texturas ampliado (`768/1024 MB`) e cadência de 120 Hz.

### ⚔️ Novo Launcher e HUD Minimalista "Sigilo Gravado"
- **Botão Deslizante de Habilidades (`LB`)**: deslize em 4 direções (`Y`/`B`/`A`/`X`) para lançar magias com um único botão limpo na tela, além de selos circulares com a tecla Xbox em cada botão e atalho rápido para ocultar/mostrar o HUD.
- **Multitouch Confiável e Escala até 220%**: rastreamento de `activePointerId` por controle e `releaseAllInputs()` eliminam botões/analógicos travados, áreas de toque ampliadas sem poluir o visual, ordem Z corrigida (`LT`/`LB` acima dos analógicos) e escala do editor de **60% a 220%**.

---

## 📱 Requisitos do Sistema

| Requisito | Mínimo | Recomendado |
|---|---|---|
| **Sistema** | Android 8.0 (API 26) | Android 12–15 (API 31+, com ADPF) |
| **Arquitetura** | ARM 64-bit (`arm64-v8a`) | ARMv8.2-A / ARMv9 (núcleos Big + Prime) |
| **SoC** | Snapdragon 865 / 870 / Dimensity 8100 | Snapdragon 8+ Gen 1 / 8 Gen 2 / 8 Gen 3 / 8 Elite |
| **GPU** | Vulkan 1.1+ (Adreno 6xx / Mali / Xclipse) | Adreno 7xx / 8xx (Vulkan do sistema ou Turnip) |
| **RAM** | 6 GB | 8 GB ou mais |
| **Armazenamento** | ~8 GB livres para sua cópia do jogo | UFS 3.0+ interno |

---

## 🕹️ Como Instalar e Jogar

1. **Baixe o APK do launcher** (`dantes_inferno_arm64.apk`) na aba [Releases](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases).
2. **Instale o APK** no seu aparelho Android ARM64 e conceda permissão de armazenamento.
3. **Forneça sua própria cópia legal** de *Dante's Inferno (Xbox 360)* separadamente:
   - Selecione o arquivo `.iso` diretamente no launcher, **ou**
   - Coloque a pasta extraída (com `default.xex` e `bigfile0.viv`) em `/sdcard/DantesInferno/game`.
4. **Escolha o perfil** (`Equilibrado · 720p` ou `Qualidade · 1080p`) e toque em **Iniciar Jogo**.

---

## 💬 Feedback da Comunidade

Testou no seu celular? **[Abra um Issue de Feedback](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new?template=feedback_report.md)** informando o modelo do aparelho, processador (SoC), versão do Android, driver usado (Sistema ou Turnip), perfil testado e como ficaram os FPS, o áudio e o HUD!

---

## 🙏 Créditos e Aviso Legal
- Baseado em [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), SDL3, [libadrenotools](https://github.com/bylaws/libadrenotools) e no fork [vladector/Dantes-inferno-Android](https://github.com/vladector/Dantes-inferno-Android).
- *Dante's Inferno* é marca registrada da Electronic Arts / Visceral Games. Este repositório **não inclui arquivos protegidos por direitos autorais do jogo**.

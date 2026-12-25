# Dante's Inferno — Port Nativo para Android (ARM64 / Vulkan)

<p align="center">
  <strong>🌐 Language / Idioma / Язык:</strong><br/>
  <a href="../README.md">🇺🇸 English</a> ·
  <a href="README.es.md">🇪🇸 Español</a> ·
  <strong>🇧🇷 Português</strong> ·
  <a href="README.ru.md">🇷🇺 Русский</a>
</p>

<p align="center">
  <img src="cover_banner.png" alt="Dante's Inferno Port Nativo Android ARM64" width="860" />
</p>

<p align="center">
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/latest">
    <img src="https://img.shields.io/badge/⬇️_Baixar_Último_APK-v1.0.29_(ARM64)-B92C20?style=for-the-badge" alt="Baixar APK" />
  </a>
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1">
    <img src="https://img.shields.io/badge/🧪_Enviar_Seus_FPS-Issue_%231-D4A762?style=for-the-badge" alt="Enviar FPS" />
  </a>
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/discussions">
    <img src="https://img.shields.io/badge/💬_Discussões_da_Comunidade-Entrar-2F6F4E?style=for-the-badge" alt="Discussões" />
  </a>
</p>

<p align="center">
  <a href="FAQ.md"><strong>❓ FAQ & Guia Turnip</strong></a> ·
  <a href="../COMPATIBILITY.md"><strong>📱 Lista de Compatibilidade</strong></a> ·
  <a href="../CHANGELOG.md"><strong>📋 Changelog</strong></a>
</p>

Port nativo para **Android (ARM64-v8a)** por recompilação estática de **Dante's Inferno** (Xbox 360), baseado no [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), SDL3, Vulkan e suporte opcional a drivers customizados Turnip/Mesa via AdrenoTools.

Diferente de emuladores tradicionais ou JIT, a recompilação estática traduz previamente o executável PowerPC do Xbox 360 para código nativo AArch64 otimizado (`-O3` + NEON + ThinLTO).

> [!IMPORTANT]
> **Nenhum arquivo do jogo está incluído neste repositório ou no APK.**
> Este projeto fornece **apenas o launcher e o motor nativo Android**. Você precisa fornecer separadamente sua própria cópia legal de **Dante's Inferno (Xbox 360)** (`.iso` ou pasta extraída contendo `default.xex` e `bigfile*.viv`).

---

## 📸 Capturas Reais do Jogo (`v1.0.29` · Vulkan Nativo no POCO F5 Pro)

<p align="center">
  <table>
    <tr>
      <td align="center"><img src="screenshots/v1.0.29_intro_ea_60fps.jpg" alt="Dante's Inferno Android v1.0.29 Intro 60 FPS" width="290" /><br/><sub><b>60 FPS (17 ms)</b> — Intro em tela cheia sem bordas pretas</sub></td>
      <td align="center"><img src="screenshots/v1.0.29_title_screen_60fps.jpg" alt="Dante's Inferno Android v1.0.29 Tela de Título 60 FPS" width="290" /><br/><sub><b>60 FPS (17 ms)</b> — Tela de título 20:9 completa</sub></td>
      <td align="center"><img src="screenshots/v1.0.29_main_menu_60fps.jpg" alt="Dante's Inferno Android v1.0.29 Menu Principal 60 FPS" width="290" /><br/><sub><b>60 FPS (17 ms)</b> — Menu principal com HUD tátil</sub></td>
    </tr>
  </table>
  <table>
    <tr>
      <td align="center"><img src="screenshots/v1.0.29_native_combat_cross_60fps.png" alt="Dante's Inferno Android v1.0.29 Vulkan Nativo 60 FPS" width="440" /><br/><sub><b>60 FPS (17 ms)</b> — Combate em Avareza com efeitos de Cruz (Vulkan nativo)</sub></td>
      <td align="center"><img src="screenshots/v1.0.29_native_combat_boss_60fps.png" alt="Dante's Inferno Android v1.0.29 Vulkan Nativo 60 FPS Combate" width="440" /><br/><sub><b>60 FPS (17 ms)</b> — Combate intenso em 20:9 Ultrawide Hor+</sub></td>
    </tr>
    <tr>
      <td align="center"><img src="screenshots/v1.0.29_native_greed_arena_60fps.png" alt="Dante's Inferno Android v1.0.29 Vulkan Nativo 60 FPS Arena" width="440" /><br/><sub><b>60 FPS (17 ms)</b> — Arena de Avareza e HUD tátil</sub></td>
      <td align="center"><img src="screenshots/v1.0.29_native_greed_door.png" alt="Dante's Inferno Android v1.0.29 Vulkan Nativo" width="440" /><br/><sub><b>Vulkan Nativo</b> — Tela cheia sem bordas e geometria completa</sub></td>
    </tr>
  </table>
</p>

---

## ✨ Novidades da `v1.0.29`

### ⚡ Renderizador Nativo Vulkan (DiligentCore) e Estabilidade
- **Novo Renderizador Nativo opcional (DiligentCore Vulkan)** *(Configurações → Gráficos → Renderizador Nativo, requer reiniciar; Xenos continua como padrão)*: aquisição adiada + apresentação assíncrona, correções de `Clear`/`Resolve` parciais, estêncil e profundidade `D24`, cache de pipelines em segundo plano e reutilização de SRBs/texturas.
- **Medido no POCO F5 Pro (720p Nativo):** média de **56,10 FPS** (mediana 56,73), **0 travamentos > 100 ms** e áudio limpo (`0,0 underruns/s`).

### 🌐 Launcher Multi-Idioma e Correções de Compatibilidade (Issues #1 e #3)
- **Launcher em 4 idiomas:** **Português, Español, English e Русский** nas configurações.
- **Compatibilidade Mali / GPUs sem BC por hardware (Issue #3):** inicialização Vulkan sem exigir `geometryShader` nem `fillModeNonSolid`, e decodificação BC1/BC2/BC3/BC5 por CPU para RGBA8 no renderizador nativo.
- **Modo Seguro Turnip/Adreno (`noubwc,nolrz`), superfície Android 13 e volume (Issues #1 e #3):** opção segura para Adreno 6xx/Turnip v27, ajuste do tamanho da superfície antes do primeiro layout (Odin 2 Portal Android 13) e fallback seguro para os botões físicos de volume.

---

## ✨ Destaques da `v1.0.28`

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

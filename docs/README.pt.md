# Dante's Inferno — Port Nativo para Android (ARM64 / Vulkan)

Versão para Android mantida por [@moralesrenzo31-dot](https://github.com/moralesrenzo31-dot). Ao compartilhar, inclua o [link oficial do APK e das atualizações](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/latest). O APK não inclui os arquivos do jogo.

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
    <img src="https://img.shields.io/badge/⬇️_Baixar_Último_APK-v1.0.31_build_37_(ARM64)-B92C20?style=for-the-badge" alt="Baixar APK" />
  </a>
  <a href="https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new/choose">
    <img src="https://img.shields.io/badge/🧪_Enviar_Seus_FPS-GitHub-D4A762?style=for-the-badge" alt="Enviar FPS" />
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

## ✨ Novidades da `v1.0.31` (`versionCode 37`)

**[Compilação 37](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases/tag/v1.0.31-build.37)** · Instale o APK por cima da versão atual (preserva saves, ajustes, drivers e DLCs). Adiciona o modo opcional **4:3 · Tela cheia** apenas para telas 4:3 (`#24`, oculto em celulares `16:9`/`20:9`), corrige entrada e foco de controles externos (`#8`), registra o callback TU2 `0x822256A0` detectado em *Julgamentos de Santa Lúcia* (`#19`, `#8`) e grava em segundo plano a cada 120 ms a lista de shaders/pipelines (`pipelines.bin`) com checkpoint PSO em 5 s para preservar o pré-aquecimento nas próximas sessões (`#7`, `#4`).

- **SHA-256 do APK (`dantes_inferno_arm64.apk`):** `7d0136d683988022c8a526f3db66c98be96f832a48d0d3c455cd07a75c9f31b9` (`39.788.753` bytes, alinhamento ELF `16 KiB` em Base e TU2, mesma assinatura v2 para atualização sem perder dados).
- **Novo Launcher estilo console (4 idiomas), Meu Dispositivo, Backup Atômico de Saves e Diagnóstico Limpo:** guia de driver por GPU, autoconfiguração segura apenas em instalações novas (preservando ajustes e Turnip ao atualizar), backup/restauração `.zip` atômica com rollback em caso de erro e exportação limpa de diagnóstico (`DI31` + `sid=`).
- **Correções TU2 (#4, #11, #17, #19) e recuperação de superfície/cache PSO (#18, #7, #12, #15, #16):** registra os thunks ausentes da TU2 (`0x82531488`, `0x82531470`, `0x825B4998..E0`), remove o replay inválido `sub_8295BDB8`, aceita STFS e `.zip` no instalador TU2, adiciona **Desativar patch TU2 (voltar para Base 1.0)** protegendo saves/DLCs, corrige reanexação da superfície Vulkan no Android 14 e preserva o `VkPipelineCache` no driver do sistema. Verificado no POCO F5 Pro; dispositivos externos seguem pendentes de confirmação.

---

## ✨ Novidades da versão 1.0.30 (`r3` · `versionCode 32`)

- **Seletor exclusivo de renderizador e recuperação segura:** escolha entre **Automático**, **Nativo** e **Emulado (Xenos)** em *Configurações → Gráficos* (mantendo sua escolha anterior ao atualizar), veja no menu de pausa qual renderizador está ativo de verdade e use a **Recuperação na próxima abertura** (ou resgate automático de uma tentativa em `540p / 30 FPS / Vulkan do sistema / modo alternativo` após duas falhas) sem apagar suas configurações.
- **Filtro ampliado contra a fumaça branca ao carregar jogo (`SmokeGuard` r3 · [#6](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/6), [#16](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/16)):** cobre fundo de menu em movimento atrás da cena 3D, planos luma invertidos, passes divididos e lotes de até 384 índices no Nativo e no Xenos. Verificado no POCO F5 Pro; permanece aberto aguardando confirmação nos aparelhos da comunidade (`START` → `B` continua disponível caso ocorra).
- **Isolamento de cache GPU (`GraphicsCacheEpoch`), Gerenciador de DLC e instalador `default.xexp` ([#8](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/8), [#14](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/14), [#17](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/17)):** renova caches antigos de shaders ao atualizar o APK ou o Android sem apagar saves, DLCs ou ajustes; importa pacotes de DLC (trajes Base 1.0 verificados no POCO F5 Pro e *A Floresta Negra* confirmada pela comunidade; *Julgamentos de Santa Lúcia* é offline e pode pedir Xbox Live); e adiciona **Instalar default.xexp** para patches TU2 já extraídos.
- **Correção TU2 `0xD02`, guarda de memória no POCO X3 Pro e melhorias Mali ([#4](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/4), [#7](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/7), [#11](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/11), [#12](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/12), [#15](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/15)):** restaura o inicializador TU2 antes de `sub_82412530`, protege páginas recicladas de pilha e reservas `mmap` deslocadas no Android 12, evita preparar `mip 0` grandes no modo *Efeitos Leves*, reutiliza até 4 MiB na decodificação BC e amplia afinidade de CPU em chips `6+2`.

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

> [!WARNING]
> **Leia antes de baixar:** *Dante's Inferno* é um jogo pesado de **Xbox 360**. **Celulares de entrada / gama baixa (ex.: Helio G99 / Mali-G57) NÃO rodam o jogo com fluidez** (relatos da comunidade ficam em torno de **~7 FPS** mesmo quando abre). Até aparelhos intermediários podem ter quedas fortes em cutscenes em tempo real. Atender aos requisitos mínimos serve para testar se inicia, **não** garante 30 ou 60 FPS.

| Requisito | Mínimo (Experimental / Testes) | Recomendado (Jogável 720p–1080p) |
|---|---|---|
| **Sistema** | Android 8.0+ (API 26) | Android 12–15+ (API 31+, suporte ADPF) |
| **Arquitetura** | ARM 64-bit (`arm64-v8a`) + Tela sensível ao toque | ARMv8.2-A / ARMv9 (núcleos Big + Prime) |
| **Processador (SoC)** | Intermediário 64-bit (classe Dimensity 7300 / Snapdragon 7+ Gen 2 / 860) | Snapdragon 8+ Gen 1 / 8 Gen 2+ ou Dimensity 8350+ |
| **GPU** | Vulkan 1.1+ (Adreno 6xx / Mali-G68 / Mali-G615 MC2) | Adreno 7xx+ ou Mali-G615 MC6+ (Vulkan do sistema ou Turnip) |
| **RAM** | 6–8 GB | **8 GB ou mais** |
| **Armazenamento** | ~8 GB para sua cópia do jogo + espaço extra para cache e extração | UFS 3.0+ interno |

**Configuração inicial recomendada:** comece com **Vulkan do sistema** em **720p** (em aparelhos mais modestos teste **540p**; suba para **1080p** apenas após testar uma cena pesada). Em **Mali**, teste a opção **Efeitos Leves** no modo **Nativo** e reinicie para comparar. Em **Adreno**, compare separadamente um driver Turnip compatível.

---

## 🕹️ Como Instalar e Jogar

1. **Baixe o APK do launcher** (`dantes_inferno_arm64.apk`) na aba [Releases](https://github.com/moralesrenzo31-dot/DantesInferno-Android/releases).
2. **Instale o APK** no seu aparelho Android ARM64 e conceda permissão de armazenamento.
3. **Forneça sua própria cópia legal** de *Dante's Inferno (Xbox 360)* separadamente:
   - Selecione o arquivo `.iso` diretamente no launcher, **ou**
   - Coloque a pasta extraída (com `default.xex`, `bigfile0.viv` e `bigfile1.viv`) em `/sdcard/DantesInferno/game`.
4. **Escolha o perfil** (`Equilibrado · 720p` ou `Qualidade · 1080p`) e toque em **Iniciar Jogo**.

---

## 💬 Aparelhos Testados e Resultados Reais da Comunidade

Abaixo estão **resultados reais** do aparelho de desenvolvimento e dos relatos da comunidade para que você saiba o que esperar no seu celular **antes de baixar**. Aparelhos externos foram testados em versões anteriores (`v1.0.28`–`v1.0.29`) e ainda aguardam novo teste na `v1.0.30`.

| Aparelho | SoC / GPU | Driver / Renderizador | Resultado Observado (Versão) | Status e Notas |
|---|---|---|---|---|
| **POCO F5 Pro** | Snapdragon 8+ Gen 1 · Adreno 730 | Vulkan sistema · Nativo 720p | **56,1 FPS média** (mín. 42,4 em 249 s, `v1.0.29`); trajes DLC Base 1.0 e `1.0.30 r3` verificados | ✅ Base de desenvolvimento (atualização `1.0.30 r3` verificada) |
| **Tecno Pova 7 Ultra** | Dimensity 8350 · Mali-G615 MC6 (8 GB) | Vulkan sistema | **60 FPS** e DLC *The Dark Forest* confirmados (`v1.0.30`) | ✅ Jogável (testar `default.xexp` na `1.0.30 r3` · [#8](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/8)) |
| **Xiaomi Pad 7** | Adreno 732 | Turnip Mr Purple T31v1 / Sistema | **~60 FPS na maior parte do tempo** com Turnip; engasgos no driver do sistema (`v1.0.29`) | ✅ Jogável com Turnip ([#7](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/7) · pendente `1.0.30 r3`) |
| **POCO F5** | Snapdragon 7+ Gen 2 · Adreno 725 | Turnip / Sistema | Jogável na Base; tela preta na TU2 PT-BR (`#4`) e fumaça do menu (`#6`) relatadas (`v1.0.28–29`) | ⚠️ Jogável com ressalvas ([#1](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/1), [#4](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/4), [#6](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/6) · retestar `1.0.30 r3`) |
| **Motorola Edge 60 Fusion** | Dimensity 7300 · Mali-G615 MC2 (8 GB) | Vulkan sistema · Nativo 720p (limite 30 FPS, Efeitos Leves OFF) | **30 FPS estáveis em combate**, quedas para **7–8 FPS** na cena pesada da Beatriz (`v1.0.30`) | ⚠️ Mali intermediário ([#15](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/15), [#16](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/16) · retestar `1.0.30 r3`) |
| **REDMAGIC 9 Pro** | Snapdragon 8 Gen 3 · Adreno 750 | Vulkan sistema · 720p | Inicia com driver do sistema; tela preta intermitente / travamento ao melhorar habilidade (`v1.0.30`) | 🔧 Em investigação ([#18](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/18) · testar recuperação na `1.0.30 r3`) |
| **Samsung Galaxy M35 5G** | Exynos · Mali-G68 | Vulkan sistema | Confirmado que inicia após correção Mali (FPS contínuo não medido) | 🧪 Inicia ([#3](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/3) · FPS em jogo pendente) |
| **Aparelho com Helio G99** | MediaTek Helio G99 · Mali-G57 MC2 | Vulkan sistema | **~7 FPS relatados** (comunidade) | ❌ GPU de entrada — sem fluidez ([#3](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/3)) |
| **POCO X7 Pro** | Dimensity 8400 Ultra · Mali-G720 MC7 | Sistema / Panfrost (TU2) | Tela preta (Xenos) / fechamento (Nativo) na `v1.0.29` | 🔧 Em investigação ([#11](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/11) · retestar `v1.0.30`) |
| **POCO X3 Pro** | Snapdragon 860 · Adreno 640 (Android 12) | Sistema / Custom | Travou após logo da EA (Sistema) / tela preta (Custom) na `v1.0.29` | 🔧 Em investigação ([#12](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/12) · retestar `v1.0.30`) |
| **Odin 2 Portal** | Snapdragon 8 Gen 2 · Adreno 740 (Android 13) | 720p | Fechamento na cutscene inicial (`v1.0.29`) | 🔧 Em investigação ([#10](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/10) · retestar `v1.0.30`) |
| **Samsung Galaxy M55** | Snapdragon 7 Gen 1 · Adreno 644 (Android 16) | Sistema / Turnip | Fechamento ao abrir (`v1.0.28`) | 🔧 Em investigação ([#5](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/5) · retestar `v1.0.30`) |

[Ver lista completa de compatibilidade](../COMPATIBILITY.md) · [Enviar seus resultados](https://github.com/moralesrenzo31-dot/DantesInferno-Android/issues/new/choose)

Informe modelo, SoC/GPU, Android, driver, Base ou TU2, renderizador, resolução, limite de FPS e cena (primeira vs segunda execução).

---

## 🙏 Créditos e Aviso Legal
- Baseado em [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), SDL3, [libadrenotools](https://github.com/bylaws/libadrenotools) e no fork [vladector/Dantes-inferno-Android](https://github.com/vladector/Dantes-inferno-Android).
- *Dante's Inferno* é marca registrada da Electronic Arts / Visceral Games. Este repositório **não inclui arquivos protegidos por direitos autorais do jogo**.

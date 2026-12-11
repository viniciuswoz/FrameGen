<p align="center"><img src="res/framegen.png" width="128" alt="FrameGen"></p>

# FrameGen — gerador de quadros para placas AMD (v0.2.5)

Gera quadros intermediários a partir da captura de tela, no estilo do Lossless Scaling.
Funciona em qualquer GPU com DirectX 11 (todas as AMD desde as RX 400, e também NVIDIA e Intel).

## Como usar
1. Deixe o jogo em **tela cheia sem bordas** (borderless) no **monitor principal**.
   No modo tela cheia exclusiva o overlay não aparece por cima.
2. Abra o `FrameGen.exe`. A pasta `shaders` precisa ficar junto dele.
3. Na janela do FrameGen, ligue a **Geração de quadros** e escolha:
   - **FPS do jogo**: o FPS em que você travou o jogo, nos botões 30, 60 e 120 ou em
     qualquer valor de 20 a 240 no seletor **− +** (clique, segure ou use a roda do mouse).
     O FrameGen usa esse valor para espaçar os quadros gerados com o intervalo exato.
   - **Multiplicador**: **Auto** (padrão, um quadro por refresh do monitor, o mais fluido)
     ou fixo em 2x, 3x ou 4x.
   - **Gerador**: **Desempenho** (mais leve), **Equilibrado** ou **Qualidade** (padrão, menos distorção).
   A janela mostra o FPS base e o de saída em tempo real, a placa de vídeo detectada
   (fabricante, driver, memória, feature level do Direct3D), o monitor (resolução e Hz)
   e quantos FPS chegam na tela.
4. Volte ao jogo. No canto superior esquerdo aparece o **indicador** do FrameGen: o FPS do
   jogo e o da tela, e uma fileira de traços em que **roxo** é quadro gerado pelo FrameGen
   e **branco** é quadro novo do jogo. Se só aparecer branco, ou o indicador não aparecer,
   o FrameGen não está gerando quadros. Os atalhos globais continuam funcionando:

| Atalho | Função |
|---|---|
| `Ctrl+Alt+F` | Liga/desliga |
| `Ctrl+Alt+I` | Mostra/esconde o indicador no jogo |
| `Ctrl+Alt+1` | Multiplicador Auto (um quadro por refresh do monitor) |
| `Ctrl+Alt+2` / `3` / `4` | Multiplicador fixo 2x / 3x / 4x |
| `Ctrl+Alt+G` | Troca o gerador (Desempenho / Equilibrado / Qualidade) |
| `Ctrl+Alt+V` | Mostra os vetores de movimento (debug) |
| `Ctrl+Alt+Q` | Sair |

Fechar a janela encerra o programa. Para ver o log, abra com `FrameGen.exe --console`.

**Dica:** o FrameGen não consegue travar o FPS do jogo: trave-o no próprio jogo ou
no Radeon Chill no mesmo valor escolhido em **FPS do jogo**. Com o FPS base estável,
o ritmo dos quadros fica bem mais suave.
Desative o AFMF do driver enquanto usa o FrameGen.

## Requisitos
- Windows 10 versão 2004 ou mais novo, ou Windows 11
- Placa com DirectX 11 (feature level 11_0)

## Como compilar
**Visual Studio 2022:** abra a pasta do projeto (ele detecta o `CMakeLists.txt`) e compile.
**MinGW:**
```
x86_64-w64-mingw32-windres res/framegen.rc -O coff -o framegen.res.o
x86_64-w64-mingw32-g++ -std=c++17 -O2 -mwindows src/main.cpp src/ui.cpp framegen.res.o -o FrameGen.exe -ld3d11 -ldxgi -ldcomp -ld3dcompiler_47 -ld2d1 -ldwrite -ldwmapi -lwindowscodecs -lole32 -lavrt -luser32 -static
```

O ícone (`res/framegen.ico`) é gerado por `python tools/make_icon.py` (precisa do Pillow).

## Como funciona
```
Captura (Desktop Duplication)
  → luminância em 1/2 → pirâmide 1/4, 1/8, 1/16          (CS_Luma, CS_Down)
  → busca de movimento por blocos 8x8, do grosso pro fino (CS_Motion)
  → mediana 3x3 para limpar vetores errados                (CS_Median)
  → a cada refresh do monitor (WaitForVBlank), calcula a posição t
    no tempo em que o quadro vai aparecer:
    → escolhe, em meia resolução, o melhor vetor entre 5 ou 8
      candidatos (Equilibrado/Qualidade)                   (CS_Select)
    → em resolução cheia, refina entre os 4 vetores vizinhos e mistura
      o anterior e o atual deslocados por ele              (PS_Interp)
  → overlay DirectComposition, excluído da própria captura
```
Otimizações ativadas automaticamente: o feature level mais alto que a placa suporta
(até 12_1), swapchain no modelo *flip discard*, prioridade de GPU elevada
(`SetGPUThreadPriority`) e a thread de quadros registrada no MMCSS como "Games".
Em notebooks híbridos, o FrameGen avisa quando existe uma GPU mais forte que não
está ligada ao monitor (a captura sempre roda na GPU do monitor).
Os parâmetros de qualidade ficam no topo do `main.cpp`
(`kRadiusCoarse`, `kRadiusFine`, `kLambda`). Os shaders são compilados quando o
programa abre, então dá para editar o `framegen.hlsl` e só reabrir o programa.

## Limitações desta versão
- Adiciona cerca de 1 quadro real de atraso, como toda interpolação.
- Bordas de objetos que cobrem ou revelam o fundo ainda podem mostrar pequenos artefatos.
- Captura só o monitor principal e a tela inteira.

## Próximas etapas
- **v0.2 — Upscaling:** captura do jogo rodando em janela menor e ampliação com FSR 1 (EASU + RCAS, de código aberto)
- **v0.3 — Interface:** perfis por jogo, overlay de FPS dentro do jogo, atalhos configuráveis
- **v0.4 — Qualidade:** fluxo bidirecional, máscara de HUD, ritmo de quadros sincronizado com o VSync
- **v0.5 — Desempenho:** migração para D3D12 com async compute

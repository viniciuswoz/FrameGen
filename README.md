# FrameGen — gerador de quadros para placas AMD (v0.1)

Gera quadros intermediários a partir da captura de tela, no estilo do Lossless Scaling.
Funciona em qualquer GPU com DirectX 11 (todas as AMD desde as RX 400, e também NVIDIA e Intel).

## Como usar
1. Deixe o jogo em **tela cheia sem bordas** (borderless) no **monitor principal**.
   No modo tela cheia exclusiva o overlay não aparece por cima.
2. Abra o `FrameGen.exe`. A pasta `shaders` precisa ficar junto dele.
3. Volte ao jogo e use os atalhos:

| Atalho | Função |
|---|---|
| `Ctrl+Alt+F` | Liga/desliga |
| `Ctrl+Alt+2` / `3` / `4` | Multiplicador 2x / 3x / 4x |
| `Ctrl+Alt+V` | Mostra os vetores de movimento (debug) |
| `Ctrl+Alt+Q` | Sair |

O console mostra o FPS base e o FPS de saída.

**Dica:** limite o FPS do jogo (pelo próprio jogo ou pelo Radeon Chill) para
`taxa do monitor ÷ multiplicador`. Exemplo: 144 Hz em 2x → limite de 72 FPS.
Com o FPS base estável, o ritmo dos quadros fica bem mais suave.
Desative o AFMF do driver enquanto usa o FrameGen.

## Requisitos
- Windows 10 versão 2004 ou mais novo, ou Windows 11
- Placa com DirectX 11 (feature level 11_0)

## Como compilar
**Visual Studio 2022:** abra a pasta do projeto (ele detecta o `CMakeLists.txt`) e compile.
**MinGW:**
```
x86_64-w64-mingw32-g++ -std=c++17 -O2 src/main.cpp -o FrameGen.exe -ld3d11 -ldxgi -ldcomp -ld3dcompiler_47 -luser32 -static
```

## Como funciona
```
Captura (Desktop Duplication)
  → luminância em 1/2 → pirâmide 1/4, 1/8, 1/16          (CS_Luma, CS_Down)
  → busca de movimento por blocos 8x8, do grosso pro fino (CS_Motion)
  → mediana 3x3 para limpar vetores errados                (CS_Median)
  → para t = 1/N … (N-1)/N: mistura o anterior e o atual
    deslocados pelo vetor, com tratamento de oclusão       (PS_Interp)
  → overlay DirectComposition, excluído da própria captura
```
Os parâmetros de qualidade ficam no topo do `main.cpp`
(`kRadiusCoarse`, `kRadiusFine`, `kLambda`). Os shaders são compilados quando o
programa abre, então dá para editar o `framegen.hlsl` e só reabrir o programa.

## Limitações desta versão
- Adiciona cerca de 1 quadro real de atraso, como toda interpolação.
- HUD e textos parados podem "tremer" quando algo passa por trás deles.
- Captura só o monitor principal e a tela inteira.

## Próximas etapas
- **v0.2 — Upscaling:** captura do jogo rodando em janela menor e ampliação com FSR 1 (EASU + RCAS, de código aberto)
- **v0.3 — Interface:** janela de configuração com Dear ImGui, perfis por jogo, overlay de FPS, atalhos configuráveis
- **v0.4 — Qualidade:** fluxo bidirecional, máscara de HUD, ritmo de quadros sincronizado com o VSync
- **v0.5 — Desempenho:** migração para D3D12 com async compute

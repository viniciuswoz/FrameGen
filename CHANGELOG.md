# Histórico de versões

Cada seção `## vX.Y.Z — título` vira a descrição da release no GitHub quando a
tag `vX.Y.Z` é enviada (veja `.github/workflows/build.yml`). Antes de criar uma
tag, adicione a seção dela aqui no topo, no mesmo formato:

- **✨ Adicionado:** o que é novo
- **⚡ Desempenho:** melhorias de velocidade ou fluidez (se houver)
- **🔄 Mudanças:** o que mudou em relação à versão anterior
- **🐛 Correções:** bugs corrigidos (se houver)
- Link "Mudanças desde a vA.B.C" comparando com a versão anterior

## v0.2.1 — Placa de vídeo detectada e otimizações

### ✨ Adicionado
- **Seção "Placa de vídeo"** na janela, detectada automaticamente:
  - Fabricante (AMD, NVIDIA ou Intel) e nome da placa
  - Versão do driver
  - Memória de vídeo (dedicada ou compartilhada)
  - Versão do Direct3D em uso (feature level)
  - Monitor: resolução e taxa de atualização (Hz)
- **Aviso para notebooks híbridos**: indica quando existe uma GPU mais forte que não está ligada ao monitor
- **Dica de limite de FPS** calculada para o seu monitor, ex.: *"limite o jogo a 72 FPS (144 Hz ÷ 2x)"*, atualizada ao trocar o multiplicador

### ⚡ Desempenho
- Usa o **feature level mais alto** que a placa suporta (até 12_1); antes era sempre 11_0
- Swapchain no modelo **flip discard**, o mais moderno do Windows 10/11
- **Prioridade de GPU elevada** para o trabalho do FrameGen
- Loop de quadros registrado no **MMCSS "Games"**, para um ritmo de quadros mais estável

### 🔄 Mudanças
- O atalho do multiplicador (`Ctrl+Alt+2/3/4`) agora aparece ao lado do seletor, e o rodapé de atalhos foi removido para a janela ficar mais compacta

**Mudanças desde a v0.2.0:** https://github.com/viniciuswoz/FrameGen/compare/v0.2.0...v0.2.1

## v0.2.0 — Interface e ícone

Primeira versão com janela de controle. Antes (v0.1) o FrameGen era só um console controlado por atalhos.

### ✨ Adicionado
- **Janela de controle** minimalista em preto e roxo, desenhada com Direct2D (sem bibliotecas externas)
  - Interruptor animado para ligar/desligar a geração de quadros
  - Seletor de multiplicador **2x / 3x / 4x**
  - **FPS base** e **FPS de saída** em tempo real
  - Interruptor para mostrar os vetores de movimento (debug)
  - Cantos arredondados e sombra no Windows 11; janela arrastável por qualquer área vazia
  - `Esc` minimiza e `Espaço` liga/desliga
- **Ícone do aplicativo** embutido no `FrameGen.exe`, com nome e versão nas propriedades do arquivo
- Opção `FrameGen.exe --console` para abrir o log

### 🔄 Mudanças
- O programa não abre mais uma janela de console
- Fechar a janela encerra o FrameGen
- Erros de compilação dos shaders agora aparecem numa caixa de mensagem com os detalhes
- Os atalhos `Ctrl+Alt+F`, `Ctrl+Alt+2/3/4`, `Ctrl+Alt+V` e `Ctrl+Alt+Q` continuam funcionando, e a janela acompanha o que eles mudam

### 📦 Como usar
Baixe o `FrameGen-windows-x64.zip`, extraia e abra o `FrameGen.exe` (a pasta `shaders` precisa ficar junto dele). Deixe o jogo em **tela cheia sem bordas** no monitor principal.

## v0.1 — Primeira versão

- Geração de quadros por captura de tela (Desktop Duplication) com estimativa de movimento hierárquica na GPU
- Multiplicador 2x / 3x / 4x e visualização dos vetores de movimento
- Controle apenas por atalhos globais, com o FPS mostrado no console

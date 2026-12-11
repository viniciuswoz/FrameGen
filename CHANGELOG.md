# Histórico de versões

Cada seção `## vX.Y.Z — título` vira a descrição da release no GitHub quando a
tag `vX.Y.Z` é enviada (veja `.github/workflows/build.yml`). Antes de criar uma
tag, adicione a seção dela aqui no topo, no mesmo formato:

- **✨ Adicionado:** o que é novo
- **⚡ Desempenho:** melhorias de velocidade ou fluidez (se houver)
- **🔄 Mudanças:** o que mudou em relação à versão anterior
- **🐛 Correções:** bugs corrigidos (se houver)
- Link "Mudanças desde a vA.B.C" comparando com a versão anterior

## v0.2.5 — Mais leve na placa de vídeo

### ⚡ Desempenho
- **Gerador ~3x mais leve**: com o Auto, o FrameGen gera um quadro para cada refresh do monitor, e nos modos Equilibrado e Qualidade cada quadro testava vários vetores de movimento por pixel, em cores e em resolução cheia. Isso pesava na placa de vídeo e tirava desempenho do jogo. Agora a escolha do vetor é feita num passo separado, em meia resolução e só na luminância, e a resolução cheia só refina a escolha entre 4 vizinhos
  - Qualidade: de ~90 para ~26 leituras de textura por pixel
  - Equilibrado: de ~37 para ~19
- Na mesma simulação de antes, a imagem ficou **melhor**, não pior: o Qualidade foi de 30,5 para 32,5 dB, e o erro no HUD caiu de 0,020 para 0,001 (a imagem reduzida tem menos ruído, então a escolha erra menos)

### ✨ Adicionado
- **Indicador no jogo**: um selo roxo no canto superior esquerdo da tela, por cima do jogo, mostra que o FrameGen está ativo, o FPS do jogo e o da tela (ex.: *72 → 160 FPS*) e o gerador em uso. Uma fileira de traços mostra os últimos refreshes do monitor: **branco** quando chegou um quadro novo do jogo, **roxo** quando o quadro foi gerado pelo FrameGen. Liga e desliga em *Avançado → Indicador no jogo* ou com `Ctrl+Alt+I`. O selo fica fora da captura, então não entra nos quadros gerados
- **FPS do jogo com qualquer valor**: além de 30, 60 e 120, um seletor **− 72 +** aceita de 20 a 240 FPS. Clique para mudar de 1 em 1, segure para ir mais rápido ou use a roda do mouse sobre ele
- **Medidor de GPU** na janela, ao lado de "Taxa de quadros": quanto tempo de GPU o FrameGen gasta por quadro e que fração da placa ele ocupa. Fica laranja acima de 50%. O log (`--console`) mostra o mesmo

### 🐛 Correções
- **Menos quebras de ritmo**: o atraso de exibição agora deixa uma margem maior para quando a captura entrega um quadro do jogo um refresh atrasado. Numa simulação com a captura atrasando 10% dos quadros, os saltos caíram de 5,5% para 2,8% dos refreshes, e o atraso médio diminuiu ~1,5 ms

**Mudanças desde a v0.2.4:** https://github.com/viniciuswoz/FrameGen/compare/v0.2.4...v0.2.5

## v0.2.4 — Movimento mais fluido

### ⚡ Fluidez
- **Quadros sincronizados com o monitor**: antes, cada quadro era enviado num horário calculado a partir da chegada do quadro do jogo, sem esperar o refresh. Quando dois caíam no mesmo refresh, o Windows descartava um e o seguinte repetia o anterior, o que dava trancos. Agora o FrameGen espera cada refresh e manda exatamente um quadro
- **Cada quadro mostra o instante certo**: a posição do quadro gerado entre os dois reais é calculada pelo momento em que ele vai aparecer na tela, em vez de frações fixas (1/2, 1/3…). Um atraso que se ajusta sozinho mantém a exibição sempre entre os dois quadros reais
- Quando o jogo para (menu, carregamento), o FrameGen deixa de gerar quadros em vez de interpolar uma pausa longa

### ✨ Adicionado
- **Multiplicador "Auto"** (novo padrão, `Ctrl+Alt+1`): gera um quadro para cada refresh do monitor, seja qual for o FPS do jogo. É o modo mais fluido
- Com multiplicador fixo abaixo da taxa do monitor, a faixa de resultado avisa *"menos fluido"* e mostra quantos FPS o Auto daria

### 🔄 Mudanças
- "FPS do jogo" não troca mais o multiplicador sozinho; ele serve para o FrameGen espaçar os quadros pelo intervalo exato do jogo
- O atraso de entrada aumenta cerca de 7 ms em relação à v0.2.3, por causa da sincronização com o refresh

Numa simulação de 20 s com o jogo a 60 FPS (±1 ms de variação) e monitor de 160 Hz, a variação do atraso entre quadros caiu de 2,8 ms para 0,8 ms, e os refreshes com quadro repetido caíram de 25% para 0%.

**Mudanças desde a v0.2.3:** https://github.com/viniciuswoz/FrameGen/compare/v0.2.3...v0.2.4

## v0.2.3 — Escolha do gerador

### ✨ Adicionado
- **Seletor "Gerador"** na janela, com três opções:
  - **Desempenho**: o mais leve; testa só o movimento suavizado e "parado". Para placas mais fracas
  - **Equilibrado**: meio-termo; testa 5 movimentos por pixel
  - **Qualidade** (padrão): o gerador da v0.2.2, com 8 movimentos testados por pixel e o menor nível de distorção
- Atalho **`Ctrl+Alt+G`** para trocar de gerador sem sair do jogo
- **"FPS do jogo": 30, 60 ou 120**. Você informa a quantos FPS o jogo está travado e o FrameGen:
  - escolhe sozinho o maior multiplicador que cabe na taxa do monitor (ex.: 60 FPS num monitor de 160 Hz → 2x = 120 FPS)
  - usa o intervalo exato desse FPS para espaçar os quadros gerados, deixando o ritmo mais regular
  - mostra o resultado logo abaixo do multiplicador (*"Na tela: 120 FPS · 60 × 2x · monitor 160 Hz"*), com aviso quando passa da taxa do monitor
  - o multiplicador continua podendo ser trocado à mão

### 🔄 Mudanças
- **Janela nova, mais larga e em duas colunas**: à esquerda o ritmo (liga/desliga, FPS do jogo, multiplicador e resultado na tela, avançado) e à direita taxa de quadros, gerador e placa de vídeo. Ficou bem mais baixa e cabe em monitores menores
- Cabeçalho com ícone, nome e status lado a lado; o status mostra também o gerador em uso (ex.: "Ativo · 2x · Qualidade")
- A seção de FPS agora se chama "Taxa de quadros", para não confundir com o gerador "Desempenho"
- Com o FrameGen desligado, o FPS mostra "0" em cinza em vez de um traço comprido

### 🐛 Correções
- A dica de limite de FPS ficava por cima do título "Placa de vídeo"; ela virou a faixa de resultado do "FPS do jogo", com espaço próprio

Em um teste com fundo rolando, objeto rápido e HUD parado: Desempenho 25,4 dB, Equilibrado 29,4 dB e Qualidade 30,5 dB (PSNR; maior é melhor).

**Mudanças desde a v0.2.2:** https://github.com/viniciuswoz/FrameGen/compare/v0.2.2...v0.2.3

## v0.2.2 — Imagem sem distorção

### 🐛 Correções
- **Objetos entortando nos quadros gerados**: o vetor de movimento era misturado entre blocos vizinhos, e na borda de um objeto com o fundo isso criava um movimento que não pertencia a nenhum dos dois. Agora cada pixel testa 8 vetores candidatos e usa o que faz o quadro anterior e o atual baterem
- **HUD e textos tremendo**: o vetor "parado" agora é sempre um dos candidatos, então elementos fixos da tela ficam no lugar

### ⚡ Qualidade
- A busca de movimento testa também os vetores dos blocos vizinhos no nível mais grosso, o que melhora as bordas de objetos rápidos
- Campo de movimento mais estável (menos vetores soltos em áreas lisas)
- Em um teste com fundo rolando, objeto rápido e HUD parado, a qualidade dos quadros gerados subiu de cerca de 22 dB para 30 dB (PSNR) e o erro no HUD caiu de 0,22 para menos de 0,03

**Mudanças desde a v0.2.1:** https://github.com/viniciuswoz/FrameGen/compare/v0.2.1...v0.2.2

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

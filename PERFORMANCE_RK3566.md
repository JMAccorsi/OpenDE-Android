# OpenDE Android — desempenho no RK3566

Registro de decisões, medições e próximos experimentos. Atualizar este arquivo quando um teste gerar evidência nova ou mudar a prioridade. Última atualização: 1º de dezembro de 2026.

## Meta e cenário de trabalho

- **Meta:** 60 FPS sustentados a **640×480**, preservando a imagem e o comportamento do jogo. Orçamento de **16,67 ms por quadro**; acompanhar o p95 e confirmar a cadência de apresentação na tela. Registrar também ganhos incrementais que se repetirem.
- **Cena de iteração atual:** início de `01_NYC_UNATCOIsland.dx`, na doca. Câmera de referência: `(-4717.8, 10461.1, -256.2)`, yaw `57332`, pitch `853`, estado `PlayerWalking`.
- **Cenário anterior:** corredor inicial de `00_Training.dx`, olhando para o mármore sob as colunas dos dois lados. Câmera de referência: `(-1149.2, 825.8, -80.2)`, yaw `0`, pitch `0`, estado `PlayerWalking`. Mantido como referência visual dos reflexos.
- **Aparelho:** Rockchip RK3566 (`d253a2f17256ab3`), quatro núcleos, Mali‑G52, OpenGL ES 3.2, Android 13, tela física 640×480 a 60 Hz. Frequências observadas de até 1,992 GHz (CPU) e 800 MHz (GPU). Alimentação USB.
- **Configuração de referência:** VSync ligado, resolução nativa, sem limite de FPS configurado, HUD de diagnóstico desligado nas coletas rápidas e nos prints. Desligar VSync ou reduzir a resolução só para isolar gargalos; medir a meta na configuração de referência.

## Referências e resultados

Tempos em milissegundos. Os pares A/B abaixo comparam variantes no mesmo aparelho; os dados de rodadas curtas não sustentam conclusões sobre p95/p99 sem confirmação.

| Teste | FPS | p95 | Decisão |
|---|---:|---:|---|
| Treino, APK original, mediana de 3 × 1.200 quadros | 36,62 | 35,25 | Referência histórica; HUD de diagnóstico ligado. |
| Treino, coleta rápida com cache de decals | 38,73–38,82 | 33,62–34,10 | Referência para iteração, sem HUD de diagnóstico. |
| Seleção paralela de atores dos reflexos, confirmação de 300 quadros | 39,27 → **39,53** | 31,89 → **30,47** | Ganho pequeno repetido em ordem invertida. Reflexos: 8,03 → 7,69 ms. Opção `mirrorworker` ainda experimental e desligada por padrão. |
| Cache da oclusão do BSP, câmera parada, VSync ligado | 39,38 → 39,66 | 31,54 → 32,67 | Oclusão principal: 1,05 → 0,01 ms. Oclusão dos reflexos: 1,05 → 0,02 ms. Sem ganho convincente no quadro completo com VSync ligado. |
| VSync desligado, sem cache de oclusão, a 640×480 | 39,53 → 44,39 | 31,43 → 25,73 | Diagnóstico. A mudança de VSync alterou também o tempo observado dentro do renderer; medir apresentação antes de tirar conclusões sobre fluidez. |
| Cache da oclusão do BSP com VSync **desligado** | 44,35 → **47,86** | 25,68 → **23,86** | Melhor amostra de diagnóstico a 640×480, com câmera parada. Não é a referência de jogo nem valida 60 FPS. |
| Apresentação medida no SurfaceFlinger, cache de oclusão e seleção paralela ligados, VSync ligado → desligado | 39,65 → 46,84 | 33,41 → 33,41 | 125 intervalos por variante; p50 33,21 → 16,72 ms. O engine mediu 39,80 → 46,60 FPS. Ainda há quadros que ocupam dois ciclos de tela mesmo sem VSync no app. |
| Resolução reduzida, sem cache de oclusão, VSync ligado | 39,27 a 640×480; 39,67 a 480×360; 43,33 a 320×240 | 31,72; 30,76; 26,78 | Reduzir pixels em 75% não aproxima o suficiente de 60 FPS. Resolução restaurada para 640×480. |

### Ilha: referência e prioridades atuais

O cache de recorte dos decals contra o BSP é a otimização com maior ganho comprovado. Na doca de `01_NYC_UNATCOIsland`, com três amostras por variante no mesmo APK, o custo dos decals caiu de **7,17 para 0,72 ms**, os FPS passaram de **23,44 para 27,53 (+17,4%)** e o p95 caiu de **47,23 para 40,36 ms**. O piso da comparação direta permaneceu idêntico na região dos decals. No treino, o teste de uma amostra por variante deu 36,28 → 37,15 FPS.

Na doca, com cache ligado, o teste de 20 minutos deu **27,50 → 27,32 FPS** e p95 **40,44 → 40,69 ms** entre as medianas das amostras iniciais e finais. As leituras de frequência permaneceram em 1,992 GHz/800 MHz; ao fim, SoC a 71,1 °C e GPU a 70,0 °C. Uma amostra tardia teve p99 de 50,71 ms e mais atores ativos. Isso valida a estabilidade observada na doca, sem substituir um futuro teste sustentado no treino.

Ao retomar a ilha, o build de diagnóstico (APK debug com código nativo otimizado, cache de decals ativo, câmera fixa, VSync ligado e HUD de diagnóstico desligado) mediu:

| Rodada de 300 quadros | FPS | p95 | p99 | Simulação média | Render médio |
|---|---:|---:|---:|---:|---:|
| Logo após entrar no mapa | 25,29 | 46,66 ms | 49,72 ms | 15,02 ms | 21,67 ms |
| Após estabilizar o cenário | 28,16 | 40,16 ms | 43,69 ms | 10,97 ms | 21,56 ms |

Manter aquecimento e momento no mapa comparáveis no A/B. A diferença aqui veio principalmente da simulação. A rodada estabilizada fornece a referência rápida; não deve ser tratada como mediana de várias rodadas.

O `simpleperf` capturou **3.650 amostras de CPU em quatro segundos**, sem perdas. `World::moveActor` foi o maior símbolo (**12,85%**), seguido por `occludeView` (**5,59%**) e `gatherActorCandidates` (**4,44%**). A desmontagem do APK perfilado confirmou que **456 de 469 amostras de `moveActor`** estão em três instruções do laço que percorre uma cópia de `actors` para localizar quem está apoiado no ator que se move. As instruções acessam `destroyed` e `Base`; os testes de impacto não concentram esse custo. A primeira candidata deve reduzir essa busca, preservando a ordem, movimentos de quem está apoiado, eventos e mudanças de base durante callbacks. Incluir uma verificação funcional com um mover que carrega um ator ou o jogador, além do print e do benchmark parado.

**Índice de atores apoiados — ganho confirmado no benchmark, candidato ainda experimental.** `opt basedactorindex 0/1` usa um índice da relação `Base` durante o tick, mantendo os atores na ordem do snapshot do mundo. Ele é refeito quando muda o tick, a lista de atores vivos ou uma relação de base relevante. Se um movimento recursivo alterar uma base, a busca continua no restante do snapshot original. A busca original é o padrão e também atende movimentos fora do tick. O APK release `opende-rk3566-island-basedactorindex.apk` compilou e teve a assinatura verificada.

| A/B no mesmo APK, 640×480 e VSync ligado | Busca original | Índice ligado |
|---|---:|---:|
| Triagem, 180 quadros — FPS | 26,75 | 30,39 |
| Confirmação em ordem inversa, 300 quadros — FPS | 28,11 | **31,02** |
| Confirmação — tempo médio de quadro | 35,57 ms | **32,24 ms** |
| Confirmação — p95 / p99 | 40,38 / 42,54 ms | **35,39 / 37,26 ms** |
| Confirmação — tempo médio de simulação | 11,19 ms | **7,94 ms** |

A confirmação mostra **+10,4% em FPS médio**, com o mesmo número médio de atores atualizados e chamadas de VM. O tempo de render ficou próximo (21,49 → 21,29 ms). O comparativo da doca preserva a geometria; o NPC aparece em posições diferentes nas duas capturas.

**Verificação funcional passou no RK3566:** `tests/android/run-based-actor-index.ps1 -Apk <APK>` executa dois processos isolados, com o índice desligado e ligado, usando a mesma `libmain.so` do APK do A/B. O teste carrega a ilha, move uma plataforma carregando o jogador durante um tick real, usa o callback `ZoneChange` para retirar um ator e apoiar outro enquanto o movimento está em curso e checa um segundo movimento no mesmo tick. Saída dos dois modos:

```text
index=0 tick=1 callback_calls=1 carried_and_rebased=1 next_move=1 result=PASS
index=1 tick=1 callback_calls=1 carried_and_rebased=1 next_move=1 result=PASS
```

A versão arm64 compilou e vinculou com `-Werror`; `-BuildOnly` reproduz essa checagem sem aparelho. O teste de linha de comando direciona a consulta de armazenamento Android para seu diretório temporário, já que não tem Activity. O índice permanece desligado por padrão e foi ligado na sessão atual do aparelho.

**Cache de oclusão somado ao índice:** A/B na mesma câmera parada da doca, com VSync ligado, 30 quadros de aquecimento, e o índice de atores ativo nas duas variantes.

| A/B do cache de oclusão | Desligado | Ligado |
|---|---:|---:|
| Triagem, 180 quadros — FPS | 30,50 | 33,70 |
| Confirmação em ordem inversa, 300 quadros — FPS | 30,66 | **33,47** |
| Confirmação — p95 do engine | 36,24 ms | **33,93 ms** |
| Confirmação — render médio | 21,61 ms | **18,83 ms** |
| Apresentação no SurfaceFlinger, 126 intervalos | 30,71 FPS | **33,58 FPS** |
| p95 da apresentação | 33,64 ms | **33,45 ms** |

As duas variantes mantiveram 202 draw calls em média. A oclusão passou de 4,11 ms para abaixo da precisão do log (0,00 ms), e o comparativo visual preservou a geometria. O ganho de **9,2%** na confirmação é incremental sobre o índice e depende da câmera parada; não extrapolar para uma caminhada. O cache foi desligado ao fim do teste. O próximo alvo na ilha é medir com câmera em movimento e atacar a oclusão nos quadros em que o cache não pode ser reutilizado. A meta de 60 FPS exige que a apresentação ocupe um único ciclo da tela na grande maioria dos quadros.

**Caminhada na doca:** quatro passagens alternadas (`0, 1, 1, 0`), com índice de atores ligado, VSync ligado, 640×480 e o mesmo APK. Cada passagem começou em `(-4717.8, 10570.0, -256.2)`, yaw/pitch `0/0`, e segurou `W` durante 10 quadros de aquecimento e 60 medidos. Todas terminaram em `PlayerWalking`, com Y, altura e ângulos dentro da tolerância. O deslocamento total até a leitura após soltar `W` ficou entre **684,6 e 797,9 unidades**; o trecho é o mesmo, mas as janelas por número de quadros não têm distância idêntica. Descartamos uma tentativa antes da medição porque havia uma conversa em andamento e reabrimos o mapa.

| Mediana de duas passagens por variante | Cache desligado | Cache ligado |
|---|---:|---:|
| FPS do engine | 35,82 | 34,30 |
| p95 do engine | 32,39 ms | 34,00 ms |
| FPS apresentados | **35,87** | 34,14 |
| p95 da apresentação | 33,44 ms | 33,42 ms |
| Oclusão média (`occ`) | 1,665 ms | 1,655 ms |

Os intervalos de apresentação vêm da camada OpenDE no SurfaceFlinger, filtrada pela janela monotônica do benchmark, sem o aquecimento (59–60 intervalos por passagem). O cache não reduziu o trabalho de oclusão com câmera em movimento. As diferenças de distância e de atores em cena impedem atribuir a queda observada de FPS ao custo do cache em si. No trecho testado, o renderer ainda ocupa cerca de 16–17 ms e a simulação cerca de 9 ms, enquanto a oclusão ocupa apenas 1,65–1,68 ms. Priorizar uma redução de trabalho que também beneficie quadros com câmera em movimento, em vez de depender do cache ou perseguir só o custo da oclusão nesse trecho mais leve.

**Perfil e A/B durante a caminhada:** o `simpleperf` coletou 2.520 amostras sem perdas; **1.544** caíram na janela medida de 60 quadros. Com índice de atores ligado e cache de oclusão desligado, os três símbolos mais amostrados do engine foram `gatherActorCandidates` (**5,70%**), `World::tickActor` (**4,79%**) e `collectLights` (**4,08%**). `World::moveActor` ficou em **3,50%**. Na triagem, 62 de 88 amostras caíram em três instruções dos testes iniciais de destruição, classe e `bHidden`, antes da maior parte dos testes geométricos.

Antecipar a leitura de objetos e seus dados com prefetch foi a mudança isolada testada (`actorprefetch`), no mesmo APK, quatro passagens alternadas, com VSync ligado. Medianas das duas passagens por variante:

| A/B da pré-leitura de objetos | Desligada | Ligada |
|---|---:|---:|
| FPS apresentados | **36,77** | 35,37 |
| p95 da apresentação | **33,43 ms** | 33,48 ms |
| p95 do engine | **32,88 ms** | 32,99 ms |
| Render médio | **15,82 ms** | 16,31 ms |

**Retirado:** a pré-leitura não demonstrou ganho na caminhada. O comparativo preservou a geometria; a transmissão de Alex estava visível apenas numa das capturas, por isso não atribuir toda a diferença de FPS à pré-leitura. As amostras apontam para reduzir o número de objetos consultados, não apenas adiantar as mesmas leituras. Uma próxima hipótese é evitar varrer separadamente todos os atores para subsistemas que só aceitam classes específicas, preservando as verificações de estado mutável e o carregamento tardio. O resultado deste A/B é independente do ganho do índice de atores já verificado.

**Índice de espelhos móveis — ganho repetido na caminhada.** As 41 amostras de `collectMoverMirrors` no perfil anterior caíram na triagem inicial. `opt movermirrorindex 1` reutiliza uma lista ordenada de movers e atores ainda não carregados enquanto a lista do mundo não muda. A coleta continua verificando a cada quadro se o ator foi destruído, o `DrawType`, `bHidden`, brush, transformações e flags das superfícies. Outras listas de atores usam a varredura original. O candidato permanece desligado por padrão.

Mesmo APK release no RK3566, 640×480, VSync e índice de atores apoiados ligados, cache de oclusão desligado. Cada passagem mediu 60 quadros de caminhada após 10 de aquecimento. A triagem usou `0,1,1,0`; a confirmação usou `1,0,0,1` e recarregou a ilha antes de cada passagem, com **129 draw calls em média em todas as quatro passagens**. Medianas por variante:

| A/B do índice de espelhos móveis | Varredura original | Índice ativo |
|---|---:|---:|
| Triagem — FPS apresentados | 35,98 | **36,66** |
| Confirmação — FPS apresentados | 35,03 | **36,59** |
| Confirmação — p95 da apresentação | 33,53 ms | **33,44 ms** |
| Confirmação — p95 do engine | 34,12 ms | **32,30 ms** |
| Confirmação — render médio | 16,25 ms | **15,26 ms** |
| Confirmação — coleta de espelhos móveis | 0,95 ms | **0,11 ms** |

Na confirmação, a coleta economizou cerca de **0,84 ms por quadro** e a apresentação melhorou **4,5%**. Foram 59–60 intervalos de apresentação por passagem; o deslocamento total após soltar `W` variou entre 674,7 e 757,2 unidades. O p95 de apresentação continua perto de dois ciclos do display. As amostras de `collectLights` se concentram no acesso ao `LightType`, que pode mudar em atores de diferentes classes. Uma lista filtrada só pela classe não preservaria essa semântica.

Os comparativos no mesmo RK3566 preservaram a geometria da doca e os reflexos do piso na abertura de `00_Intro` e no corredor de `00_Training`. A sessão voltou à câmera de referência da doca com o índice de espelhos desligado. Para a próxima rodada, medir o caminho crítico de render e simulação em movimento com o índice ativo, separando CPU de espera pela fila de buffers antes de escolher outra otimização. A simulação ainda levou cerca de **8,8 ms** por quadro na confirmação.

### Caminhada na doca: caminho crítico no Perfetto

Trace de 6,5 s no RK3566, mesmo APK release e trecho de caminhada, 640×480 e VSync ligado, com os índices de atores e de espelhos móveis ativos e o cache de oclusão desligado. A janela medida após o aquecimento contém **60 buffers consecutivos** do jogo. A associação usa a fila OpenGL da `SDLThread` e os timestamps `desired`, `ready` e `present` da camada do OpenDE no SurfaceFlinger. A maior diferença de `desired` para `queueBuffer` foi **0,482 ms** e a de `present` para o FrameTimeline ficou abaixo de **0,001 ms**, após correção do relógio monotônico. O trace não reportou perdas.

Nesta captura foram **34,68 FPS apresentados**, p95 de **33,49 ms** (17 intervalos de um ciclo, 41 de dois e um de três). Essa é a janela instrumentada de diagnóstico; o A/B acima continua sendo a referência para o ganho do índice.

| Mediana por quadro, thread principal | Todos (60) | 1 ciclo (17) | 2 ciclos (41) |
|---|---:|---:|---:|
| Tempo entre fins de swap | 28,96 ms | 26,19 ms | 29,50 ms |
| CPU executando | **26,92 ms** | 24,77 ms | 27,49 ms |
| Pronta, aguardando CPU | 0,70 ms | 0,84 ms | 0,69 ms |
| Bloqueada | 0,58 ms | 0,29 ms | 0,78 ms |
| CPU no `DX_Render` | **14,59 ms** | 13,77 ms | 15,03 ms |
| CPU no `DX_Tick` | **8,89 ms** | 7,90 ms | 9,24 ms |
| Tempo de `DX_Swap` | 1,76 ms | 2,03 ms | 1,70 ms |

O `dequeueBuffer` dentro do render levou no máximo **0,16 ms de parede** e não teve bloqueio medido, assim como o `dequeueBuffer` no swap. A passagem de `queueBuffer` até `ready` teve mediana de **10,50 ms**, e de `ready` à apresentação, **24,31 ms**; são latências da fila de apresentação que podem se sobrepor ao quadro seguinte, não tempos bloqueados da thread do jogo. Mesmo o quadro com menos CPU na thread principal consumiu **22,53 ms**, acima do orçamento de **16,67 ms**. A caminhada tem um gargalo de trabalho na thread principal; a espera vista no treino não apareceu aqui.

No render, os maiores passes marcados na thread principal foram **atores (2,88 ms de CPU)** e **BSP (2,37 ms)**, seguidos de céu (1,97 ms), oclusão (1,62 ms) e canvas (1,57 ms). Outros **3,73 ms** ficaram fora desses marcadores e abrangem várias operações. A triagem dos atores consumiu **2,08 ms de CPU** na thread auxiliar (59 amostras), com mediana de **0,06 ms bloqueado** em `DX_ActorWait` na principal. Priorizar a emissão e submissão de atores/BSP e detalhar o CPU sem marcador antes de investir em reduzir a espera pela triagem ou alterar a fila de buffers.

### Caminhada na doca: preparação e submissão de atores e BSP

| Etapa | Tempo por quadro |
|---|---:|
| BSP — seleção de superfícies e lightmaps | 0,199 ms |
| BSP — preparação dos lotes opacos | 0,033 ms |
| BSP — upload de índices | 0,033 ms |
| BSP — submissão opaca (inclui mudanças de estado e draws) | **1,492 ms** |
| BSP — preparação translúcida | 0,045 ms |
| Atores — preparação inicial na principal | 0,13 ms |
| Atores — emissão, incluindo validação de visibilidade | **1,54 ms** |
| Atores — processamento final dos lotes | 1,33 ms |
| Malhas dentro do processamento final — preparação / upload / submissão | 0,02 / 0,18 / **0,49 ms** |

BSP: medianas de CPU de 59 amostras completas, nos marcadores do passe principal do trace anterior. Atores: médias de tempo de parede dos contadores do engine na mesma captura. A triagem paralela é separada da preparação inicial na thread principal. A submissão opaca foi o maior custo isolado de submissão; o upload de índices já ocupa uma fração pequena.

**Fusão de lotes opacos consecutivos — descartada.** O experimento agrupou lotes com o mesmo estado de material e iluminação, sem reordenar triângulos. No mesmo APK release, a 640×480, VSync ligado, índices de atores e espelhos móveis ligados e cache de oclusão desligado: quatro passagens `0,1,1,0`, recarregando a ilha antes de cada uma. Foram 10 quadros de aquecimento, 60 do engine e 59 intervalos do SurfaceFlinger por passagem.

| Mediana das duas passagens por variante | Original | Fusão ativa |
|---|---:|---:|
| Draw calls por quadro | 129 | 128 |
| Tempo médio do BSP | 2,34 ms | 2,29 ms |
| Tempo médio de render | 15,25 ms | 15,35 ms |
| FPS apresentados | 36,28 | 36,47 |
| p95 da apresentação | 33,45 ms | 33,46 ms |
| p95 do engine | 31,20 ms | 33,10 ms |

O contador mostrou **uma fusão por quadro** nas duas passagens ativas. A primeira comparação apresentou 36,47 FPS nos dois modos; a pequena diferença agregada não veio acompanhada de melhora no p95 ou no tempo total de render. O comparativo com a mesma câmera preservou a geometria. O código experimental foi retirado. O próximo alvo é decompor o custo de emissão de atores (1,54 ms), separando a atualização de `LastRenderTime` e seus testes de visibilidade da preparação de malhas e brushes.

### Caminhada na doca: custo dentro da emissão de atores

Benchmark instrumentado de 60 quadros, 640×480 com VSync, índices de atores apoiados e espelhos móveis ativos, cache de oclusão desligado. `emit[...]` divide o laço de emissão dos candidatos na vista principal, antes dos uploads e da submissão dos lotes:

| Tempo de parede médio por quadro | Referência |
|---|---:|
| Verificações de `LastRenderTime`, incluindo teste de linha de visão e escrita | 0,042 ms |
| Preparação de malhas, incluindo armas anexadas | **1,482 ms** |
| Preparação de brushes móveis | 0,014 ms |
| Emissão total | 1,56 ms |

A triagem anterior a esse laço continua em métricas separadas. O benchmark apresentou 36,47 FPS e p95 de 33,43 ms, com 59 intervalos. A preparação de malhas respondeu por **cerca de 95% da emissão** nesse trecho.

**Reuso de cor empacotada por vértice — descartado.** `meshpackedcolor` reutilizou a cor RGB já convertida para bytes nos triângulos que compartilham um vértice iluminado. Quatro passagens `0,1,1,0` no mesmo APK release, recarregando a ilha entre elas. Cada passagem mediu 60 quadros após 10 de aquecimento, com 58–59 intervalos no SurfaceFlinger e 129 chamadas de desenho por quadro nas quatro passagens.

| Mediana das duas passagens por variante | Original | Reuso de cor |
|---|---:|---:|
| Preparação de malhas | 1,486 ms | 1,451 ms |
| Render médio | 15,22 ms | 15,27 ms |
| FPS apresentados | 36,80 | 36,66 |
| p95 da apresentação | 33,46 ms | 33,46 ms |

A diferença local de **0,035 ms** não se traduziu em ganho na apresentação. As capturas da mesma câmera não mostraram alteração visível. Retirado o caminho experimental; mantida a instrumentação `emit[...]`. A emissão inteira custa apenas ~1,56 ms frente aos ~10 ms que ainda precisam sair da mediana de CPU da thread principal. Priorizar um perfil de custos maiores na simulação, ou localizar trabalho de render ainda sem marcador, antes de testar outra micro-otimização por vértice.

### Pesquisa externa: o que vale testar no RK3566

1. **Prioridade: procurar trabalho evitável no tick.** O [guia de otimização de jogos do Android](https://developer.android.com/games/optimize/optimization-tips) recomenda medir a hierarquia de chamadas para encontrar o custo real do tick; o [Simpleperf](https://developer.android.com/ndk/guides/simpleperf) distingue tempo no próprio símbolo do tempo em funções chamadas por ele. Cruzar um perfil com pilhas na `SDLThread` com `profdetail 1`, que já expõe VM de jogador, VM de atores, física e classes mais caras no OpenDE. Os contadores são diagnósticos; medir o A/B de FPS novamente sem `profdetail`. A [documentação de tick da Unreal](https://docs.unrealengine.com/5.0/en-US/actor-ticking-in-unreal-engine/) oferece o padrão de ativar atualizações por necessidade e respeitar dependências. Aqui a aplicação é procurar trabalho sem efeito ou atualização duplicada, preservando ordem, timers, estados latentes e callbacks; não copiar regras de UE5 nem usar a câmera como critério geral de simulação.
2. **Paralelizar tarefas com entradas estáveis.** O [guia de agendamento do Android](https://developer.android.com/agi/sys-trace/threads-scheduling) sugere sobrepor preparação de renderização à simulação quando não há dependência. O OpenDE já faz isso para luzes e triagem de atores com a oclusão/BSP. Antes de cogitar uma thread de render completa, localizar os **3,73 ms de CPU de render sem marcador** e procurar um trabalho independente que esteja de fato no caminho crítico. Dados mutáveis do mundo e chamadas GL devem manter uma fronteira explícita.
3. **A/B de compilação como complemento.** O [Clang documenta PGO](https://clang.llvm.org/docs/UsersManual.html#profile-guided-optimization), que complementa o `-O3` e ThinLTO já usados. Um teste barato de configuração seria comparar o código genérico com `-mtune=cortex-a55`: o NDK aceitou a opção e mostrou `-target-cpu generic` com `-tune-cpu cortex-a55`. PGO vale um teste separado, treinado com mais de uma cena e validado também fora das cenas de treinamento. Nenhum ganho foi medido para essas duas opções.
4. **Cadência depois de throughput.** O [Android Frame Pacing (Swappy)](https://developer.android.com/games/sdk/frame-pacing) usa timestamps e fences para melhorar a cadência. Pode ajudar quando se produz um quadro a tempo ou para um alvo de FPS que caiba no orçamento. Na caminhada, mesmo o quadro mais barato executou **22,53 ms de CPU principal** e nenhum dos 60 bloqueou em `dequeueBuffer`; não há evidência de que Swappy resolva a meta de 60 nessa cena.

**Checagem no aparelho:** os quatro núcleos reportam `CPU part: 0xd05` ([Cortex-A55 no Linux](https://github.com/torvalds/linux/blob/master/arch/arm64/include/asm/cputype.h)), sob a mesma política de frequência. A `SDLThread` já passou **93,3%** do tempo executando no núcleo 3 na janela do trace. O sistema estava com governador `performance` e frequência instantânea de **1,992 GHz**, o máximo anunciado; o trace não tinha eventos de frequência suficientes para confirmar isso durante toda a caminhada. `dumpsys performance_hint` retornou **`HAL Support: false`** nessa ROM. Isso tira afinidade e [ADPF Performance Hints](https://developer.android.com/ndk/reference/group/a-performance-hint) da prioridade deste aparelho, sem extrapolar para outras ROMs.

### Caminhada na doca: pilhas do tick e próximo A/B

`simpleperf` com pilhas DWARF (`cpu-clock:u` a 700 Hz, relógio monotônico), APK debug com as otimizações nativas do release, índices de atores apoiados e espelhos móveis ligados, cache de oclusão desligado, 640×480 com VSync. O PID e TID vêm do log do benchmark para distinguir a thread principal das outras threads com nome `SDLThread`. A captura com `profdetail 1` registrou **2.995 amostras sem perdas**; na janela de 60 quadros após o aquecimento, **1.129** eram da thread principal, todas com chamadores e mediana de nove quadros de pilha. **366** entraram em `World::tick` ou `World::tickActor`.

| Trecho | Contador: média de parede | Amostras inclusivas no tick |
|---|---:|---:|
| VM de atores | 2,993 ms | 161 (44,0%) para subárvores VM no conjunto |
| VM do jogador, incluindo input | 0,712 ms | incluída na contagem acima |
| `performPhysics` | 2,110 ms | 79 (21,6%) |
| Sincronização do hash de colisão | 0,59 ms | 25 (6,8%) |
| `World::moveActor` | — | 68 (18,6%) |
| Tick completo da thread do jogo | 9,72 ms | — |

Amostras inclusivas se sobrepõem; por exemplo, `moveActor` aparece abaixo de física. Os contadores de VM medem trechos do loop e não têm exatamente o mesmo escopo dos filtros de pilha. A janela instrumentada apresentou 34,26 FPS com p95 de 33,42 ms; serve para diagnóstico, não para comparar com APKs de A/B.

**Alvo isolado: reconstrução do índice de apoios.** A biblioteca embutida e a biblioteca com símbolos têm o mesmo Build ID `22dd687d76d1606bb197dfc1ef649c5014f1e884`. A desmontagem/linhas de fonte localizaram **47 das 50 amostras próprias de `World::moveActor`** em quatro instruções do laço de reconstrução do índice (`collision.cc`, leitura de `Base`), disparado por `physWalking` na maioria das pilhas de movimento. Isso é distinto da antiga varredura para cada movimento com o índice desligado. A VM é o maior bloco agregado, mas se distribui por vários caminhos; `CycleActors` apareceu como outra oportunidade, com **30 amostras próprias** no iterador nativo.

**Controle sem `profdetail`:** segunda caminhada válida com Simpleperf, **3.108 amostras sem perdas**, sendo **1.114** na thread principal e **357** no tick durante a janela medida. O tick foi de **9,31 ms** (sync do hash: 0,65 ms); VM e física responderam por 40,3% e 24,9% das pilhas inclusivas do tick. **48 das 51 amostras próprias de `moveActor`** caíram em duas das mesmas instruções do laço do índice, e o iterador `CycleActors` teve 24 amostras próprias. A apresentação ficou em 34,35 FPS / p95 de 33,47 ms com o profiler ainda ativo. Uma tentativa intermediária foi descartada por terminar fora da altura da rota.

**Próximo A/B escolhido:** comparar reconstrução por tick com reuso enquanto a lista de atores e as relações de apoio permanecerem válidas. `SetPropertyText` chama `fromText` diretamente (`src/core/natives_object.cc`), então a versão atualizada em `setBase` não é suficiente por si só. Antes de permitir reuso entre ticks, conferir invalidação para escritas de `Base`, spawn, destruição, troca de mapa e callbacks. O teste funcional existente já cobre troca de apoio durante o movimento; estender a verificação para mudanças entre ticks. Se a invalidação não puder ser garantida, preservar a reconstrução e priorizar a varredura de `CycleActors`, mantendo posição, ordem e alterações na lista durante a iteração. Medir reconstruções e custo do tick, e repetir o A/B da caminhada com `profdetail` desligado, incluindo FPS e p95 do SurfaceFlinger.

### Reuso do índice de apoios entre ticks

O experimento `opt basedactorreuse 1` mantém os grupos do índice entre ticks quando o snapshot de atores e a versão das relações continuam iguais. Na primeira consulta elegível de um novo tick, confere os valores de `Base` por uma lista compacta de endereços para detectar alterações que não passam por `setBase`. Uma divergência reconstrói o índice; a regra de continuar na cauda do snapshot após callbacks continua valendo.

O teste de linha de comando compilou com `-Werror` e passou no RK3566 nos três modos: varredura original, índice por tick e índice reutilizado. Foram conferidos o jogador carregado pela plataforma, troca de apoios no callback, um segundo movimento no mesmo tick, uso do índice no tick estável seguinte, troca direta de `Base`, troca por `setBase`, spawn de um ator já apoiado via template e remoção de ator da lista. Só o modo com reuso registrou `reused=1`, e uma escrita direta forçou `direct_rebuild=1`.

**Triagem:** mesmo APK release, 640×480, VSync, índice de apoios e índice de espelhos móveis ativos nas duas variantes, cache de oclusão desligado. Quatro passagens `0,1,1,0` com recarga do mapa, 60 quadros medidos por passagem após 10 de aquecimento, 58–60 intervalos do SurfaceFlinger. A variante com reuso reconstruiu em 45% dos quadros em média por passagem, contra 100% da referência. O tick caiu de **9,23 para 9,01 ms**, mas a apresentação ficou em **35,20 → 35,03 FPS** (p95 **33,51 → 33,52 ms**). As capturas com a mesma câmera preservaram a geometria.

**Confirmação `1,0,0,1`:** mesmas condições, 59 intervalos de apresentação em cada passagem. Valores abaixo são as medianas das duas passagens por variante:

| Caminhada no RK3566 | Índice por tick | Reuso entre ticks |
|---|---:|---:|
| Reconstruções por quadro | 1,00 | **0,38** |
| Reusos por quadro | 0,00 | **0,62** |
| Tick médio | 9,41 ms | **8,81 ms** |
| Render médio | 15,78 ms | 15,80 ms |
| FPS apresentados | 34,86 | 35,56 |
| p95 de apresentação | 33,45 ms | 33,46 ms |

A economia no tick se repetiu, mas o FPS apresentado variou em sentidos opostos nas duas rodadas e o p95 permaneceu acima de 33 ms. Uma passagem de referência na confirmação também teve um pouco mais de atores e chamadas de VM. Mantido como opção experimental desligada por padrão; ainda não há ganho de apresentação confirmado. `CycleActors` é o próximo alvo independente identificado nas pilhas.

### Caminhada na doca: varredura de `CycleActors`

No perfil de controle, 22 das 24 amostras próprias do iterador caíram nos testes de destruição e hierarquia de classe. O candidato `opt cyclepawnindex 1` testou uma lista ordenada de posições para `CycleActors(class'Pawn', ...)`, usado por `ScriptedPawn`. A lista é reconstruída quando `actorsVersion` muda; a cada retomada, a busca usa o tamanho atual da lista, mantém o cursor e o orçamento em slots do iterador original e ainda checa se o ator foi destruído. As outras classes continuam na varredura original.

No RK3566, um probe ligado à `libmain.so` do APK executou bytecode do iterador nativo nos dois modos. Ambos passaram para retorno ao início da lista, cursor inicial inválido, saída antecipada e alteração da lista dentro do corpo da iteração (marcação de destruído, inserção e remoção). Saída: `wrap=1 invalid_start=1 early_exit=1 live_mutation=1 result=PASS` nos dois modos. Uma comparação adicional dos algoritmos, em Python, produziu retornos, cursores, limites e contagens idênticos em 465.144 estados de listas pequenas.

O teste de regressão em `tests/unit/natives_test.cc` também rodou no RK3566 com a biblioteca do APK. O filtro `*CycleActors*` passou com **27 assertions em 2 casos**.

Na triagem (`0,1,1,0`), mesmo APK em 640×480, VSync ligado, índice de apoios e de espelhos móveis ativos, reuso entre ticks e cache de oclusão desligados. A ilha foi recarregada antes de cada passagem; cada amostra teve 60 quadros de engine e 59 intervalos de apresentação. A mediana por variante passou de **35,20 para 35,73 FPS apresentados**, p95 de **33,51 para 33,43 ms** e tick médio de **9,22 para 8,94 ms**. As capturas comparáveis preservaram a geometria da doca.

**Confirmação em ordem inversa (`1,0,0,1`), mesmas condições:**

| Mediana das duas passagens por variante | Varredura original | Índice de Pawn |
|---|---:|---:|
| FPS apresentados | 34,85 | **35,37** |
| p95 da apresentação | 33,47 ms | 33,47 ms |
| Tick médio | 9,38 ms | **9,12 ms** |
| Tempo médio do laço de atores | 7,61 ms | **7,38 ms** |
| Chamadas de desenho por quadro | 129 | 127 |

A economia de ~0,26–0,28 ms no tick e o ganho observado de ~1,5% na apresentação se repetiram em ordem inversa. A variante indexada teve menos trabalho de render em algumas passagens; não atribuir toda a diferença de FPS ao índice. O p95 continua em dois ciclos. Mantido como opção experimental, desligada por padrão. O próximo passo é testar o efeito combinado com o reuso do índice de apoios em uma amostra mais longa, ou abrir os ~3,73 ms de CPU ainda sem atribuição no render.

### Caminhada na doca: atribuição do restante do render

Novo Perfetto com os índices de apoios, espelhos móveis e `CycleActors` ativos, a 640×480 com VSync; sem reuso entre ticks ou cache de oclusão. Foram correlacionados 60 buffers consecutivos, com diferença máxima de **0,255 ms** entre `desired` e `queueBuffer` e abaixo de **0,001 ms** entre SurfaceFlinger e FrameTimeline. O render teve **14,79 ms de CPU** na mediana. Novos marcadores mostram:

| Trecho, CPU na thread principal | Mediana |
|---|---:|
| HUD em UnrealScript, incluindo callbacks de canvas e overlays do jogo | **1,87 ms** |
| Início do quadro | 0,60 ms |
| Coronas | 0,27 ms |
| Transparências | 0,25 ms |
| Volumetria | 0,19 ms |
| Coleta de espelhos móveis | 0,10 ms |
| Render ainda fora dos marcadores | **0,23 ms** |

As medianas por trecho são independentes. O marcador do HUD não inclui o envio final do canvas (1,54 ms de CPU, marcado separadamente). A captura instrumentada apresentou 34,34 FPS e p95 de 33,57 ms; nenhum dos 60 quadros bloqueou mais de 1 ms em `dequeueBuffer`. Nas pilhas de CPU anteriormente gravadas, `__dynamic_cast` foi a folha mais frequente dos caminhos de HUD (15 amostras), principalmente através de `virtualScale` (8). O candidato `opt uiminimalscale 1` evita a procura pela modal quando a escala base já é ≤ 1: a escala de ajuste da modal nunca é menor que 1, logo `min(base, ajuste)` sempre resulta na própria base nesse caso. Escalas acima de 1 continuam pelo caminho anterior.

**Triagem do atalho no HUD (`0,1,1,0`):** mesmo APK release, 640×480 com VSync, mesmos índices do Perfetto e recarga da ilha antes de cada passagem. Após 10 quadros de aquecimento, 60 quadros do engine e 58–59 intervalos do SurfaceFlinger por passagem. Medianas por variante: **36,10 → 36,35 FPS apresentados**, p95 de **33,50 → 33,45 ms**, render de **15,45 → 15,12 ms** e HUD de **2,040 → 1,522 ms**. O p95 do engine variou de 32,05 a 32,71 ms. As capturas na mesma câmera preservaram o HUD e a doca.

**Confirmação em ordem inversa (`1,0,0,1`), mesmas condições:**

| Mediana das duas passagens por variante | Escala original | Atalho ativo |
|---|---:|---:|
| FPS apresentados | 35,73 | **36,66** |
| p95 da apresentação | 33,48 ms | 33,47 ms |
| FPS do engine | 35,75 | **36,78** |
| p95 do engine | 33,81 ms | 33,01 ms |
| Render médio | 15,77 ms | **15,13 ms** |
| HUD médio | 2,030 ms | **1,518 ms** |
| Tick médio | 8,88 ms | 8,71 ms |

A economia de **~0,51 ms no HUD** se repetiu. O ganho observado na apresentação foi de **0,25 a 0,93 FPS**, com pequenas diferenças de simulação e de desenho entre passagens; o p95 continuou em dois ciclos. O probe ligado à biblioteca do APK passou em **seis casos de escala** no RK3566: 640×480 com escala automática e forçada abaixo de 1; 1920×1080 com escala forçada de 1 ou 2, e com escala automática com e sem modal visível. O atalho passou a ficar **ativo por padrão no Android**; `opt uiminimalscale 0` restaura o caminho de controle. O APK com o novo padrão foi compilado, teve a assinatura OTA verificada e foi instalado e aberto no RK3566.

O trabalho total na thread principal teve mediana de **26,38 ms de CPU** e excedeu **16,67 ms em 60 de 60 quadros**. Outro alvo com evidência é o céu (**1,95 ms de CPU**): nas pilhas anteriores, **45 das 49 amostras próprias de `drawSky`** caíram em dois pontos do laço que percorre todos os atores para selecionar os da zona do céu. A desmontagem mostrou os testes de `destroyed` e `Region.Zone` nesses pontos. Vale testar sobrepor essa seleção à preparação do céu, preservando ordem e consultando as zonas atuais.

### Caminhada na doca: seleção dos atores do céu em paralelo

`opt skyactorworker 1` usa a thread auxiliar existente para percorrer os atores na ordem original. As duas variantes executam o mesmo filtro: descartam entradas nulas e atores destruídos, leem a zona atual de cada ator e usam a posição no BSP se a região não estiver disponível. A thread principal faz a oclusão e o passe opaco do céu enquanto a auxiliar seleciona e espera antes de desenhar os atores. Sem polígonos de céu visíveis, a seleção não roda; com índice de zona zero, o desenho ainda recebe a lista completa. Não há cache entre quadros.

Protocolo: A/B `0,1,1,0` e confirmação `1,0,0,1`, no mesmo APK release, 640×480 com VSync. Índices de apoios, de espelhos móveis e de `CycleActors` e atalho do HUD ativos nos dois modos; reuso do índice de apoios e cache de oclusão desligados. Recarregar a ilha antes de cada passagem, aquecer 10 quadros e medir 60. A cadência e o p95 usam os timestamps da camada OpenDE no SurfaceFlinger.

| Mediana das duas passagens por variante | Triagem: principal → auxiliar | Ordem inversa: principal → auxiliar |
|---|---:|---:|
| FPS apresentados | 36,85 → **37,09** | 36,78 → **36,92** |
| p95 da apresentação | 33,49 → 33,45 ms | 33,51 → 33,45 ms |
| Passe do céu, tempo médio | 1,94 → **1,56 ms** | 1,94 → **1,69 ms** |
| Render médio | 15,25 → 14,82 ms | 15,10 → 15,00 ms |
| p95 do engine | 32,79 → 31,88 ms | 33,03 → 32,00 ms |

Cada passagem teve 58–60 intervalos no SurfaceFlinger. As capturas na mesma câmera preservaram o céu, a silhueta da cidade e a geometria da doca. A economia local se repetiu; o ganho de **0,14–0,24 FPS** na apresentação é pequeno e veio acompanhado de variações em outros passes. O p95 ainda ocupa dois ciclos. Mantido como opção experimental desligada por padrão.

**Perfetto de diagnóstico:** 60 buffers consecutivos por modo, sem perdas. O controle executou todas as 60 seleções na `SDLThread` (mediana de **1,010 ms de CPU**); no modo auxiliar, as 60 rodaram no worker (**1,051 ms de CPU**). A `SDLThread` ainda bloqueou uma mediana de **0,418 ms** na espera (p95 **1,983 ms**); em **58 de 60** quadros, a seleção ainda não tinha terminado quando a espera começou. A CPU da thread principal no passe do céu caiu de **1,96 para 0,96 ms**, mas parte dessa economia virou espera. A associação de cada buffer pelo instante em que ficou pronto concordou com a submissão mais próxima ao timestamp `desired` e com o FrameTimeline (erro até 0,001 ms na apresentação). Os números de FPS do A/B acima são das passagens sem trace.

### Caminhada na doca: iniciar a seleção do céu logo após as luzes

No mesmo APK, `skyactorworker 1` nos dois modos. O controle (`skyactorearly 0`) dispara a seleção no passe do céu. O candidato (`skyactorearly 1`) identifica a zona do céu usando a posição atual da câmera; a auxiliar sinaliza que as luzes estão prontas e executa o mesmo filtro ordenado em seguida. A principal pode passar da oclusão para o BSP do céu sem esperar toda a seleção. Espera pelos atores só antes de usá-los, ou antes de liberar a auxiliar para outra tarefa se o céu ficar fora da vista. Sem uma zona de céu válida, a execução segue o fluxo anterior. O teste antecipa apenas a seleção da vista principal; os reflexos mantêm a seleção no próprio passe.

Protocolo da caminhada anterior, com ordens `0,1,1,0` e `1,0,0,1`; Perfetto por variante em uma rodada separada `1,0`. Para detectar se o gargalo só mudou de lugar, medir o bloqueio da thread principal em cada uma das duas esperas e a soma por quadro antes de calcular mediana e p95. Medir também a sobreposição dos marcadores de seleção do céu e oclusão principal. FPS e p95 da apresentação vêm das rodadas sem trace.

| Mediana das duas passagens por variante | Triagem: no passe → após as luzes | Ordem inversa: no passe → após as luzes |
|---|---:|---:|
| FPS apresentados | 37,44 → 37,31 | 36,66 → 36,47 |
| p95 da apresentação | 33,47 → 33,48 ms | 33,42 → 33,48 ms |
| Passe do céu, tempo médio | 1,61 → 1,44 ms | 1,46 → 1,46 ms |
| Render médio | 14,64 → 14,59 ms | 14,93 → 14,90 ms |

Foram 58–59 intervalos de apresentação por passagem. As capturas na mesma câmera preservaram o céu, a silhueta da cidade, o HUD e a geometria da doca.

O Perfetto correlacionou 59 buffers consecutivos no controle e 60 no candidato, sem perdas. Toda seleção rodou na auxiliar. A antecipação sobrepôs a seleção à oclusão principal em **30/60 quadros** contra **0/59**; nos quadros com sobreposição, a mediana foi **0,100 ms**. A espera bloqueada pelo céu caiu de **0,445 para 0,328 ms**, e a soma de céu e luzes por quadro caiu de **0,650 para 0,364 ms** na mediana, com p95 de **3,124 para 1,662 ms**. A CPU principal ainda ultrapassou 16,67 ms em todos os quadros dos dois traces (mediana 25,14 → 25,23 ms).

**Retirado:** a menor espera não trouxe ganho na apresentação em nenhuma das ordens, e o p95 ficou em dois ciclos. O `skyactorworker` anterior continua experimental. Para reduzir o tempo do quadro, a própria varredura de cerca de **1,1 ms de CPU** é um alvo melhor do que antecipar novamente o mesmo trabalho.

### Caminhada na doca: uma só varredura para luzes e céu

`opt skylightscan 1` seleciona os atores do céu no mesmo laço que percorre a lista para coletar luzes. O controle (`0`) mantém duas passagens na auxiliar, com `skyactorworker 1` nos dois modos. O filtro do céu lê as zonas atuais, preserva a ordem da lista e mantém a consulta de posição no BSP quando a região não está disponível. O resultado só é usado na vista principal e se a zona coincidir com a do passe do céu; reflexos seguem pelo fluxo anterior. Isso elimina uma passada completa pela lista, mas a seleção passa a fazer parte do trabalho que precisa terminar antes de usar as luzes. A coleta conjunta pode rodar mesmo quando a oclusão depois determina que não há céu visível.

Mesmo protocolo da caminhada, no mesmo APK, com ordens `0,1,1,0` e `1,0,0,1`, capturas com a mesma câmera e cálculo de FPS e p95 pelo SurfaceFlinger. Uma passagem de Perfetto por modo, na ordem `1,0`, mede a CPU gasta nas duas coletas e o bloqueio combinado da thread principal. O marcador da varredura conjunta está dentro do marcador de coleta de luzes e não entra duas vezes no total.

| Mediana das duas passagens por variante | Triagem: separadas → conjunta | Ordem inversa: separadas → conjunta |
|---|---:|---:|
| FPS apresentados | 37,24 → **37,44** | 36,47 → **36,85** |
| p95 da apresentação | 33,45 → 33,47 ms | 33,46 → 33,46 ms |
| Passe do céu, tempo médio | 1,58 → 0,75 ms | 1,67 → 0,78 ms |
| Preparação das luzes, tempo médio na auxiliar | 1,89 → 2,36 ms | 1,85 → 2,38 ms |
| Render médio | 14,83 → 14,66 ms | 15,23 → 14,71 ms |

As oito passagens tiveram 59 intervalos de apresentação cada. As capturas na mesma câmera preservaram a iluminação, o céu e a geometria da doca.

O Perfetto confirmou **60 varreduras conjuntas e nenhuma separada para o céu** no candidato, contra 61 coletas de luzes e 61 seleções do céu no controle. A mediana de CPU para as duas coletas juntas caiu de **2,575 para 1,951 ms** (−0,624 ms; −24,2%). O bloqueio mediano combinado da principal caiu de **0,540 para 0,512 ms**, com p95 de **2,862 para 2,118 ms**. A varredura passou a bloquear na espera pelas luzes, portanto a queda de quase 0,9 ms no passe do céu não é uma economia equivalente no quadro. A CPU da thread principal ainda teve mediana de **24,90 ms** no candidato.

Mantido **experimental e desligado por padrão**: a economia de CPU e o pequeno ganho observado de 0,20–0,38 FPS justificam preservar a opção. A mediana do BSP também oscilou entre variantes na rodada invertida; não atribuir toda a diferença de apresentação à fusão. O p95 permaneceu em dois ciclos de tela.

### Caminhada na doca: despacho de propriedades na VM dos atores

Dois perfis Simpleperf com pilhas DWARF a 700 Hz (`cpu-clock:u`), com os mesmos índices e a varredura conjunta de luzes/céu ligados. O APK release não era perfilável nessa ROM; o APK debug usado na coleta tinha a mesma `libmain.so` do release (`Build ID 7e2271b8e3d9bd23af21930acd8cd1a0145092e8`). Foram 2.942 e 3.116 amostras no processo, sem perdas; nas janelas da caminhada, 2.095 amostras eram da thread principal, 714 dentro do tick. A VM dos atores mediu cerca de 2,8 ms por quadro no contador detalhado.

Dentro das pilhas de `World::tickActor`, `Frame::step` foi a maior folha da VM, com **80 amostras próprias** nas duas passagens. `Frame::readObject` teve outras **20**, e `copyStepProperty` **13**. `llvm-addr2line` associou pontos quentes ao despacho e à resolução de handles de propriedades; a desmontagem AArch64 mostrou um prólogo com salvamento de registradores e **832 bytes de pilha** no interpretador geral. `opt vmpropertystep 1` desvia as quatro instruções de leitura local, de instância e de default desse interpretador e usa o mesmo código de resolução de propriedade, atualização de `prop`/`propAddr` e cópia. O despacho rápido reserva 64 bytes; outros opcodes ainda chegam ao interpretador geral. A ordem e a frequência dos ticks permanecem as mesmas.

O A/B de apresentação usa o mesmo APK release, sem `profdetail` nem Simpleperf, a 640×480 com VSync. Mesma caminhada, com ordens `0,1,1,0` e `1,0,0,1`; a varredura conjunta de luzes/céu continua ligada nos dois modos.

| Mediana das duas passagens por variante | Triagem: geral → atalho | Ordem inversa: geral → atalho |
|---|---:|---:|
| FPS apresentados | 36,85 → **37,04** | 36,47 → **37,12** |
| p95 da apresentação | 33,51 → 33,45 ms | 33,60 → 33,49 ms |
| Tick médio | 9,20 → **8,96 ms** | 9,16 → **8,83 ms** |
| Render médio | 14,75 → 14,71 ms | 14,75 → 14,73 ms |

As passagens tiveram 58–59 intervalos do SurfaceFlinger. O tick caiu **0,24–0,33 ms** nas duas ordens, com variações pequenas de carga (770–774 atores atualizados e 116–119 chamadas de VM por quadro). A redução é do tick total, sem contador isolado do atalho no A/B. O p95 segue em dois ciclos de tela. As capturas na mesma câmera preservaram a doca, o céu e o HUD.

O teste arm64 ligado à própria biblioteca do APK fez **62 verificações** com os dois modos: os quatro opcodes preservaram valor, endereço e propriedade de referência, avanço do bytecode, destino nulo e cópia escalar/da matriz fixa. Os testes adicionais de probes desabilitados e parâmetros `out` passaram. O teste existente de funções `singular` falhou com as mesmas duas asserções no APK anterior; não é uma regressão do atalho.

Mantido como opção **experimental, desligada por padrão**. O A/B mede o atalho contra o caminho geral dentro do mesmo APK; o pequeno despacho adicional existe nos dois modos, de modo que esses números não medem o seu custo isolado em relação ao APK anterior.

### Caminhada na doca: reuso do índice de apoios com os ganhos recentes

Mesmo APK release do A/B da VM (`opende-rk3566-vmpropertystep.apk`), sem recompilação. Com VSync a 60 Hz e 640×480, as duas variantes usam `basedactorindex 1`, `movermirrorindex 1`, `cyclepawnindex 1`, `uiminimalscale 1`, `skyactorworker 1`, `skylightscan 1` e `vmpropertystep 1`, além do cache de recorte de decals padrão do Android. Cache de oclusão e `profdetail` desligados. A única alternância é `basedactorreuse 0/1`.

Ordens `0,1,1,0` e `1,0,0,1`, com recarga da ilha antes de cada passagem, 10 quadros de aquecimento e 60 medidos. O FPS apresentado e o p95 usam os intervalos de apresentação do SurfaceFlinger na janela do benchmark. Os contadores de reconstruções e reúsos por quadro conferem se o caminho de reuso foi exercitado.

| Mediana das duas passagens por variante | Triagem: por tick → reuso | Ordem inversa: por tick → reuso |
|---|---:|---:|
| FPS apresentados | 37,04 → **37,44** | 37,04 → **37,35** |
| p95 da apresentação | 33,48 → 33,45 ms | 33,44 → 33,48 ms |
| Tick médio | 8,97 → **8,61 ms** | 8,94 → **8,60 ms** |
| Render médio | 14,55 → 14,75 ms | 14,71 → 14,64 ms |
| Reconstruções por quadro | 1,00 → **0,45** | 1,00 → **0,44** |
| Reúsos por quadro | 0,00 → **0,55** | 0,00 → **0,56** |

Foram 59–60 intervalos de apresentação por passagem. O SHA-256 do APK instalado correspondeu ao arquivo local e o log do bridge confirmou os modos e as opções fixas. As capturas na mesma câmera preservaram a doca, o céu e o HUD.

Com os ganhos recentes ativos, o reuso economizou **0,34–0,36 ms no tick** e houve um ganho observado de **0,31–0,40 FPS** nas duas ordens. A variação do render entre passagens impede atribuir toda a diferença de apresentação ao índice. O p95 ficou em cerca de dois ciclos de tela; 60 FPS sustentados ainda não foram demonstrados. `basedactorreuse` segue experimental, desligado por padrão.

### Caminhada na doca: sincronização do hash de colisão

Dois perfis Simpleperf com pilhas DWARF a 700 Hz e os ganhos recentes ativos, incluindo o reuso do índice de apoios. `profdetail` desligado. A biblioteca do APK debug usado para o perfil tem o mesmo Build ID do release de referência (`9dd2503aa7ff1ac45b700394cd0e51420717b47f`). Foram 2.931 e 3.063 amostras sem perdas; na janela de medição, 689 no tick da thread principal e **59** em `CollisionHash::sync` ou abaixo. O contador `sync` do engine mediu **0,65 e 0,64 ms**; ele também inclui a preparação imediatamente ao redor da chamada.

`updateSlot` teve **54 amostras próprias** no tick. **37** estavam nas instruções que testam `destroyed` e `bCollideActors`, segundo `llvm-addr2line` e a desmontagem AArch64. O caminho geral reserva 192 bytes de pilha mesmo quando o ator não tem slot e volta sem modificar o hash. O candidato `opt collisionsyncskip 1` rejeita esses atores no laço de sincronização, usando o mesmo predicado de elegibilidade. A cada tick ainda são lidas as flags atuais; um ator recém-habilitado entra pelo caminho normal, um ator com slot é processado mesmo se perdeu a colisão, e ordem, limites e remoção de entradas antigas são mantidos.

A/B em um único APK release, nas ordens `0,1,1,0` e `1,0,0,1`, com a configuração da seção anterior mais `basedactorreuse 1` nos dois modos. Sem Simpleperf nem `profdetail`, mesma recarga e caminhar a 640×480 com VSync.

| Mediana das duas passagens por variante | Triagem: controle → atalho | Ordem inversa: controle → atalho |
|---|---:|---:|
| FPS apresentados | 37,64 → 37,43 | 37,63 → 37,35 |
| p95 da apresentação | 33,49 → 33,47 ms | 33,57 → 33,45 ms |
| Sincronização (contador `sync`) | 0,620 → 0,635 ms | 0,640 → 0,670 ms |
| Tick médio | 8,74 → 8,63 ms | 8,62 → 8,59 ms |
| Render médio | 14,51 → 14,84 ms | 14,49 → 14,82 ms |

Cada passagem teve 59–60 intervalos de apresentação. A desmontagem do APK A/B confirmou que o candidato realmente evita a chamada a `updateSlot` quando o ator inelegível não tem slot. Os testes de elegibilidade ainda são necessários para detectar alterações diretas; o custo medido de sincronização não caiu. As capturas na mesma câmera preservaram a doca, o céu e o HUD.

O teste arm64, ligado à biblioteca do APK A/B, passou com **2.539 verificações em três casos por modo**. Conferiu consultas por cilindro e ordem dos atores contra a referência, localização de movers, entrada/saída após alterar diretamente `bCollideActors`, movimento, mudança de raio e remoção de entradas.

**Retirado:** o atalho não reduziu o contador de sincronização e entregou menos FPS nas duas ordens. O p95 continuou em cerca de dois ciclos. A sincronização ainda precisa conferir as propriedades atuais e não mostrou ganho ao mover essa conferência para fora de `updateSlot`.

## O que já tentamos

| Área | Evidência | Status |
|---|---|---|
| Cache do recorte de decals | Reusa os polígonos já recortados contra o mesmo BSP; filtragem por zona e UV continuam sendo aplicadas no desenho. | **Mantido**, ligado por padrão no Android. `opt decalclip 0/1` para A/B. |
| Cobertura por blocos no `SpanBuffer` | Máscaras equivalentes em 30 mil entradas geradas. Na doca, oclusão 4,09 → 3,87 ms, mas FPS 27,53 → 27,56 e p95 40,70 → 40,80 ms. | **Retirado**: custo local caiu, quadro completo não. |
| Recorte retangular dos reflexos com scissor | Treino 39,28 → 39,47 FPS; reflexos continuaram em 7,9 ms. Prints preservaram o piso. | **Retirado**: sem ganho consistente. |
| Seleção de atores em paralelo no reflexo | Antecipou a seleção durante o desenho do BSP; ganho repetido na simulação do cenário de teste. | **Experimental**: `opt mirrorworker 0/1`. Validar em movimento e conferir a divisão de trabalho da thread auxiliar. |
| Shader de um único plano de recorte | Mali do RK3566 reporta `hasClipCull=0`. Shader simplificado: render 20,96 → 20,95 ms; p95 31,02 → 31,51 ms. | **Retirado**. Não repetir a troca apenas pela redução no número de planos. |
| Travessia compacta da visibilidade de atores | Nós compactos e pilha fixa: 39,53 → 39,52 FPS no treino. | **Retirado**. A função é cara, mas trocar layout e pilha não reduziu o quadro. |
| Cache da visibilidade estática do BSP | Elimina travessias com câmera e região de recorte idênticas. Benefício medido sem VSync; movimento ainda não medido. | **Experimental**: `opt bspvisibilitycache 0/1`, desligado por padrão. |
| Reutilização do estado do shader da cena | Com os caches e a seleção paralela iguais nas duas variantes: 39,81 → 39,70 FPS; render 20,50 → 20,65 ms; p99 34,64 → 37,69 ms. | **Retirado**: reduzir reativações do programa não melhorou o quadro. |
| Reuso da profundidade fora do espelho depois de desenhar o céu | O trace confirmou um clear a menos na segunda vista, preservando a segunda marcação do espelho. Triagem: 39,54 → 39,82 FPS. Confirmação em ordem inversa: 39,56 → 39,53 FPS; p95 31,15 → 32,24 ms. | **Retirado**: o ganho inicial não repetiu. Prints do piso preservados. |
| Reuso da triagem de atores entre reflexos | 180 quadros por variante, VSync ligado: 39,73 → 39,79 FPS, média 25,17 → 25,13 ms, p95 31,91 → 32,10 ms. O trace confirmou reuso nos 250 quadros associados à segunda vista. | **Retirado**: a triagem ficou mais rápida onde já era sobreposta pelo BSP; a espera da primeira vista não caiu. Piso preservado. |
| Início antecipado da triagem do primeiro reflexo | Espera pelo worker 1,045 → 0,895 ms; primeira vista 2,473 → 2,325 ms. Triagem de 180 quadros: média 25,27 → 25,11 ms. Confirmação em ordem inversa, 300 quadros: média 25,23 → 25,28 ms e p95 31,77 → 31,82 ms. | **Retirado**: houve ganho local de 0,15 ms, mas o tempo de quadro não melhorou na confirmação. Piso preservado. |

## Perfil e prioridades

- Com a imagem completa, a referência rápida mediu cerca de **21,1 ms em render** e **2,67 ms na simulação**. Só o renderer já excede o orçamento de 60 FPS. No corredor são **duas vistas refletidas por quadro**, aproximadamente **8 ms** no total: **1 ms** na oclusão e **6,9 ms** desenhando as vistas.
- Um ATrace de 148 quadros mediu na thread principal, durante `DX_Render`, medianas de **19,71 ms de parede**, **16,22 ms executando**, **2,97 ms bloqueada** e **0,40 ms pronta sem executar**. Tempos de CPU, GPU e espera podem se sobrepor; não somar médias de fases paralelas como se fossem tempo total do quadro.
- O `simpleperf` coletou **3.048 amostras de CPU em quatro segundos** sem perdas. Maiores símbolos: `sphereReachesVisible` (7,55%), `occludeView` (4,46%), `__memcpy` (4,27%), `gatherActorCandidates` (4,04%). São frações das amostras do processo, não percentuais do tempo total por quadro.

### Correlação quadro a quadro: engine e SurfaceFlinger

Dois traces Perfetto de 6,5 s no corredor a 640×480, com os caches e a seleção paralela iguais. A captura usou `DX_Render`, `DX_Swap`, `sched` e o FrameTimeline do display. Para associar cada apresentação aos quadros OpenGL da camada do jogo, o timestamp `frameReady` do SurfaceFlinger foi cruzado com o último `queueBuffer` anterior do thread SDL. Em cada trace os buffers associados eram consecutivos; com VSync ligado o timestamp desejado também ficou a menos de 1 ms da mesma submissão. Os timestamps de apresentação diferiram do FrameTimeline em no máximo **0,011 ms** dentro da janela comum. Sem VSync, a associação pelo buffer anterior é temporal: o trace não publicou um token da camada do jogo.

| VSync | Intervalo de tela | Quadros | Intervalo entre submissões | `DX_Render` | CPU executando no render | Bloqueio em `dequeueBuffer` dentro do render | `DX_Swap` |
|---|---|---:|---:|---:|---:|---:|---:|
| Ligado | 1 ciclo | 49 | 20,95 ms | 16,25 ms | 13,96 ms | 0,00 ms | 1,62 ms |
| Ligado | 2 ciclos | 52 | 29,25 ms | 24,37 ms | 14,69 ms | **7,06 ms** | 1,75 ms |
| Desligado | 1 ciclo | 66 | 21,75 ms | 17,33 ms | 14,50 ms | 0,00 ms | 1,08 ms |
| Desligado | 2 ciclos | 34 | 23,27 ms | 18,63 ms | 15,03 ms | 0,00 ms | 1,27 ms |

Tempos da tabela são medianas. Com VSync ligado, **48 de 52** quadros que ocuparam dois ciclos tiveram mais de 1 ms bloqueados em `dequeueBuffer` **dentro do render**, contra **3 de 49** dos que ocuparam um ciclo. O tempo de swap mudou pouco. Sem VSync, essa espera desapareceu, mas **34 de 100 intervalos** ainda ocuparam dois ciclos e a cadência de submissão continuou acima de 16,67 ms. Portanto, melhorar o agendamento do buffer pode reduzir a irregularidade, mas a meta também exige reduzir trabalho de CPU/submissão.

### Custo individual das duas vistas refletidas

Trace de referência em **252 quadros** a 640×480, VSync ligado, cache de visibilidade e seleção paralela ativos. As vistas estão numeradas pela ordem de desenho. Medianas em ms; as fases listadas não abrangem o passe inteiro.

| Vista | Total | Preparação BSP | Upload de índices BSP | Submissão BSP opaco | Passe de atores | Intervalo BSP → atores | Céu |
|---|---:|---:|---:|---:|---:|---:|---:|
| 1 | 2,409 | 0,110 | 0,000 | 0,063 | 0,843 | **1,022** | 0,000 |
| 2 | 4,519 | 0,331 | 0,033 | 0,798 | **2,020** | 0,012 | 0,570 |

A primeira vista tem pouco BSP e expõe a espera entre o fim do passe opaco e o início do passe de atores, onde o renderer aguarda o worker. Na segunda, o passe de atores custa mais e a sobreposição com o BSP quase elimina essa espera. Compartilhar apenas a preparação BSP teria um teto baixo (cerca de 0,44 ms somando as duas vistas). Na segunda vista, o clear redundante foi de fato eliminado, mas a mediana da máscara só caiu de 0,197 para 0,155 ms. A estratégia mais promissora é compartilhar a triagem de atores independente da câmera e continuar fazendo zona, frustum, recorte e ordenação separadamente por vista.

O A/B da triagem compartilhada confirmou o limite dessa abordagem: com 251/250 quadros nos traces, a triagem da segunda vista caiu de **0,495 para 0,227 ms**, mas a espera já era **0,004 ms** nas duas variantes. Seu passe de atores mediu **1,992 → 2,006 ms**, e a espera da primeira vista **1,076 → 1,063 ms**. Antecipar a primeira triagem para antes da marcação de profundidade e da preparação do BSP economizou **0,15 ms de espera**, em traces de 251/253 quadros, sem ganho repetível no quadro completo. Nesse corredor, a sobreposição adicional é curta. Os comparativos de ambos os experimentos preservaram as faixas laterais do piso.

Ordem de investigação registrada para o treino:

1. **Separar correções de cadência de ganhos de throughput.** A correlação localizou a espera em `dequeueBuffer`. Usar o modo sem VSync como diagnóstico rápido para medir se a mudança reduz o intervalo de submissão; voltar a VSync ligado e conferir a camada do jogo para validar cadência. Só investigar mudanças no momento de adquirir o back buffer se a espera persistir após reduzir o trabalho do quadro.
2. **Atacar o caminho crítico dos reflexos.** O reuso e a antecipação da triagem já foram testados. Na primeira vista, medir se é possível eliminar buscas de visibilidade sem repetir a troca de layout/pilha, que não ajudou. Na segunda, separar emissão, envio e consultas de atores dentro do passe de 2 ms. Preservar os testes que afetam a simulação e a imagem.
3. **Atribuir cópias e custo de submissão.** Coletar stacks para `__memcpy` e para as transições entre passes. Atacar a origem dominante (vértices/índices, canvas ou driver), com A/B no quadro completo. Evitar trocar de novo o layout da travessia da esfera sem evidência de trabalho eliminado.
4. **Verificar jogabilidade antes de consolidar.** Para um ganho confirmado no corredor, repetir em uma travessia curta no próprio `00_Training` para testar cache fora da câmera parada. Medir apresentação, p95/p99 e estabilidade a quente só quando o candidato se aproximar do orçamento.

Preservar o desenho dos dois lados do mármore, `invariant gl_Position`, o `polygonOffset` dos pré-passes de espelho e a ordenação de transparência. Não desativar reflexos, mudar detalhe ou reduzir resolução como parte da referência de 60 FPS.

## Coleta rápida e evidências

1. Usar `exec open 01_NYC_UNATCOIsland` para a cena atual e restaurar a câmera da doca com `teleport` e `ViewRotation`. Verificar posição, ângulo, estado e resolução em `debug_state.json`. Em um retorno ao treino, usar `exec open 00_Training` e a câmera do corredor. Manter o mesmo perfil do jogo e o mesmo build para as duas variantes sempre que possível.
2. Enviar pelo bridge `opt <opção> 0/1` e `bench 30 180 <rótulo>`, aguardando a linha do rótulo em `/sdcard/OpenDE/bench_results.txt`. Um par de amostras leva cerca de **11 segundos** de jogo a 39 FPS, sem contar compilação e instalação.
3. Fazer um print nativo de cada variante, **fora da medição**. Comparar o piso dos dois lados; pequenas diferenças em animações ou HUD devem ser verificadas em seu contexto. Só confirmar com 300 quadros em ordem invertida se houver queda no custo-alvo e no tempo total de quadro.
4. Registrar no documento a configuração, o FPS médio, p95/p99, custo do trecho, decisão e nome do artefato. Para reproduzir o perfil de CPU, usar o APK debug com as mesmas flags nativas de otimização e `simpleperf record -p <pid> --app com.opende.deusex -e cpu-clock:u -f 800 --duration 4` no aparelho.

Artefatos desta sessão em `%LOCALAPPDATA%\Temp\opencode\` (não versionados):

- `rk3566-training-worker-ab.txt` e `rk3566-training-worker-comparativo.png`
- `rk3566-training-bspcache-ab.txt` e `rk3566-training-bspcache-comparativo.png`
- `rk3566-training-reusesceneshader-ab.txt` e `rk3566-training-reusesceneshader-comparativo.png`
- `rk3566-training-resolution-diagnostic.txt` e `rk3566-training-vsync-diagnostic.txt`
- `rk3566-training-present-ab.txt` e `rk3566-training-present-0.txt` / `-1.txt` (timestamps do SurfaceFlinger)
- `rk3566-training-correlated-summary.txt`, `rk3566-training-correlated-vsync*.csv`, `rk3566-training-vsync*.perfetto-trace`, `rk3566-training-trace-latency-vsync*.txt` e `rk3566-correlate-present.py` (correlação por quadro)
- `rk3566-training-mirror-view-summary.txt`, `rk3566-training-mirror-view-*.perfetto-trace`, `rk3566-training-mirrorskydepth-ab.txt` e `rk3566-training-mirrorskydepth-comparativo.png`
- `rk3566-training-mirrorscreen-summary.txt`, `rk3566-training-mirror-screen-*.perfetto-trace`, `rk3566-training-mirrorscreen-ab.txt` e `rk3566-training-mirrorscreen-comparativo.png`
- `rk3566-training-earlymirroractors-summary.txt`, `rk3566-training-earlymirroractors-*.perfetto-trace`, `rk3566-training-earlymirroractors-ab.txt` e `rk3566-training-earlymirroractors-comparativo.png`
- `rk3566-training-atrace.txt` e `rk3566-training-simpleperf.txt`
- `rk3566-decals-ab.txt`, `rk3566-decals-termico.txt` e `rk3566-cache-ab-decal.png`
- `rk3566-island-restart-baseline.txt`, `rk3566-island-baseline-current.png`, `rk3566-island-simpleperf.txt` e `rk3566-island-move-pcs.txt`
- `rk3566-island-basedactorindex-ab.txt`, `rk3566-island-basedactorindex-comparativo.png` e `opende-rk3566-island-basedactorindex.apk`
- `rk3566-island-bspcache-ab.txt`, `rk3566-island-bspcache-comparativo.png` e `rk3566-island-bspcache-present-*.txt`
- `bench-island-walk.ps1`, `rk3566-island-walk-summary.txt`, `rk3566-island-walk-014626.json`, `rk3566-island-walk-014626.logcat.txt` e `rk3566_island_walk_014626_*-present.txt`
- `rk3566-island-walk-profile-hotspots.txt`, `rk3566_island_walk_014940_1_0.perf`, `rk3566-island-walk-actorprefetch-summary.txt`, `rk3566-island-walk-actorprefetch-comparativo.png` e `rk3566-island-walk-015210.json`
- `rk3566-island-walk-movermirrorindex-{triagem,confirmacao}.txt`, `rk3566-island-walk-movermirrorindex-comparativo.png`, `rk3566-island-walk-{015622,015730}.json` e `opende-rk3566-island-movermirrorindex.apk`
- `rk3566-movermirrorindex-{intro,training}-comparativo.png`
- `rk3566_island_walk_020113_1_1.{perfetto-trace,correlated.csv}`, `rk3566_island_walk_020113_1_1-present.txt`, `rk3566-island-walk-020113.{json,logcat.txt}`, `rk3566-correlate-island-walk.py` e `rk3566-island-walk-trace-{summary,worker}.txt`
- `rk3566-island-walk-bsp-phases.txt`
- `rk3566-island-walk-mergebsp-{summary.txt,comparativo.png}`, `rk3566-island-walk-020828.json` e `opende-rk3566-island-mergebsp.apk`
- `rk3566-island-walk-actor-emission-profile.txt` e `rk3566-island-walk-021256.json`
- `rk3566-island-walk-meshpackedcolor-{summary.txt,comparativo.png}`, `rk3566-island-walk-021445.json` e `opende-rk3566-island-meshpackedcolor.apk`
- `rk3566-island-walk-tick-stacks-summary.txt`, `rk3566-analyze-tick-stacks.py`, `rk3566-island-walk-022109.json` e `rk3566_island_walk_022109_1_1.{perf,main-stacks.txt}`
- `rk3566-island-walk-tick-stacks-control.txt`, `rk3566-island-walk-022415.json` e `rk3566_island_walk_022415_1_1.{perf,main-stacks.txt}`
- `rk3566-basedactorreuse-functional.txt` e `opende-rk3566-island-basedactorreuse.apk`
- `rk3566-island-walk-basedactorreuse-{triagem.txt,comparativo.png}` e `rk3566-island-walk-022838.json`
- `rk3566-island-walk-basedactorreuse-confirmacao.txt` e `rk3566-island-walk-023012.json`
- `rk3566-cycleactors-probe.cc`, `rk3566-cycleactors-functional.txt`, `rk3566-cycleactors-catch.txt` e `opende-rk3566-island-cyclepawnindex.apk`
- `rk3566-island-walk-cyclepawnindex-{triagem.txt,comparativo.png}` e `rk3566-island-walk-023525.json`
- `rk3566-island-walk-cyclepawnindex-confirmacao.txt` e `rk3566-island-walk-023659.json`
- `rk3566-island-render-breakdown.txt`, `rk3566-island-walk-024239.json` e `rk3566_island_walk_024239_1_1.{perfetto-trace,correlated.csv}`
- `opende-rk3566-uiminimalscale.apk`, `rk3566-island-walk-024457.json` e `rk3566-island-walk-uiminimalscale-{triagem.txt,comparativo.png}`
- `rk3566-island-walk-024625.json`, `rk3566-island-walk-uiminimalscale-confirmacao.txt` e `rk3566-uiminimalscale-{probe.cc,functional.txt}`
- `opende-rk3566-hudscale.apk` (atalho do HUD ativo por padrão)
- `opende-rk3566-skyactorworker.apk`, `rk3566-island-walk-025127.json` e `rk3566-island-walk-025246.json`
- `rk3566-island-walk-skyactorworker-{triagem.txt,confirmacao.txt,comparativo.png,triagem-comparativo.png,perfetto.txt}`
- `rk3566-island-walk-025411.json` e `rk3566_island_walk_025411_{1_0,2_1}.{perfetto-trace,correlated.csv}`
- `opende-rk3566-skyactorearly.apk` e `rk3566-island-walk-{025838,025958,030111}.json`
- `rk3566-island-walk-skyactorearly-{triagem.txt,confirmacao.txt,comparativo.png,triagem-comparativo.png,perfetto.txt}` e `rk3566_island_walk_030111_{1_1,2_0}.{perfetto-trace,correlated.csv}`
- `opende-rk3566-skylightscan.apk` e `rk3566-island-walk-{030622,030740,030852}.json`
- `rk3566-island-walk-skylightscan-{triagem.txt,confirmacao.txt,comparativo.png,triagem-comparativo.png,perfetto.txt}` e `rk3566_island_walk_030852_{1_1,2_0}.{perfetto-trace,correlated.csv}`
- `rk3566-vm-actor-profile-stacks.txt`, `rk3566-island-walk-031145.json` e `rk3566_island_walk_031145_{1_1,2_1}.{perf,main-stacks.txt}`
- `opende-rk3566-vmpropertystep.apk`, `rk3566-island-walk-{031423,031541}.json` e `rk3566-island-walk-vmpropertystep-{triagem.txt,confirmacao.txt,comparativo.png}`
- `rk3566-vmpropertystep-{arm64.txt,functional-isolado.txt,functional.txt,singular-controle.txt}`
- `rk3566-island-walk-{031832,031945}.json` e `rk3566_island_walk_{031832,031945}_*-present.txt`
- `rk3566-basedactorreuse-combinado-{triagem,confirmacao}.{txt,png}` e `rk3566-basedactorreuse-combinado-opcoes.txt`
- `rk3566-collision-sync-profile-stacks.txt`, `rk3566-island-walk-032210.json` e `rk3566_island_walk_032210_{1_1,2_1}.{perf,main-stacks.txt}`
- `opende-rk3566-collisionsyncskip.apk`, `rk3566-island-walk-{032422,032540}.json` e `rk3566-island-walk-collisionsyncskip-{triagem.txt,confirmacao.txt,comparativo.png}`
- `rk3566-collisionsyncskip-arm64.txt` e `rk3566-collisionsyncskip-functional-{0,1}.txt`
- `bench-training.ps1`: triagem local que verifica a câmera, captura um print por variante e grava o resultado A/B.

## 10. Sessão de Continuação — Milestone 1 (>= 45 FPS) e Lotes 1–5a (47.5 FPS / 49.2 FPS SF)

Partindo do baseline já com os ganhos anteriores ativos na árvore (`38.04 FPS` engine / `38.10 FPS` SurfaceFlinger, `mean=26.29 ms`, `rk3566-island-walk-123720.json` em `01_NYC_UNATCOIsland`, `640x480` VSync ON, `perfhud 0`), avançamos até **~47.5 FPS na engine / ~49.2 FPS no SurfaceFlinger** sem nenhuma alteração visual.

### Otimizações validadas e mantidas
1. **Audio (`src/audio/audio.cc`):** `Ext` em `double` no Android (substituindo `long double` 128-bit em software), cache de `staticAmbientActors` (`0..firstDynamicActor`), filtro `squaredDistance` antes de `cast<USound>`/mutex, e varredura dinâmica `1/4` por frame (`40.02 FPS`, `rk3566-island-walk-124412.json`).
2. **VM (`src/core/vm.cc`, `src/core/name.{h,cc}`):** extração de opcodes frios/com buffers de pilha de `Frame::stepSlow` para helpers `[[gnu::noinline]]`, expansão do fast-path em `Frame::step` (incluindo casts `0x3A..0x45`), cache `FastPropEntry` compactado para `16B x 1024` (`16 KB`, dentro da L1 D-cache de 32 KB do Cortex-A55) com cópia inline de `Vector`/`Rotator` (`12B`) e `Color` (`4B`), `Name::fromIndex` inline via `detail::gNameCount`, e outline de `warnMissingEndParms` em `vm::callFunction`.
3. **RTTI & Lookup de Propriedades (`src/core/object.{h,cc}`, `src/engine/resources.h`, `src/extension/windows.h`):** especializações `OBJ_*` em `typeBits` para `UModel`, `UWindow`, `UTabGroupWindow`, `UModalWindow` e `URootWindow` (eliminando `__dynamic_cast` no HUD/render) e substituição de `std::unordered_map` em `UStruct::findProperty` por scan linear (`<= 12`) + tabela open-addressed flat.
4. **Canvas2D / GL (`src/render/gl_canvas.{h,cc}`, `src/render/gl_device.{h,cc}`, `src/render/gl_shader.cc`, `src/render/texture_cache.cc`):** bypass de `setClip` em viewport cheia, cache de estado em `GLCanvas::flush()`, merge não-sobreposto de batches (`QuadSpan` + `sortedVertices`, `dc 128->110`), early-out em `UberShader::setDynamicLights` (quando vazio ou idêntico), remoção de `setScale(1,1)` redundante em `drawBatch` opaco, e lookup antecipado em `TextureCache::getMasked` antes de `ProceduralTextures::isProcedural`.
5. **World, Colisão, AI & Console (`src/engine/world.{h,cc}`, `src/engine/collision.cc`, `src/engine/collision_hash.{h,cc}`, `src/engine/ai.cc`, `src/engine/console.cc`, `src/engine/natives_engine.cc`, `src/engine/physics.cc`, `src/deusex/natives_deusex.cc`, `src/game/rumble.cc`):** `actorDestroySeq` por `World`, `nextCycledActor` generalizado, skip de `bStatic` sem `Base` útil, `CollisionHash` fast-sync + cache de cilindro (`hasCylinderCache`) + prefetch, `DistanceFromPlayer` preguiçoso com `distSq` + prefetch `+4` em `World::tick`, guarda `type->senders == nullptr` em `UEventManager::process`, cache de luzes em `aiLightLevel`, `Name(...)` estáticos em `tickPawnSenses`/`main.cc`, `actor::LastRenderTime` direto em `nativeLastRendered`, `rotationVector` preguiçoso em `physWalking`, e cache de offsets em `RumbleEngine` / `AlliancesEx` / `readInput`.
6. **Cena & Paralelismo Multi-Core (`src/render/scene_renderer.{h,cc}`, `src/game/main.cc`):**
   - Cache estático de `collectLights` (`staticLightPrepared`, `staticLightColors`, `staticAnimatedLightIndices`, `staticDynamicLightCandidates`, `placedDynamicActors`), derrubando `lgt` de `2.47 ms` para **`0.63–0.66 ms`** e batendo o **Milestone 1** (`45.09 / 44.99 FPS` engine, `44.78 / 45.51 FPS` SF, `rk3566-island-walk-132638.json`).
   - Filtro de `PF_Mirrored` no índice de `collectMoverMirrors` (`0.12 -> 0.02 ms`), cache estático de atores renderizáveis em `gatherActorCandidates`, projeção `absAxis` em `occludeView::boxVisible`, reordenação `nodeStamp` em `drawDetail`, pré-computação paralela de geometria/iluminação de meshes e LOS de Pawns no `worker` durante `drawLevelGeometry` (`emit[mesh] 1.45 -> 0.48 ms` com `w=0.00 ms`), e `audio::update` assíncrono sobreposto ao `SDL_GL_SwapWindow`.
- **Testes descartados:** `-mtune=cortex-a55` (`39.68/39.48` vs `40.02`) e `std::sort` no BSP opaco (`bsp 2.28 -> 2.34 ms`).

### Resultados Finais da Sessão (`rk3566-island-walk-140813.json`)
- **Engine (`bench-island-walk.ps1`, `-Modes @(1,1) -ReloadEachRun`):**
  - Run 1: **`47.12 FPS`** (`mean=21.22 ms`, `p50=20.78 ms`, `p95=26.54 ms`), `tick=6.48 ms`, `render=12.70 ms` (`lgt=0.66`, `occ=1.64`, `sky=0.75`, `bsp=2.49`, `act=3.50`, `hud=1.357`, `emit[mesh]=0.493`), `swap=1.71 ms`.
  - Run 2: **`47.54 FPS`** (`mean=21.03 ms`, `p50=20.39 ms`, `p95=25.27 ms`), `tick=6.55 ms`, `render=12.41 ms` (`lgt=0.63`, `occ=1.64`, `sky=0.71`, `bsp=2.33`, `act=3.58`, `hud=1.286`, `emit[mesh]=0.476`), `swap=1.81 ms`.
- **SurfaceFlinger (`rk3566_island_walk_140813_{1,2}_1-present.txt`):** **`48.57 FPS`** (`sf_mean=20.59 ms`, `p95=33.40 ms`) e **`49.19 FPS`** (`sf_mean=20.33 ms`, `p95=33.43 ms`).
- **Regressão Funcional e Visual:** `tests\android\run-based-actor-index.ps1` **PASS** nos 3 modos (`0`, `1 reuse=0`, `1 reuse=1`); capturas de `01_NYC_UNATCOIsland` e `00_Intro` (`rk3566-movermirrorindex-intro-1-{8,10,14}.png`) visualmente limpas.

### Descobertas do Simpleperf DWARF (`rk3566_island_walk_140255_1_1.perf`)
Para ir de **`~21.0 ms` (`47.5 FPS`)** até **`<= 16.67 ms` (`60 FPS`)**, falta cortar **`~4.5 ms`**. O profile na thread principal (`8265:SDLThread`, `n=2334`) aponta exatamente onde está o tempo:
1. **`libGLES_mali.so` driver CPU (`32.9%` inclusive / `26.4%` self):**
   - `GLCanvas::flush()` (`139` samples, `cf=1.1–1.4 ms` em `OpenDE_Perf`, 37 batches/texturas do HUD), `drawStaticIndexed` (`115`), `drawStaticRanges` (`109`), `drawRange` (`72`), `eglSwapBuffers` (`53`).
   - Em `OpenDE_Perf`, `flushTranslucent` (`t`) alterna entre `0.30 ms` e `2.2–2.4 ms` (`s=1.76–1.96 ms` na água `drtywater_a`) por sincronização/submissão no Mali.
2. **`World::tickActor` (`25.9%` inclusive = `~5.0 ms`):** `vm::Call::run()` consome `~2.5–3.0 ms` (~117 chamadas/frame), `performPhysics`/`moveActor` `~1.0 ms`, `CollisionHash::sync`/`updateSlot` `~0.56 ms`, `UEventManager::process` `~0.4 ms`, e corpo de `tickActor` (`161` self samples, checagens de `owner`/`bStasis`).
3. **`occludeView` + `SpanBuffer` (`9.7%` = `~1.64 ms`):** `occludeView` (`143` self), `polygonVisible` (`41`), `gatherVisible` (`25`), `occlude` (`17`).

### Próximos Passos para 60 FPS
1. **Clang PGO no RK3566 (`-fprofile-generate` -> coletar `.profraw` em `01_NYC_UNATCOIsland`, `00_Training`, `00_Intro` -> `llvm-profdata` -> `-fprofile-use`):** deve render **~1.5–2.5 ms** em Cortex-A55 in-order (melhor layout de i-cache e branch prediction em `vm.cc`, `world.cc` e `scene_renderer.cc`).
2. **Identificar e otimizar as top classes de UnrealScript `Tick()` (`OpenDE_TickTop` via `world->profDetail = true`):** descobrir quais 2–3 classes dominam os `~3.0 ms` de VM no `tickActor` e otimizar/sobrescrever hot loops puros via `vm::registerScriptOverride` mantendo semântica idêntica.
3. **Reduzir custo de driver Mali / `GLCanvas::flush` (`1.2 ms`):** investigar redução de draw calls no HUD (ex.: atlas/batching de ícones/fontes ou reduzir `glUseProgram` / `glBindTexture` redundantes entre UI e 3D) e investigar os picos de `flushTranslucent` (`s=1.8 ms`).
4. **Otimizar `occludeView` / `SpanBuffer` (`1.64 ms`):** vetorização/NEON ou corte antecipado de `processPolygon` / `polygonVisible` e redução de `actor->data` cache misses em `World::tickActor`.

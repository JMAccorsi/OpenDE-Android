# OpenDE Android — desempenho no RK3566

### 6 de dezembro — novo alvo: toda a sequência de Play Intro a 60 FPS

Abrir **Play Intro** no menu de Deus Ex no RK3566 (Wi-Fi `192.168.1.2:5555`, 640×480, VSync). O teste vai de `dxonly` a `00_Intro` e de volta a `dxonly`, sem pular diálogos ou modificar a câmera. A meta vale para cada cenário. Registrar FPS e p95 de apresentação da camada BLAST, intervalos de múltiplos refreshes e o pior trecho de cinco segundos, além da média. Separar as duas cargas de mapa; conservar os atrasos dos cortes internos. O [medidor](tests/android/measure-play-intro.py) também aceita `--analyze-only` para conferir os arquivos já coletados.

**Referência da intro.** O APK recebido do Antigravity foi conferido no aparelho (`cefa8d31…727f`, PGO b13); ver [RETOMADA_CODEX.md](RETOMADA_CODEX.md) para as 13 opções. Com essas opções, `mirrorworker`, `movermirrorindex`, `bspvisibilitycache` e `skylightscan` ligados, HUD de performance desligado: **5.064 intervalos em 133,61 s, 37,90 FPS SF, p95 50,06 ms**. Em 2.294 intervalos perdeu-se pelo menos um ciclo; pior janela **70–75 s, 20,45 FPS**, p95 66,76 ms. Carga de entrada/saída: 1,77/0,20 s. O histórico SF manteve sobreposição em toda a passagem cronometrada. A passagem com screenshots perdeu uma sobreposição; usar apenas para inspeção de cenas.

**Onde investigar.** Perfil separado de ~25 s no miolo da intro: 13.957 amostras da thread principal, zero perdas, símbolos da biblioteca de mesmo Build ID (`ea7cb622a480db85794d20242733b523c926c2d2`). `World::cleanupDestroyed` teve 2.612 amostras próprias, `World::destroy` 1.183. A instrução mais amostrada (1.624) está na verificação de cada referência de objeto. Os tempos de CPU não incluem a espera pela GPU. Evidências em `Temp/opencode/intro-sf-20261206-021652/`: `timed-reference/{playback.json,windows-5s.csv,present-ns.txt,map-states.json}`, `baseline/contact.jpg`, `main.perf`, `profile.txt`, `reference-symbols.so`.

**`singlescrub` — manter como opção experimental, padrão desligado.** Um ator registrado após `runtimeStart` já é visitado na passagem sobre a tabela global; confirmar posição e identidade antes de dispensar a visita duplicada. Oito reproduções completas, processo reiniciado e mesmo APK b13 `43932ec2…ad9e`, sem perda de histórico SF: controle → candidato **38,278 → 38,664 FPS** em ABBA e **39,003 → 40,634** em BAAB. Agrupando todos os intervalos: **38,641 → 39,649 FPS**, p95 **50,0485 → 50,0287 ms**, intervalos longos **8.925/20.655 → 8.886/21.194**. Houve variação entre reproduções; os piores trechos de cinco segundos do candidato ainda ficaram entre 20,45 e 23,43 FPS (mínimo exato em `windows-5s.csv`). Os 120 ticks (37.452.148 bytes) e os 120 quadros RGBA da animação foram idênticos nas quatro execuções; passaram os 16 quadros EGL da intro e os de treino, ilha e água. Probe específico preservou referência viva e limpou referência destruída em ator colocado no mapa, ator criado em runtime e objeto de runtime fora de `World::actors`. Ver `intro-sf-20261206-021652/{combined.txt,checks.txt,sim-compare.txt}`. O benchmark de apresentação cobre a intro inteira; os testes de pixels são amostras, não comparação de todos os quadros da cinemática.

**Diagnóstico da varredura restante.** Em cinco limpezas reais (58–112 s), após eliminar a visita duplicada, foram examinados 56.264–77.205 slots. No segundo 72: 2.060 objetos, 70.652 slots, 11.372 não nulos, 1 referência destruída. No segundo 81: 2.116 objetos, 73.163 slots, 11.789 não nulos, 2 destruídas. Havia 31.484 slots nulos agrupáveis de quatro em quatro em endereços contíguos nessa segunda amostra. `Light`, `BloodSplat`, `PathNode` e `ShellCasing` foram os maiores conjuntos de referências. Não pular classes inteiras: atores e mods podem escrever nesses campos. A instrumentação foi retirada e o APK `43932ec2…ad9e` reinstalado e verificado. Evidência: `intro-ref-layout-20261206-030121/{layout-*.csv,summary.txt,restored.txt}`.

**`quadscrub` sobre `singlescrub=1`**, mesmo APK b13 `468151c4…23f0`, oito intros completas: **38,69 → 38,78 FPS** em ABBA, **38,44 → 39,59** em BAAB. Agregado **38,56 → 39,18 FPS**, p95 **50,045 → 50,040 ms**, intervalos longos **9.109/20.612 → 8.970/20.944**. O pior trecho de cada reprodução com `quadscrub=1` deu **20,32–21,98 FPS**. A diferença em ABBA foi pequena frente à dispersão; deixar experimental, sem somar os ganhos de séries separadas. Nos quatro modos do probe coincidiram 120 ticks, 120 quadros da animação e os 19 quadros adicionais; foram testados ponteiros vivos, nulos e destruídos em diferentes posições de `Touching`. Dados: `intro-quad-20261206-030815/{combined.txt,checks.txt,sim-compare.txt}`.

**Janelas disjuntas.** O medidor passou a atribuir cada intervalo ao instante da nova apresentação. As janelas anteriores incluíam os intervalos que cruzavam seus dois limites; nas 17 passagens reanalisadas o FPS global e o p95 são idênticos. Os CSVs corrigidos estão no subdiretório `exact-5s` de cada passagem. Na referência, 70–75 s tem **20,4 FPS**. Nas quatro passagens com as duas opções ativas: **39,25 FPS em 0–5 s**, **57,60 em 35–40 s**, **21,00 em 70–75 s**, **33,50 em 75–80 s**, **21,30 em 80–85 s**. Nesta última janela nenhum intervalo terminou em um único refresh. As medianas das amostras de `tickMs/renderMs` (médias móveis do motor, não tempos de GPU) foram **18,48/22,95 ms** em 70–75 s e **20,34/21,68 ms** em 80–85 s. As 27 janelas estão em `intro-quad-20261206-030815/quadscrub-by-scene.csv`.

**`destroyprefetch` — retirado.** Antecipar leituras de `Owner` e `Touching` em `World::destroy` deu **37,889 → 40,752 FPS** em ABBA, mas **39,203 → 39,071** em BAAB. O agregado de oito intros (**38,546 → 39,911**, p95 **50,048 → 50,022 ms**) esconde a inversão. A carga também variou: entre 65 e 115 s, a mediana dos atores atualizados variou de 672 a 1.069 por passagem. Ficou apenas a correção de percorrer os índices até o limite inicial, relendo o próximo slot após os callbacks: `LostChild`/`UnTouch` mantiveram a ordem `LAAB` inclusive quando `LostChild` realocou o vetor.

**Orçamento nos trechos lentos.** Com o prefetch desligado, em passagens de diagnóstico separadas da medição de FPS, perto de 71 e 81 s a thread principal executou **29,91 e 31,37 ms por intervalo entre ticks**. Os jobs pendentes do Mali ocuparam **11,13 e 8,02 ms**, em parte sobrepostos à CPU. Aos 81 s, a simulação usou **11,73 ms** e o render **17,69 ms** de CPU da principal. Os reflexos usaram **9,40 ms** desses 17,69: **6,82 ms** na cena refletida e **1,69 ms** na visibilidade. Não somar pai e filho. O pareamento dos jobs foi ambíguo nas capturas de 5 e 59 s. Dados: `intro-destroy-prefetch-20261206-034145/{combined.txt,workload.txt,budget-0-s*.stages.json,budget-0-s*.perfetto-trace.gpu.txt}`.

**`classexports` — ganho na média, sem ganho consistente nas duas janelas críticas.** O HUD touch repetia `findClass`: 256/257 amostras próprias de `Linker::findExport` vieram dessa consulta. O cache experimental guarda o índice da exportação por nome e instância do pacote; não armazena um ponteiro de classe que poderia ficar inválido após `rebind`. No mesmo APK `656b28eb…4873`, `singlescrub=1`, `quadscrub=1`, oito intros pelo menu, sem lacuna de histórico:

| Ordem | FPS apresentados, desligado → ligado | p95 (ms) | 70–75 s (FPS) | 80–85 s (FPS) |
|---|---:|---:|---:|---:|
| ABBA | 39,25 → 40,29 | 50,032 → 50,033 | 21,70 → 21,50 | 22,50 → 21,30 |
| BAAB | 37,46 → 39,15 | 50,062 → 50,046 | 19,30 → 19,90 | 19,70 → 20,20 |
| Oito passagens | 38,36 → 39,72 | 50,051 → 50,040 | 20,50 → 20,70 | 21,10 → 20,75 |

Os intervalos de múltiplos refreshes passaram de **9.111/20.504** a **8.580/21.232**. Entre as quatro passagens com o cache ligado, a pior janela de cada uma ficou entre **19,0 e 22,8 FPS**. Manter desligado por padrão. Passaram a consulta de 1.158 classes, `rebind`, troca do pacote e classe viva após consulta sem resultado; simulação e RGBA coincidiram nos 120 quadros em movimento e nas referências adicionais. Ver `intro-classcache-20261206-041840/{aggregate.json,by-scene.csv,checks.txt,sim-compare.txt}`.

**Cadência nos cortes.** Em uma passagem visual separada, gravei a tela do RK a 320×240 e inspecionei os quadros imediatamente antes/depois das mudanças. O fim da carga cai em **6,025 s no vídeo**: pausa de 1,903 s no vídeo e 1,901 s no SurfaceFlinger, seguida de 0,148/0,150 s; na saída, 0,201 s em ambos. Usei esse marco para marcar 21 cortes internos, entre **8,54 e 128,17 s de reprodução**. O vídeo serve para localizar os cortes; a cadência vem das passagens **sem gravação**. `tests/android/measure-play-intro.py SAIDA --analyze-only --cut-s ...` mede as apresentações em ±1 s de cada marca e o maior intervalo que cruzou a janela, mesmo quando o próximo quadro só apareceu depois dela. As marcas são aproximadas nas outras reproduções. Ver `intro-clip-actors-20261206-042755/visual-reference/{confirmed-cuts.json,confirmed-cut-review.jpg,timeline.jpg}`.

**Atraso de entrada que permanece depois da carga.** No trace separado (`startup.startup.json`), o primeiro intervalo entre ticks após o tick de carga levou **149,02 ms**, dos quais **146,65 ms** foram CPU da principal: **105,52 ms** em `DX_Tick` e **39,25 ms** em `DX_Render`. O intervalo seguinte levou 41,87 ms. O medidor mantém os atrasos posteriores à carga na métrica de reprodução.

**`clipactormultitex` — manter experimental, desligado por padrão.** O shader agrupa texturas de atores também quando há planos de recorte. No Mali, 120 quadros do piso espelhado passaram de **9.979 para 8.392 desenhos**, com os mesmos **818.266 triângulos**, 120 vistas refletidas e RGBA idêntico quadro a quadro. A imagem mudou nas 119 transições, inclusive nas 59 com câmera fixa. Também coincidiram os 120 quadros do robô, os 37.452.148 bytes de simulação e 19 quadros adicionais de intro, treino, ilha e água. Na comparação de mipmaps e recorte por software no host, 216 pares RGBA coincidiram.

Oito intros completas, APK b13 `fbbbf83e…c55f`, `classexports=1`, somente o agrupamento com recorte variando. ABBA **38,60 → 38,94 FPS**, BAAB **39,65 → 40,59**. Agrupando os intervalos: **39,12 → 39,77 FPS**, p95 **50,044 → 50,034 ms** e intervalos longos **8.848/20.911 → 8.726/21.256**. Em 70–75 s: **20,60 → 21,80 FPS** (ABBA 21,0 → 20,6; BAAB 20,2 → 23,0). Em 80–85 s: **21,60 → 22,40 FPS**. Nas quatro passagens ligadas, a pior janela de 5 s foi sempre 70–75 s e nenhum trecho completo de 5 s manteve todos os intervalos em um refresh. Nos 21 cortes, a menor cadência média foi ao redor de **69,75 s: 24,25 → 24,75 FPS**. Artefatos: `intro-clip-actors-20261206-042755/{checks.txt,scene-motion.jpg,by-scene.csv,cut-summary.csv,cadence-checks.csv}`.

**`parallelscrub` — ganho repetido também nas cenas lentas; manter experimental.** Em uma limpeza de mundo congelado com 1.675 atores, o tempo mediano passou de **3,43–3,45 ms para 2,33–2,41 ms**. No teste funcional, referências nulas, vivas e destruídas foram verificadas em 140 objetos adicionais (com entradas duplicadas e callbacks). A execução ligada passou por quatro limpezas paralelas. Os 120 ticks, os 120 quadros em movimento e os 19 quadros adicionais coincidiram com o controle.

Oito intros pelo menu no APK b13 `c8480a03…7785`, `classexports=1`, `singlescrub=1`, `quadscrub=1`, com o agrupamento de reflexos **desligado nos dois modos**. ABBA **39,21 → 41,24 FPS**, BAAB **38,79 → 40,59**. Na intro inteira: **39,00 → 40,92 FPS**; p95 **50,048 → 50,009 ms**; intervalos longos **8.852/20.845 → 8.541/21.873**. Em 70–75 s: **20,50 → 23,00 FPS**; em 80–85 s: **21,20 → 23,80**. Pior corte no agregado dos dois modos: cerca de **69,75 s**, de **24,50 para 27,88 FPS** em ±1 s; a maior espera que cruzou essa janela passou de **100,03 para 66,87 ms**. Nenhuma das quatro intros com a limpeza paralela manteve todos os quadros em um refresh sequer por uma janela completa de 5 s. As marcas de corte foram transferidas da passagem visual; em sete grandes deslocamentos do jogador por reprodução a diferença mediana absoluta dos pontos médios amostrados foi de 0,28 s (máximo 0,89 s). Não somar os ganhos dos dois APKs. Ver `intro-parallel-cleanup-20261206-044205/{isolated-cost.txt,checks.txt,combined.txt,by-scene.csv,cut-summary.csv,cadence-checks.csv}`.

**`clipactormultitex` com `parallelscrub=1` — manter o agrupamento desligado no RK3566.** No mesmo APK `c8480a03…7785`, alternando somente o agrupamento, a cadência da intro caiu nas duas ordens: ABBA **41,05 → 39,69 FPS** e BAAB **39,63 → 39,36 FPS**. No conjunto: **40,34 → 39,53 FPS**, p95 **50,022 → 50,035 ms**, intervalos longos **8.673/21.561 → 8.890/21.127**. As oito reproduções partiram de Play Intro e voltaram ao menu sem perda de histórico do SurfaceFlinger.

A pior janela foi 70–75 s nas oito passagens: **21,35 → 22,05 FPS** no agregado; em 80–85 s, **22,55 → 22,80**. Das 27 janelas (a última parcial), 13 melhoraram e 14 pioraram. Ao redor de 12 dos 21 cortes a cadência caiu, com a maior queda perto de 119,26 s: **36,63 → 31,00 FPS**. Nenhuma passagem sustentou um quadro por refresh durante uma janela completa de 5 s.

Com a limpeza paralela ligada nas duas variantes, os 259 quadros RGBA comparados no Mali e os estados amostrados durante 240 ticks coincidiram. Na sequência espelhada houve três limpezas paralelas e 120 reconstruções de malha; as chamadas de desenho caíram de **9.979 para 8.392** sem alterar os **818.266 triângulos**. Evidência: `intro-parallel-clip-20261206-054719/{checks.txt,validation.jpg,aggregate.json,paired-cadence.csv,validated.txt,device-final.json}`.

**Perfil separado dos gargalos restantes.** No trecho perto de 81 s do APK `656b28eb…4873`, o profiler da VM reportou `ScriptedPawn.GetProjectileList` **0,935 ms/quadro**, `BloodDrop.Tick` **0,612** e `DeusExDecal.Timer` **0,537** de tempo próprio. No perfil Simpleperf da referência, 167/13.957 amostras próprias caíram na varredura do iterador `RadiusActors`. O trace do render nesse trecho atribui **4,16 ms de CPU da principal aos atores dentro do reflexo** e **2,42 ms ao BSP dentro do reflexo**, incluindo **1,58 ms** de submissão opaca. Os perfis são de passagens distintas das séries A/B. Ver `intro-clip-actors-20261206-042755/{scene-profile.log,radius-stacks.txt}` e `intro-destroy-prefetch-20261206-034145/budget-0-s81.mirror.json`.

**CPU entre 70–85 s com `parallelscrub=1` e `clipactormultitex=0`.** Uma passagem diagnóstica de *Play Intro* no APK `c8480a03…7785`, 640×480, VSync ligado e HUD de desempenho desligado. O zero é a primeira apresentação do SurfaceFlinger após a carga de 1.918 ms. O trace Perfetto cobriu 67,26–89,77 s. Cada intervalo entre dois `DX_Tick` foi atribuído à janela onde terminou. A tabela mostra **ms de execução na CPU da SDLThread por quadro do motor**, excluindo espera e tempo de outras threads.

| Reprodução | Quadros | CPU total | Tick | Render | dos quais reflexos | Swap |
|---|---:|---:|---:|---:|---:|---:|
| 70–75 s | 104 | 37,67 | 18,14 | 17,61 | 8,99 | 1,58 |
| 75–80 s | 173 | 22,95 | 15,80 | 5,47 | 0,99 | 1,38 |
| 80–85 s | 114 | 37,32 | 17,39 | 17,95 | 10,06 | 1,64 |
| 70–85 s | 391 | 31,05 | 16,88 | 12,34 | 5,76 | 1,51 |

`DX_Tick` foi a fase mais cara em **263/391** quadros e passou sozinha de 16,67 ms em **188** (p95 **25,37 ms**). `DX_Render` passou desse limite em **172**. Em 80–85 s, o render ultrapassou o orçamento em **104/114** quadros; em **58** deles o tick também ultrapassou. Os **10,06 ms** de reflexo incluem **4,45 ms** em atores e **2,61 ms** em BSP. Já em 70–75 s o BSP refletido custou **4,39 ms**, dos quais **3,22 ms** em submissão opaca. O total de CPU excedeu o orçamento em **371/391** quadros, com excesso médio de **14,39 ms** sobre os 16,67 ms. Os escopos deste APK não separam as funções internas de `DX_Tick`.

O jogo voltou naturalmente a `dxonly` no mesmo processo. Não houve perda reportada no trace; as médias das três fases e dos reflexos foram conferidas por duas consultas independentes aos dados do escalonador. Esta passagem mede custos de CPU; a medição de apresentação sem profiler continua sendo a série anterior. Evidência: `intro-cpu-70-85-20261206-061637/{critical.perfetto-trace,phases.json,frames.csv,settings.json,verified.txt}`.

**Pilhas da SDLThread durante `DX_Tick`, 70–85 s.** Uma nova passagem diagnóstica por *Play Intro* no mesmo APK e com as mesmas opções (`parallelscrub=1`, `clipactormultitex=0`). O Simpleperf amostrou a CPU em modo usuário da SDLThread a cada 1,25 ms, e o Perfetto gravou os escopos `DX_Tick` e o escalonamento **da mesma passagem**. Das 9.360 amostras da thread nos 15 s, **5.190** caíram dentro de `DX_Tick`, em 377 ticks que intersectaram a janela. Todas as 5.190 coincidiram com o TID em execução no núcleo indicado; o cruzamento independente em SQL deu a mesma contagem. O Simpleperf reportou zero amostras perdidas. Os símbolos locais correspondem ao `libmain.so` do APK (build ID `856face509ad6c8a51e47b4c9f00f72a4a00a8c3`).

| Função (amostras próprias na principal) | 70–75 s | 75–80 s | 80–85 s | Amostras, 70–85 s | ms/tick estimados |
|---|---:|---:|---:|---:|---:|
| `World::cleanupDestroyed`, incluindo suas lambdas | 18,68% | 20,23% | 19,71% | 1.020 (19,65%) | 3,38 |
| `World::destroy` | 16,44% | 17,98% | 24,19% | 1.013 (19,52%) | 3,36 |
| `Frame::step` | 13,69% | 14,63% | 12,40% | 710 (13,68%) | 2,35 |
| `World::moveActor` | 8,62% | 8,44% | 8,10% | 435 (8,38%) | 1,44 |
| `RadiusActors`, incluindo seu iterador | 6,30% | 5,32% | 4,24% | 272 (5,24%) | 0,90 |

**Alvo mais localizado: a varredura de atores em `World::destroy`.** Das 1.013 amostras próprias, 990 apontam para três linhas em `src/engine/world.cc`: filtro de ator vivo (292 na 1013), teste de `Owner` (321 na 1016) e comparação de `Touching` (377 na 1020). A função foi chamada por `nativeDestroy` em 547 dessas pilhas e diretamente por `World::tickActor` nas outras 466. Na limpeza paralela, 580 amostras próprias ficaram na função que percorre o lote da principal e 325 na lambda que seleciona os objetos e prepara os lotes. Os dois caminhos de destruição e limpeza somaram **39,17%** das amostras próprias; isso identifica custo observado, não ganho realizável. Incluindo chamadas filhas, `Frame::step` apareceu em 28,13% das pilhas do tick; essa fração se sobrepõe às demais e não entra na soma.

O custo amostrado do tick foi de **6.487,5 ms** nos 15 s, ante **6.568,3 ms** medidos pelo escalonador. O worker está fora do perfil. Evidência: `intro-tick-stacks-20261206-062215/{critical.perfetto-trace,tick.perf,report.json,self-groups.csv,functions.csv,sites.csv,tick-stacks.folded}`.

**`paralleldestroy` — varredura de `Owner`/`Touching`; manter experimental e desligada por padrão.** Durante o tick, a partir de 512 slots, a principal e o worker procuram em metades distintas a primeira relação com o ator destruído. A busca é somente leitura. Depois da junção, a principal retoma a varredura original no menor índice encontrado: callbacks ainda podem mudar a relação seguinte, realocar ou encurtar a lista. Não se guarda um índice de relações entre ticks.

Oito reproduções completas via *Play Intro*, 640×480/VSync, sem profiler, mesmo APK PGO b13 `d9967af5…0082`; `parallelscrub=1`, `clipactormultitex=0`, somente `paralleldestroy` variando. Valores em FPS apresentados, desligada → ligada:

| Ordem | Intro inteira | 70–75 s | 80–85 s |
|---|---:|---:|---:|
| ABBA | 40,74 → 40,66 | 23,20 → 21,90 | 23,60 → 22,60 |
| BAAB | 40,07 → 42,93 | 21,70 → 24,00 | 22,00 → 24,80 |
| Conjunto | 40,41 → 41,79 | 22,45 → 22,95 | 22,80 → 23,70 |

O ganho agregado não se repetiu nas duas ordens. A passagem ligada mais rápida deu **46,01 FPS**; as outras três, **39,42–41,89**. P95 global **50,018 → 49,998 ms**; intervalos longos **8.651/21.598 → 8.170/22.339**. Das 27 janelas agregadas (última parcial), 23 melhoraram, uma empatou e três pioraram. Dos 21 cortes (±1 s), 18 melhoraram, um empatou e dois pioraram. O corte mais lento permaneceu em **69,75 s: 25,88 → 27,63 FPS**. A pior janela foi 70–75 s nas oito passagens. Nenhuma manteve um quadro por refresh por 5 s completos. Todas voltaram ao menu; os 43.937 intervalos foram conferidos sem perda de histórico.

No Mali, as duas variantes coincidiram com as referências em **259 quadros RGBA e 240 ticks cada**. Nos 120 quadros do piso espelhado houve 120 reflexos, 818.266 triângulos, reconstrução de malha em todos os quadros e movimento nas 119 transições. Seis casos por variante verificaram ordem, duplicatas em `Touching`, precedência de `Owner`, mutações durante `LostChild`, crescimento além do limite original, encolhimento e fallback. No mapa congelado de 1.678 slots, as medianas dos blocos de `World::destroy` (µs por chamada) foram **553 → 344** sem relação, **558 → 355** com `Touching` no fim e **578 → 605** com `Owner` a um quarto da lista. Esse último caso expõe o custo de voltar à varredura serial cedo. O RK ficou no menu com `paralleldestroy=0`. Evidência: `intro-destroy-pair-20261206-062846/{checks.txt,scene-motion.jpg,isolated-cost.txt,aggregate.json,paired-cadence.csv,validated.txt,device-final.json}`.

**BSP opaco refletido, 70–75 s — o custo se divide entre duas chamadas de desenho.** Reanálise do par Simpleperf/Perfetto já capturado no APK `c8480a03…7785`, anterior a `paralleldestroy`. Das 3.009 amostras da SDLThread nessa janela, 288 ficaram em `DX_BSPOpaqueSubmit` dentro de `DX_BSP` e `DX_MirrorView`. A seleção por hierarquia e tempo foi conferida por uma consulta SQL independente; nas 288 amostras o escalonador confirmou o TID em execução no núcleo indicado.

| Submissão no espelho | Amostras | Via `glDrawRangeElements` | Via `glDrawArrays` | CPU medida por vista refletida |
|---|---:|---:|---:|---:|
| Cenário (`DX_MirrorScene`) | 275 | 99 | 94 | 3,19 ms |
| Céu (`DX_MirrorSky`) | 13 | 3 | 7 | 0,15 ms |
| Total (107 vistas) | 288 | 102 | 101 | 3,34 ms |

`GLRenderDevice::drawStaticIndexed` → `glDrawRangeElements` e `GLRenderDevice::drawStaticRanges` → `glDrawArrays` somaram **203/288 amostras (70,49%)**, cerca de **2,37 ms de CPU por vista**. A diferença de uma amostra não distingue um vencedor. As duas instruções de chamada foram confirmadas no ELF do APK (`src/render/gl_shader.cc:1753` e `:1608`). `SceneRenderer::drawBatch` apareceu em 284 pilhas, mas só 15 amostras eram próprias. Em **226/288** a CPU executava `libGLES_mali.so`; 224 não tinham nome de função. Essa contagem se sobrepõe à das chamadas OpenGL. O intervalo de código sem símbolo mais amostrado do driver (`0x19ebcb4`–`0x19ec9d0`, build ID `6f20bbd021de17dc`) foi alcançado pelas duas chamadas: 18 amostras pela indexada e 9 pela de arrays.

O escalonador mediu **357,20 ms de CPU** nas 214 execuções do escopo `DX_BSPOpaqueSubmit` (cenário e céu de cada vista), ante **360,00 ms** estimados pela amostragem. O alvo comum é reduzir submissões de lotes compatíveis nas duas rotas; os tempos medem execução da CPU na principal, não tempo de GPU nem ganho de FPS. Evidência: `intro-tick-stacks-20261206-062215/mirror-bsp-70-75/{summary.json,draw-sites.csv,functions.csv,samples.csv,callsite-check.txt,driver-ranges.csv}`.

**Agrupamento de lotes opacos consecutivos no reflexo (`mirrorbspbatch`, experimental, desligado).** No mesmo APK PGO b13 (`58274547…d701`), com `parallelscrub=1`, `clipactormultitex=0` e `paralleldestroy=0`, agrupar os lotes com estado compatível reduziu os desenhos, mas a intro apresentou menos quadros nas duas ordens de teste. A ordem dos triângulos foi preservada; a opção não muda a resolução nem o número de triângulos.

| SurfaceFlinger, 640×480, VSync ligado | Desligado | Ligado |
|---|---:|---:|
| Intro inteira · ABBA | 40,47 FPS | 40,35 FPS |
| Intro inteira · BAAB | 40,32 FPS | 38,89 FPS |
| Intro inteira · agregado | 40,40 FPS | 39,62 FPS |
| p95 entre apresentações · agregado | 50,016 ms | 50,037 ms |
| 70–75 s · pior janela agregada | 22,70 FPS | 21,55 FPS |
| 80–85 s | 23,05 FPS | 22,00 FPS |
| Pior corte agregado · ±1 s de 69,75 s | 25,88 FPS | 25,75 FPS |

- **Correção no RK antes da série:** 259 quadros RGBA por variante e 240 ticks por variante idênticos à referência histórica. Nos 120 quadros com reflexo: 9.979 → 9.859 desenhos, 818.266 triângulos em ambos; todas as 119 transições mudaram pixels. No `00_Training`, 134 → 131 desenhos, mantendo 7.067 triângulos.
- **Ativação durante Play Intro:** o log periódico (um quadro a cada 120) registrou 313 junções nos 176 quadros amostrados com a opção ligada. Entre 70–75 s, foram 25 junções em quatro quadros, que ainda exigiram 1.043 chamadas de desenho no total. Essas contagens amostrais não são extrapoladas para a intro toda.
- **Cadência:** oito retornos naturais ao menu, 42.776 intervalos BLAST, 216 janelas (incluídas as finais parciais) e 168 janelas de corte, sem perda de histórico. No agregado, 19/27 janelas e 14/21 cortes pioraram. Nenhuma passagem manteve uma apresentação por refresh por cinco segundos completos. O RK foi devolvido ao menu com `mirrorbspbatch=0`.
- **Evidência:** `intro-mirror-bsp-20261206-070808/{checks.txt,scene-motion.jpg,aggregate.json,paired-cadence.csv,validated.txt,sampled-merges.csv,device-final.json}` em `%LOCALAPPDATA%/Temp/opencode`.

**`World::cleanupDestroyed` na pior janela (70–75 s).** Na captura existente do APK `c8480a03…7785`, com `parallelscrub=1`, o trecho mais caro da limpeza na SDLThread foi percorrer as propriedades de referência dos objetos já selecionados. O callback da principal (`scan(1)`) teve 155 amostras. Duas classificações, por instrução AArch64 e por linha de código DWARF do binário, separam seus laços em `src/engine/world.cc`:

| Dentro de `scan(1)` | Amostras | CPU estimada por tick da janela |
|---|---:|---:|
| Referências individuais (`layout.singles`, linhas 161–164) | 80 | 0,93 ms |
| Quatro referências contíguas (`layout.quads`, linhas 148–159) | 74 | 0,86 ms |
| Avanço para o próximo objeto | 1 | 0,01 ms |

As individuais ficaram pouco à frente, mas a liderança alternou: **15/19, 20/20, 20/13, 12/13 e 13/9** (individuais/grupos, por segundo). O endereço mais amostrado das individuais testa se o ponteiro lido é nulo (68 amostras em `0x3bd80c`); nos grupos, é o segundo carregamento de dois ponteiros (50 em `0x3bd798`). O perfil localiza o código executado, mas não mede a frequência de nulos nem o custo de cada instrução isolada.

Na preparação dos lotes, o percurso da tabela de objetos a partir de `runtimeStart` recebeu **54 amostras (0,63 ms/tick)** e o percurso de `actors`, **43 (0,50 ms/tick)**. A distinção foi confirmada pelos dois endereços de chamada de `scrub(object)` no binário. Na tabela de objetos, 53 das 54 amostras ficaram na lambda e uma no laço externo; em `actors`, foram 19 na lambda e 24 no laço externo. Só o teste de `object->destroyed` recebeu 38 das 53 amostras da lambda vindas da tabela de objetos.

Foram 1.381 amostras em `DX_Tick` em 107 ticks; 261 pilhas passaram por `cleanupDestroyed` (258 amostras próprias incluindo lambdas). Os laços de referências juntos representaram **154/261**, cerca de **1,80 ms de CPU por tick**. A captura contém apenas a SDLThread; objetos das duas listas de origem já estão misturados no lote ao percorrer os campos. O APK perfilado antecede `mirrorbspbatch`, que permanece desligado no RK. Esta reanálise não altera a última medição de apresentação: **22,70 FPS no controle em 70–75 s**. Dados: `intro-tick-stacks-20261206-062215/cleanup-70-75/{groups.csv,sites.csv,by-second.csv,samples.csv,disassembly.txt}`.

**Pares e trios de referências em `scrubPackedReferences` (`shortscrub`, experimental, desligado).** Em uma passagem diagnóstica por *Play Intro*, as filas reais da limpeza paralela foram contadas por classe e pelo instante de início da varredura (`CLOCK_MONOTONIC`, relativo à primeira apresentação do SurfaceFlinger após a carga). Em 70–75 s houve 65 limpezas, 119.006 visitas a objetos e 278 classes. Excluídos os grupos de quatro já tratados, **595.013 de 1.501.976 campos visitados (39,62%)** formavam grupos curtos: **245.770 pares** e **34.491 trios**; **906.963 campos** permaneciam isolados. São visitas a campos, não contagens de objetos distintos nem de ponteiros não nulos. A partição foi conferida pelos offsets de `layout.singles` e, independentemente, pelos offsets completos de cada classe.

No APK de comparação PGO b13 (`e6e99971…e3fa`), sem a instrumentação da contagem, `shortscrub=1` lê cada grupo contíguo e pula o teste de `destroyed` se todos os ponteiros forem nulos. Foram preservados os grupos de quatro. As duas variantes coincidiram com a referência em **259 quadros RGBA e 240 ticks cada**, com movimento nas 119 transições da cena espelhada. O teste de referências verificou os bytes de 67 objetos com 27 combinações de nulo/vivo/destruído, nos caminhos paralelo e serial, no fallback e ao alternar a opção com os layouts já construídos: **9.045 comparações por execução**. No mapa congelado de 1.675 atores, a mediana das medianas dos blocos de limpeza ficou **2,274 → 2,370 ms**.

| FPS apresentados, `shortscrub` desligado → ligado | Intro inteira | 70–75 s | 80–85 s |
|---|---:|---:|---:|
| ABBA | 40,89 → 43,59 | 22,60 → 24,70 | 22,60 → 25,90 |
| BAAB | 42,82 → 40,49 | 22,90 → 21,90 | 23,60 → 22,30 |
| Agregado | 41,85 → 42,04 | 22,75 → 23,30 | 23,10 → 24,10 |

O ganho não se repetiu nas duas ordens, nem na intro inteira nem nas duas janelas críticas. O p95 global foi **49,991 → 49,984 ms**; na pior janela agregada, 70–75 s, foi **66,637 → 66,681 ms**. No pior corte (±1 s de 69,75 s), a cadência foi **26,13 → 26,88 FPS**. As oito passagens voltaram naturalmente ao menu: 44.841 intervalos BLAST sem perda, 216 janelas disjuntas (incluídas as finais parciais) e 168 observações dos cortes. Nenhuma janela completa de cinco segundos sustentou um quadro por refresh. O RK ficou no menu com `parallelscrub=1`, `mirrorbspbatch=0` e `shortscrub=0`. Evidências: `intro-short-scrub-20261206-074449/{coverage.json,classes-70-75.csv,cleanups-70-75.csv,checks.txt,isolated-cost.txt,aggregate.json,paired-cadence.csv,validated.txt,device-final.json}`.

**Entradas nulas ou destruídas na preparação de `cleanupDestroyed`, 70–75 s.** Em uma passagem diagnóstica via *Play Intro* no RK3566, com `parallelscrub=1`, `shortscrub=0` e `mirrorbspbatch=0`, os contadores registraram os motivos de descarte nos dois percursos antes de distribuir o trabalho. Em **99 limpezas**, a tabela de runtime concentrou **196.303 visitas a objetos já destruídos**. A lista de atores teve apenas **409 visitas a slots nulos**. Os números são visitas acumuladas, não objetos distintos.

| Origem | Slots percorridos | Já pulados por `singlescrub` | Chegaram ao filtro | Nulos | Destruídos | Enviados para limpeza |
|---|---:|---:|---:|---:|---:|---:|
| `World::actors` | 179.767 | 85.110 | 94.657 | 409 | 0 | 94.248 |
| `objects::all()` a partir de `runtimeStart` | 308.333 | 0 | 308.333 | 0 | 196.303 | 112.030 |
| Total | 488.100 | 85.110 | 402.990 | 409 | 196.303 | 206.278 |

Nenhuma entrada foi descartada por falta de `data` ou `cls`. Após a deduplicação, **48,81%** das visitas terminaram no teste de nulo/destruído (40,30% dos slots antes da deduplicação). Só na tabela de runtime, uma lista de objetos vivos teria evitado **63,67%** das visitas: de 3.114,5 para 1.131,6 por limpeza, em média. Dos **2.210 handles destruídos distintos**, 1.756 já estavam destruídos na primeira limpeza e reapareceram em todas as 99, somando **173.844 visitas**. A lista precisaria abranger também objetos fora de `World::actors`: mesmo que todas as 85.110 entradas deduplicadas fossem aceitas na segunda passagem, elas não cobririam pelo menos 26.920 das visitas válidas de runtime.

A janela foi delimitada pelo início da preparação em `CLOCK_MONOTONIC`, relativo à primeira apresentação BLAST após a carga; nenhuma preparação cruzou as bordas. As filas da principal e do worker somaram exatamente os objetos aceitos em cada limpeza. Esta medição quantifica iterações evitáveis; o custo de manter uma lista de vivos e o efeito em FPS não foram medidos. A intro retornou naturalmente ao menu e o RK ficou no APK de controle `e6e99971…e3fa`, com as duas opções desligadas. Evidência: `intro-cleanup-skips-20261206-082115/{cleanups-70-75.csv,by-second.csv,summary.json,verified.txt,device-final.json}` em `%LOCALAPPDATA%/Temp/opencode`.

**`liveruntimescrub` — lista por mapa dos objetos de runtime ainda vivos.** Em cada limpeza, o candidato percorre os sobreviventes da anterior na ordem original, descarta os que morreram e acrescenta as entradas registradas desde então. O percurso dos atores colocados continua o mesmo. Reaplicado aos handles do censo de 70–75 s, o algoritmo visitaria **112.488 em vez de 308.333 entradas**: conserva as 112.030 visitas válidas na mesma ordem e ainda precisa ler 458 entradas destruídas pela primeira vez. São **63,52% de visitas de runtime evitadas** nessa passagem.

No RK3566, o controle e o candidato passaram por **9.045 comparações de objetos inteiros por variante** e pelos testes de criação e destruição, escrita direta em propriedades, objetos fora da lista de atores, inicialização tardia de `data`/`cls` e troca de mapa no mesmo `World`. Cada variante reproduziu os **259 quadros RGBA e 240 ticks** de referência, inclusive movimento nas 119 transições da cena espelhada. No mapa congelado com 790 objetos vivos de runtime, a mediana das medianas por bloco foi **2,274 → 2,279 ms**; acrescentando 1.983 objetos já destruídos, foi **2,614 → 2,251 ms**. Valores de limpeza isolada, não de tempo por quadro.

Oito intros por *Play Intro* no mesmo APK b13 `051fdbe2…6532`, 640×480, VSync ligado, `parallelscrub=1`, `shortscrub=0` e `mirrorbspbatch=0`. FPS apresentados pelo SurfaceFlinger, `liveruntimescrub` desligado → ligado:

| Ordem | Intro inteira | 70–75 s | 80–85 s |
|---|---:|---:|---:|
| ABBA | 39,38 → 43,36 | 20,40 → 23,80 | 20,90 → 24,70 |
| BAAB | 42,02 → 40,58 | 22,90 → 22,70 | 24,30 → 23,50 |
| Agregado | 40,70 → 41,97 | 21,65 → 23,25 | 22,60 → 24,10 |

**Manter `liveruntimescrub=0` no RK3566:** o ganho da limpeza isolada não se traduziu em melhora nas duas ordens, inclusive nos trechos críticos. P95 global **50,017 → 49,982 ms**. No corte mais lento (±1 s de 69,75 s), **25,38 → 26,75 FPS**. As oito passagens voltaram ao menu sem perda de histórico: 44.187 intervalos BLAST, 216 janelas disjuntas e 168 observações de cortes. Nenhuma intro inteira sustentou um quadro por refresh. Procurando trechos contínuos **sem exigir alinhamento às janelas de 5 s**, uma passagem ligada (`B2-1`) manteve essa cadência de **42,846 a 49,001 s**: 369 intervalos em 6,154 s (59,96 FPS). O máximo no controle foi 3,086 s. Evidência: `intro-live-runtime-20261206-082859/{checks.txt,replay.txt,isolated-cost.txt,paired-cadence.csv,by-scene.csv,one-refresh.csv,device-final.json}` em `%LOCALAPPDATA%/Temp/opencode`.

**`World::destroy`, 70–75 s: custo da busca de relações e dos callbacks.** Reanálise da captura existente `c8480a03…7785`, anterior aos experimentos `paralleldestroy` e `liveruntimescrub`. Das 1.381 amostras de CPU da SDLThread em `DX_Tick`, **232** tinham `World::destroy` na pilha (227 próprias, 5 em chamadas filhas). Cada amostra representa 1,25 ms de CPU; as médias abaixo usam **todos os 107 ticks** que intersectaram a janela, não o número de destruições.

| Trabalho dentro de `World::destroy` (grupos disjuntos) | Amostras | CPU estimada, ms/tick |
|---|---:|---:|
| Avançar na lista e verificar seus limites | 4 | 0,047 |
| Filtrar slot nulo, o próprio ator ou ator destruído | 71 | 0,829 |
| Ler e testar `Owner` | 77 | 0,900 |
| Ler e testar `Touching[0..3]` | 74 | 0,864 |
| Tratar relação via `setOwner`, `endTouch` ou `LostChild` final | 0 | — |
| Preparar nomes dos eventos `EndState`, `Detach` e `BaseChange` | 3 | 0,035 |
| Executar o evento `Destroyed` na VM | 1 | 0,012 |
| Localizar o slot final e notificar o áudio (uma amostra cada) | 2 | 0,023 |

A busca concentrou **226/232 amostras (97,41%)**, ou **2,64 ms/tick**, distribuídas por 86 ticks. Destas, 139 vieram de `World::tickActor` e 87 de `nativeDestroy`. O tempo observado de preparação e execução de eventos foi **0,047 ms/tick**. Não houve amostra nos callbacks de relação; isso não demonstra que nunca foram chamados. Os endereços da busca foram conferidos pelas instruções AArch64 e pelas linhas DWARF; as pilhas filhas foram atribuídas à instrução de chamada em `destroy`, sem contar scripts que chamaram `destroy` como se fossem callbacks dele.

**Prioridade:** reduzir o número de slots que precisam passar pelos testes de relação, preservando a precedência de `Owner` e a releitura após callbacks que podem alterar os slots seguintes. Os custos de `Owner` e `Touching` são próximos; o filtro de atores também pesa. O perfil não conta quantas comparações dão positivo nem mede ganho de FPS.

Nos **106 quadros completos** delimitados por dois inícios de `DX_Tick` dentro da mesma janela, o escalonador mediu **36,91 ms de CPU da SDLThread por quadro**. Descontando os **2,63 ms/quadro** atribuídos à varredura nesses mesmos quadros, os demais trabalhos ainda somam **34,28 ms/quadro** — mais que o dobro do orçamento de 16,67 ms. `liveruntimescrub=0` confirmado no processo atual do RK; não foi repetida a série de apresentação. Evidência: `intro-tick-stacks-20261206-062215/destroy-70-75/{analyze.py,groups.csv,by-second.csv,samples.csv,summary.json,disassembly.txt,budget.py,budget.json}`.

**Censo de relações em `World::destroy` (70–75 s).** Para distinguir uma visita de um vínculo, o APK diagnóstico registrou os handles dos slots realmente percorridos, a máscara de `Owner` e dos quatro `Touching` na entrada de cada slot relacionado e o ramo efetivamente executado. A lista inicial de relações foi registrada separadamente: um callback pode invalidá-la durante a mesma varredura. Nas chamadas de evento, as leituras antes/depois envolveram apenas a chamada à VM, excluindo as atribuições do próprio `setOwner`/`endTouch`. A comparação por handle separa mudança de campo em ator presente nos dois extremos de entrada/saída de ator da lista. Uma escrita desfeita antes do retorno não aparece como mudança líquida.

Na sonda de controle do RK3566, seis casos conhecidos conferiram a precedência de `Owner`, `Touching` duplicado, mutação de atores anteriores e seguintes, realocação, crescimento além do limite original e encolhimento. Em particular, o contador distinguiu um `Touching` futuro adicionado de outro removido no mesmo `LostChild`. As sequências de callbacks, 120 quadros RGBA e 120 ticks coincidiram com a referência.

Uma passagem diagnóstica completa pelo *Play Intro*, com `liveruntimescrub=0` e `paralleldestroy=0`, encontrou **276 varreduras, todas sem relação de entrada**. Foram **505.290 slots**: 939 nulos, 276 do próprio alvo e **504.075 visitas elegíveis a 2.130 atores distintos**. Nenhuma das visitas encontrou `Owner == alvo` ou algum `Touching[i] == alvo`. A lista inicial de relações, as leituras nos slots efetivamente visitados e os ramos executados concordaram. Por segundo, as visitas elegíveis foram 117.223, 117.830, 84.052, 94.223 e 90.747; todas negativas.

Nas 276 destruições houve 712 despachos de evento: 234 `EndState`, 276 `Destroyed`, 170 `BaseChange`, 19 `Detach` e 13 `LostChild` **finais**, para o dono do próprio alvo. Ao retornar desses despachos, **nenhuma mudança líquida** de `Owner`/`Touching` foi observada nos atores vivos da lista, nem mudança de slots. Cada varredura foi atribuída pela hora em que começou, relativa à primeira apresentação BLAST após a carga; todas ficaram inteiras em [70,75) s. Uma destruição começou a 69,9986 s, mas sua varredura começou a 70,0023 s. Seus dois despachos estão no total associado às destruições, não cronometram eventos individuais dentro da janela.

**Implicação:** um teste confiável de ausência de vínculos de entrada poderia dispensar as 276 varreduras observadas. A existência de `Owner` no alvo é outra direção do vínculo: os 13 `LostChild` finais continuam necessários. Na ausência de prova atualizada após escritas e callbacks, manter a varredura original. Esta contagem não mede ganho de FPS. Houve retorno natural ao menu; o APK de controle `051fdbe2…6532` e as opções originais foram restaurados. Evidência: `intro-destroy-census-20261206-090511/{by-second.csv,destroys-70-75.csv,events-70-75.csv,summary.json,fixture.txt,verified.txt,builds.json}` em `%LOCALAPPDATA%/Temp/opencode`.

**`provedestroyrelations` — manter ligado na base experimental do RK3566, desligado por padrão.** Depois de `Destroyed`, uma passagem somente de leitura verifica o `Owner` e os quatro `Touching` dos outros atores vivos e localiza a primeira ocorrência do alvo. Se houver vínculo, o laço original começa no primeiro vínculo e relê os slots após cada callback. Sem vínculo, dispensa o laço de callbacks e usa o slot encontrado, salvo se houver `LostChild` final: nesse caso procura o alvo novamente. A prova ainda lê as propriedades a cada destruição. Aplicado ao censo anterior, esse desenho teria dispensado **263 das 276 buscas finais de slot (437.800 comparações de ponteiros)**, mas preservado a leitura de relações nos **504.075** atores visitados.

No mesmo APK PGO b13 `f28048ee…617c`, 640×480, VSync ligado, `parallelscrub=1` e `paralleldestroy=0`, `liveruntimescrub=0`, `shortscrub=0`, `mirrorbspbatch=0`. Oito intros completas pelo menu, alternando apenas `provedestroyrelations`; FPS apresentados, desligado → ligado:

| Ordem | Intro inteira | 70–75 s | 80–85 s |
|---|---:|---:|---:|
| ABBA | 40,29 → 41,31 | 22,30 → 22,30 | 23,30 → 24,00 |
| BAAB | 39,85 → 40,83 | 21,60 → 22,30 | 22,60 → 23,40 |
| Agregado | 40,07 → 41,07 | 21,95 → 22,30 | 22,95 → 23,70 |

O ganho da intro inteira apareceu nas duas ordens. A pior janela continuou em 70–75 s nas oito passagens. O p95 global foi **50,026 → 50,005 ms**; 22/27 janelas e 15/21 cortes melhoraram em FPS no agregado. A janela de 60–65 s caiu de **37,85 → 36,15 FPS**. Nenhuma intro sustentou 60 FPS: a maior sequência contínua com um quadro por atualização da tela foi **3,986 → 5,187 s**. Todas voltaram naturalmente ao menu, com **43.373 intervalos BLAST**, 216 janelas e 168 observações de cortes sem perda de histórico.

A validação precedeu a série: por variante, **259 quadros RGBA e 240 ticks** coincidiram com a referência, incluindo movimento nas 119 transições da cena espelhada. Seis sequências verificaram a ordem e a mutação em callbacks; outros 37 casos cobriram as 32 combinações dos cinco campos escritos diretamente, criação/remoção de vínculo dentro de `Destroyed`, mudança do slot em `LostChild` final e alvo duplicado/ausente da lista. No mapa congelado de 1.678 slots, o caso sem relação foi de **504,37 → 499,99 µs** por destruição (mediana das medianas dos blocos). Evidência: `intro-prove-destroy-20261206-091848/{checks.txt,scene-motion.jpg,isolated-cost.txt,replayed-proof.json,by-scene.csv,paired-cadence.csv,one-refresh.csv,device-final.json}` em `%LOCALAPPDATA%/Temp/opencode`.

**Atores nos reflexos, 80–85 s — onde a principal gasta CPU.** Reanálise da captura Perfetto + Simpleperf do APK `c8480a03…7785` (anterior a `provedestroyrelations`). Nos 103 quadros delimitados por dois inícios de `DX_Tick` na janela (80,054–84,975 s), a SDLThread consumiu **41,09 ms de CPU/quadro**: **19,71 ms de tick** e **19,26 ms de render**. Dentro do render foram **10,80 ms de reflexos**, dos quais **4,91 ms** em `DX_Actors` da cena e do céu refletidos. O passe translúcido que também desenha BSP consumiu outros 0,44 ms e ficou fora da contagem de atores; o trabalho em outras threads também ficou fora.

| Trabalho em `DX_Actors` no reflexo | Amostras exclusivas | CPU estimada (ms/quadro) |
|---|---:|---:|
| Preparar malhas: pose, LOD, normais, grupos e vértices | 122 | 1,48 |
| Executar as chamadas de desenho (`drawRange`) | 103 | 1,25 |
| Selecionar e aplicar a iluminação dos atores | 82 | 1,00 |
| Agrupar e enviar vértices ao VBO | 58 | 0,70 |
| Preparar chamadas e configurar texturas/estado de desenho | 22 | 0,27 |
| Percorrer atores, preparar brushes/decals e demais trabalhos | 20 | 0,24 |

As 407 amostras a 1,25 ms dão **4,94 ms/quadro**; a interseção independente dos escopos com o escalonamento da principal dá **4,91 ms/quadro**. A preparação de malhas é a maior categoria individual: 0,59 ms em pose/LOD/transformações/normais, 0,73 ms em emissão e 0,16 ms em preparação de materiais/cache. O maior ponto de chamada isolado é `glDrawArrays`: **102 amostras, 1,24 ms/quadro** (75 na fila de malhas e 27 na de brushes; 96 no driver Mali e 6 na libc, sob essa chamada). Outros dois pontos identificados são `actorLight` por vértice (**65 amostras, 0,79 ms**) e o `memcpy` dos grupos para o VBO mapeado (**43, 0,52 ms**). São amostras de tempo de CPU; não contam desenhos nem medem a duração da GPU.

**Limite para a meta de 60 FPS:** descontando todo `DX_Actors` refletido, a CPU restante da SDLThread ainda passa de 16,67 ms em **103/103 quadros**: média **36,18 ms**, mínimo **25,61 ms**. Esse desconto descreve o orçamento da captura e não projeta FPS para outro APK. O pareamento de amostras com escopos foi conferido também em SQL; o ELF usado na atribuição (`856face5…a8c3`) corresponde ao perfil e a chamada `glDrawArrays` foi confirmada na instrução AArch64 `0x32bb24`. Evidência: `intro-tick-stacks-20261206-062215/reflected-actors-80-85/{extract.py,attribute.py,groups.csv,detail.csv,draw-sites.csv,frames.csv,budget.json,callsite-check.txt}` em `%LOCALAPPDATA%/Temp/opencode`.

**Simulação em 80–85 s: `World::destroy` e comparação de relações por bloco (`blockdestroyrelations`, manter desligada).** Nos mesmos 103 quadros completos do trace `c8480a03…7785`, das 1.599 amostras na simulação, `World::destroy` teve 385 próprias (**4,67 ms/quadro** dos 19,71 ms de CPU do tick), seguido de `cleanupDestroyed` com suas lambdas (313), `Frame::step` (197) e `moveActor` (130). Das 385, **382** estavam na varredura: 159 em `Touching`, 122 em `Owner`, 100 no filtro do ator e uma no avanço. Outras quatro amostras em chamadas filhas de `destroy` ficam fora do tempo próprio. Esse trace antecede `provedestroyrelations`; a medição no novo APK mantém essa opção ligada nos dois modos.

No candidato, a busca acumula os resultados dos cinco campos em até oito slots e testa se o bloco tem algum vínculo. Em caso positivo, o laço com callbacks relê a partir do início desse bloco. No RK, a validação anterior à série confirmou, por variante, **259 quadros RGBA e 240 ticks idênticos** às referências, seis sequências de callbacks com mutações e 296 casos de escrita/slot cobrindo as oito posições do bloco. No mapa congelado de 1.678 slots, desligada → ligada (µs por destruição, mediana das medianas): **511,07 → 429,99** sem relação, **555,40 → 533,16** com `Owner` a um quarto da lista e **540,16 → 454,56** com `Touching` no fim.

| FPS apresentados pelo *Play Intro*, desligada → ligada | Intro inteira | 70–75 s | 80–85 s |
|---|---:|---:|---:|
| ABBA | 39,78 → 42,09 | 21,00 → 24,50 | 22,00 → 25,70 |
| BAAB | 39,94 → 39,94 | 21,80 → 21,90 | 23,00 → 22,40 |
| Agregado | 39,86 → 41,01 | 21,40 → 23,20 | 22,50 → 24,05 |

Oito retornos naturais no APK PGO b13 `034a845c…1fe7`, **43.229 intervalos do SurfaceFlinger sem perda**, 216 janelas e 168 observações de cortes. Resolução 640×480, VSync ligado; só `blockdestroyrelations` variou. P95 global **50,029 → 50,005 ms**. No agregado, 17/27 janelas melhoraram, uma empatou e nove pioraram; nos 21 cortes foram dez ganhos, um empate e dez perdas. A maior sequência de um quadro por atualização foi **4,987 → 5,821 s**; nenhuma passagem sustentou 60 FPS. O custo local caiu, mas em BAAB a intro empatou e a janela que motivou o teste piorou. RK no menu `dxonly`, `provedestroyrelations=1`, `blockdestroyrelations=0`. Evidência: `intro-slotdata-20261206-095414/{trace.json,trace-sites.csv,checks.txt,isolated-cost.txt,combined.txt,paired-cadence.csv,one-refresh.csv,device-final.json}` em `%LOCALAPPDATA%/Temp/opencode`.

**Novo trace no RK3566, 70–85 s, configuração mantida.** Uma passagem via *Play Intro* no APK `034a845c…1fe7`, com `provedestroyrelations=1`, `blockdestroyrelations=0`, `parallelscrub=1`, demais opções conferidas, 640×480, VSync ligado e `perfhud 0`. O Perfetto mediu a CPU escalonada da thread principal. O Simpleperf amostrou CPU de usuário nas threads do motor a cada 1,25 ms; as pilhas separam a execução principal da limpeza paralela. Custos das funções incluem chamadas filhas. A coluna do worker é trabalho concorrente e não se soma ao tempo do quadro.

| Janela da intro | Quadros completos | CPU da principal | Tick da principal | `destroy` na principal | `cleanupDestroyed` na principal | Limpeza no worker |
|---|---:|---:|---:|---:|---:|---:|
| 70–75 s | 104 | 37,87 | 16,77 | 3,28 | 3,26 | 2,09 |
| 75–80 s | 191 | 20,10 | 12,86 | 1,47 | 2,38 | 1,50 |
| 80–85 s | 111 | 38,04 | 17,11 | 3,99 | 3,52 | 2,13 |
| 70–85 s | 408 | 29,63 | 15,05 | 2,63 | 2,92 | 1,82 |

Valores em **ms de CPU por quadro**. Cada linha usa apenas intervalos inteiros entre dois inícios de `DX_Tick` na própria janela, com um render e um swap. Dois quadros cruzaram as divisões internas de 5 s e entram apenas na linha de 15 s.

Em 70–85 s, **834/859** amostras de `destroy` estavam na prova de relações (2,56 ms/quadro): 268 na obtenção dos slots/dados, 262 no `Owner`, 302 nos quatro `Touching` e duas no controle da passagem. Na limpeza, a principal gastou **1,72 ms** percorrendo referências e **1,12 ms** preparando os lotes de atores e objetos de runtime. O worker gastou **1,79 ms** na mesma varredura de referências. Em 80–85 s, a prova de relações voltou a ser o maior trecho individual dessas rotinas: **3,87 ms** contra **2,06 ms** na varredura de referências da principal. Em 70–75 s as duas funções inteiras praticamente empataram.

Mesmo descontando ambos os custos amostrados da principal, restariam **31,33 ms/quadro em 70–75 s** e **30,53 ms em 80–85 s**, ante **16,67 ms** para 60 FPS. Nesses trechos, só o render da principal já usou **18,99** e **18,80 ms**, respectivamente. Trata-se de uma passagem diagnóstica, não de uma nova série de FPS nem de uma comparação causal com o APK anterior.

**Verificação:** trace de 68,949–91,467 s relativo à primeira apresentação após a carga; 4.852 amostras do tick na principal, pareadas com o escalonador e com uma segunda consulta SQL. Duas atribuições independentes (DWARF e intervalos de símbolos do ELF `6dde3d97…beb6`) concordaram para as 2.407 amostras das duas funções, incluindo as do worker. Zero amostras perdidas e zero perdas de dados no Perfetto. A intro voltou naturalmente a `dxonly` no mesmo processo. Evidência: `intro-maintained-trace-20261206-102530/{critical.perfetto-trace,tick.perf,windows.csv,loops.csv,frames.csv,verified.json,check.py}` em `%LOCALAPPDATA%/Temp/opencode`.

**`sequentialrangeindices` — manter ligado na base experimental do RK3566, desligado por padrão.** No trace da configuração mantida acima, `glDrawArrays` foi a chamada GLES com mais amostras de CPU da principal dentro de `DX_Render`: **424/1.494** em 70–75 s (**5,10 ms/quadro**) e **348/1.592** em 80–85 s (**3,92 ms/quadro**). O ponto de chamada em `GLRenderDevice::drawRange` teve **164 e 207** amostras (**1,97 e 2,33 ms/quadro**), das quais 92 e 117 nos atores da cena espelhada. Em 70–75 s, o ponto em `drawStaticRanges` praticamente empatou com ele (163 amostras). Na atribuição pela função do motor mais próxima da amostra, `drawMeshWith` também se destaca (**2,52 e 2,49 ms/quadro**). Os pontos de chamada foram conferidos na desmontagem do ELF; as amostras indicam custo de CPU e não quantidade de desenhos nem tempo de GPU.

O teste mudou apenas o envio de `UberShader::drawRange`. Um buffer de índices sequenciais é compartilhado pelos três VAOs de streaming. Quando os índices absolutos cabem entre 0 e 65.534, o motor usa `glDrawRangeElements(GL_UNSIGNED_SHORT)`; se o intervalo cruza 65.535 (reservado para reinício de primitiva), mantém `glDrawArrays`. A sequência de vértices, os lotes e os buffers do BSP permanecem os mesmos.

**Validação antes da medição:** no Mali, controle e candidato coincidiram com os **259 quadros RGBA e 240 ticks por variante**. Na cena da intro espelhada houve movimento nas 119 transições e reconstrução de malha nos 120 quadros. Contando também o aquecimento dessa cena, a sonda GLES observou **5.113** desenhos que passaram de arrays a índices sequenciais. Verificou os valores no buffer, os três slots de streaming, deslocamento inicial não nulo, limite de 16 bits e retorno a arrays, além de desligar/religar a opção sem alterar o VAO/EBO de outra geometria.

| FPS apresentados, `sequentialrangeindices` desligado → ligado | Intro inteira | 70–75 s | 80–85 s |
|---|---:|---:|---:|
| ABBA | 39,61 → 42,87 | 22,40 → 24,00 | 21,50 → 24,80 |
| BAAB | 39,38 → 40,54 | 22,10 → 23,10 | 22,20 → 24,00 |
| Agregado | 39,50 → 41,70 | 22,25 → 23,55 | 21,85 → 24,40 |

Oito intros válidas pelo menu no mesmo APK PGO b13 `74c7823e…c463`, 640×480, VSync ligado, `provedestroyrelations=1` e `blockdestroyrelations=0`. Todas voltaram naturalmente e só a opção de índices variou. **43.403 intervalos do SurfaceFlinger**, com os stalls internos incluídos; uma tentativa de A2 perdeu o histórico durante 15,28 s sem leituras e foi arquivada separadamente antes de repetir só essa posição. O FPS agregado subiu nas 27 janelas e em 20 dos 21 cortes; a exceção foi 59,11 s (**30,88 → 30,38 FPS**). O p95 global foi **50,033 → 49,975 ms**. Nenhuma intro atingiu 60 FPS sustentados; maior sequência de um quadro por atualização: **4,486 → 4,603 s**. Evidência: `intro-render-call-20261206-103230/{calls.csv,sites.csv,checks.txt,scene-motion.jpg,combined.txt,paired-cadence.csv,one-refresh.csv,device-final.json}` em `%LOCALAPPDATA%/Temp/opencode`.

**Trace com os índices ligados.** Contando também as chamadas de `UberShader::drawRange` incorporadas pelo compilador em `drawActorTextures` e `GLCanvas::flush`, a CPU amostrada dentro do envio GLES foi de **2,80 → 2,03 ms/quadro em 70–75 s** e **2,77 → 2,14 ms em 80–85 s** (trace da base anterior → trace com índices). Todas as 169 e 176 amostras de envio desse caminho no segundo trace vieram de `glDrawRangeElements`. O render completo da principal mediu **18,99 → 17,79 ms** e **18,80 → 18,21 ms**, ainda acima dos 16,67 ms por quadro. São duas passagens diagnósticas; a medição de FPS continua sendo o A/B sem profiler acima.

Com a opção ligada, `drawMeshWith` foi a função do motor mais próxima do ponto amostrado com maior custo nas duas janelas: **2,38 e 2,45 ms/quadro**. Entre os pontos mais frequentes estão a leitura das posições e da iluminação na montagem dos vértices (`src/render/scene_renderer.cc:4901–4931`). No novo trace, os dois trechos continham 104 e 103 quadros completos; a soma dos intervalos de CPU de render foi conferida por SQL, sem perdas no Perfetto nem no Simpleperf. Evidência: `intro-render-call-20261206-103230/profile-comparison.csv` e `candidate-trace/{verified.json,functions.csv,sites.csv}` dentro da mesma pasta de captura.

**Reuso de vértices em `drawMeshWith` (`meshvertextemplates`) — descartado.** O candidato montava a posição, a cor iluminada e a neblina uma vez por índice da malha em cada reconstrução; copiava esse vértice para os triângulos que o compartilham e calculava as UVs de cada canto. A validade era reiniciada a cada montagem, inclusive na vista refletida. O A/B usou o mesmo APK PGO b13 `a2377af8…cce0` nos dois modos, com `sequentialrangeindices=1`, 640×480, VSync ligado e `perfhud 0`.

| FPS apresentados, controle → candidato | Intro inteira | 70–75 s | 80–85 s |
|---|---:|---:|---:|
| ABBA | 40,05 → 41,98 | 21,30 → 23,10 | 21,90 → 23,60 |
| BAAB | 40,70 → 40,32 | 22,20 → 21,30 | 23,30 → 24,40 |
| Agregado | 40,38 → 41,15 | 21,75 → 22,20 | 22,60 → 24,00 |

As oito passagens válidas voltaram naturalmente ao menu, em oito processos, com **43.578 intervalos do SurfaceFlinger**. Quatro tentativas com interrupção de ADB ou descontinuidade do histórico foram arquivadas fora da série. O ganho da intro inteira e de 70–75 s inverteu na segunda ordem. No agregado, 23 das 27 janelas melhoraram, uma empatou e três pioraram; nos cortes foram 15 melhores, dois empates e quatro piores. O p95 global ficou em **50,024 → 50,010 ms**. Nenhuma passagem sustentou 60 FPS; a maior sequência contínua a um refresh foi de **4,486 → 4,119 s**.

Antes do A/B, os **259 quadros RGBA e 240 ticks por variante** coincidiram com a referência. A comparação direta dos grupos por ator, malha e vista conferiu **3.061.977 registros de 40 bytes**, dos quais **1.445.727** em vistas refletidas. Nas duas sequências animadas houve movimento nas 119 transições e reconstrução nos 120 quadros. O patch foi arquivado fora da árvore. O RK voltou ao menu com o APK anterior `74c7823e…c463` e as 29 opções conferidas. A recompilação após remover o experimento reproduziu o Build ID anterior `6b410042…e9de`. Evidência: `intro-mesh-vertices-20261206-111150/{checks.txt,scene-motion.jpg,combined.txt,paired-cadence.csv,one-refresh.csv,restored.json,candidate.patch}` em `%LOCALAPPDATA%/Temp/opencode`.

**Outra frente no APK mantido:** reanálise do trace existente de `74c7823e…c463`, sem repetir a captura. O tick usou **18,32 e 21,33 ms de CPU da principal** em 70–75 e 80–85 s (104 e 103 quadros). Fora das pilhas de `destroy` e `cleanupDestroyed`, a chamada `tickActor` do laço principal respondeu por **8,38 e 9,58 ms/quadro**, incluindo **2,97 e 3,11 ms em `performPhysics`**. Dentro dessa física, `World::moveActor` obteve o snapshot de atores vivos ou reconstruiu o índice de atores apoiados em **149/247 e 163/256** amostras, respectivamente (**1,79 e 1,98 ms/quadro**). São custos inclusivos de CPU, não um ganho previsto de FPS. Os pontos estão em `src/engine/collision.cc:1227,1240–1260`; os dados por linha estão em `maintained-physics-move.csv` na pasta do experimento.

**`scanmovingbase` — descartado.** Em `World::moveActor`, o candidato buscou apenas os atores apoiados na base em movimento, sem reconstruir o índice global. Até o primeiro passageiro não há callback; antes de movê-lo, o motor copia a cauda da lista original. Cada chamada recursiva tem sua própria cópia e lê o `Base` atual ao alcançar cada ator. Assim, um callback pode mudar apoios ou reordenar a lista sem carregar duas vezes um passageiro já visitado nem incluir um ator recém-criado no movimento em andamento.

| FPS apresentados, índice mantido → busca direta | Intro inteira | 70–75 s | 80–85 s |
|---|---:|---:|---:|
| ABBA | 39,91 → 37,77 | 21,60 → 19,90 | 22,30 → 21,30 |
| BAAB | 40,78 → 37,34 | 21,40 → 18,80 | 23,40 → 20,00 |
| Agregado | 40,34 → 37,55 | 21,50 → 19,35 | 22,85 → 20,65 |

**Equivalência antes do A/B:** nas duas variantes do APK b13 `783632df…b030`, os **259 quadros RGBA e 240 ticks por variante** coincidiram com a referência histórica. Em 120 ticks do robô e 120 do piso espelhado, as reconstruções do índice passaram de **66 + 26 para zero**. As duas animações mudaram nas 119 transições. O teste de apoios conferiu movimento recursivo, escritas diretas em `Base` antes e depois da posição visitada, `SetBase`, spawn por template, destruição, realocação, reordenação e slots duplicados. A sequência de callbacks do candidato coincidiu com a referência serial tanto no movimento original quanto no seguinte, no mesmo tick.

**Custo isolado em `00_Intro`:** para um passageiro, com a versão da lista invalidada artificialmente a cada movimento, a mediana de CPU caiu de **103,66 para 44,69 µs/movimento**. Com o índice válido, subiu de **1,17 para 44,63 µs**. Com a base sem passageiro, mas `StandingCount=1`, foram **101,03 → 43,96 µs** com invalidação e **0,59 → 43,95 µs** com índice válido. São medianas de quatro blocos de 80 movimentos por variante e condição, fora da medição de FPS.

**Apresentação:** oito intros pelo *Play Intro*, retorno natural ao menu, mesma configuração 640×480 com VSync e `sequentialrangeindices=1`. O coletor leu o histórico diretamente no RK para não depender da latência do Wi-Fi; todos os pares de leituras consecutivas tiveram sobreposição. Nos **41.642 intervalos válidos**, o candidato piorou em 23 das 27 janelas e em 18 dos 21 cortes; o p95 agregado passou de **50,021 para 50,061 ms**. Nenhuma intro sustentou 60 FPS; maior sequência a um refresh: **2,168 → 4,153 s**. O stall interno de 450 ms em A3 foi mantido. Evidência: `intro-moving-base-20261206-115925/{combined.txt,validated.txt,one-refresh.csv,checks.txt,isolated.csv,verify.py}` em `%LOCALAPPDATA%/Temp/opencode`.

**Por que manter o índice:** uma passagem diagnóstica separada, com o comportamento do controle, contou **2.129 consultas em 423 ticks entre 70 e 85 s**; todas encontraram uma entrada para a base. Houve **460 reconstruções, 41 reusos validados na mudança de tick e 1.628 reusos dentro do mesmo tick**. Das reconstruções, **441** receberam um novo snapshot e em todas o conteúdo ordenado era diferente; 18 vieram da validação dos campos sem mudança de versão e uma apenas da versão das relações. Em **83** das 441 houve somente spawn desde a construção anterior, sem destruição, compactação nem mudança registrada de base. Isso aponta um caso para atualização incremental, preservando as consultas baratas. Não houve reconstrução atribuível somente à compactação. Essa passagem não integra o A/B de FPS. `cause-summary.csv`, `cause-masks.csv` e `census-1/ticks.csv` registram as contagens.

**Caso de correção em aberto no índice mantido:** no segundo de dois movimentos no mesmo tick, duas escritas diretas transferiram o apoio de uma caixa para outra sem mudar a lista de atores nem `StandingCount`. A referência serial e a busca direta carregaram a nova caixa; o índice atual não a carregou. O resultado foi reproduzido também com a `libmain.so` do APK anterior, sem o código experimental. Não se observou divergência nos ticks ou pixels das cenas de validação; o caso controlado fica como regressão a cobrir em qualquer solução incremental. `same-tick.txt` e `same-tick-maintained.txt` contêm as saídas. O APK mantido `74c7823e…c463` e as 29 opções foram restaurados e conferidos no RK, de volta a `dxonly`. O candidato e a instrumentação estão arquivados em `candidate.patch` e `diagnostic.patch`; a biblioteca recompilada sem esses patches é idêntica byte a byte à mantida.

**Índice incremental após spawn (`appendbasedindex`) — descartado.** O controle e o candidato deste A/B usam a mesma correção para escritas diretas em `Base`: conferem os slots até o primeiro passageiro e, depois de cada callback, consultam os apoios atuais na ordem do snapshot original. A única diferença medida é acrescentar o sufixo em vez de reconstruir o índice quando apenas chegaram atores, as identidades e os apoios do prefixo permanecem intactos e não houve destruição. O controle desta série **não** é o índice do APK anterior.

| FPS apresentados, reconstrução completa → atualização incremental | Intro inteira | 70–75 s | 80–85 s |
|---|---:|---:|---:|
| ABBA | 39,63 → 39,07 | 21,80 → 21,30 | 22,90 → 21,70 |
| BAAB | 38,59 → 39,80 | 20,70 → 22,10 | 21,70 → 22,60 |
| Agregado | 39,11 → 39,44 | 21,25 → 21,70 | 22,30 → 22,15 |

**Validação:** os 259 quadros RGBA e 240 ticks de cada variante coincidiram com os arquivos históricos no RK3566. O robô e a cena espelhada tiveram movimento nas 119 transições e reconstrução de malha nos 120 quadros. A atualização incremental substituiu 2 das 123 reconstruções na sequência do robô e nenhuma das 46 na sequência do espelho. A varredura serial e as duas variantes coincidiram na troca direta de passageiro no mesmo tick e na ordem dos callbacks recursivos, tanto com a lista estável quanto com realocação, reordenação e destruição. Dois spawns seguidos geraram uma única extensão; alterar uma relação antiga ou reordenar o prefixo forçou a reconstrução completa. Em três execuções por variante de 48 movimentos após spawns reais em `00_Intro`, a mediana das médias caiu de **123,19 para 79,44 µs de CPU por movimento**, sem contar o spawn. Com a lista estável foram **29,18 → 27,95 µs**.

**Apresentação:** oito intros pelo *Play Intro* no APK PGO b13 `44501aa4…250d`, VSync ligado, 640×480, `perfhud 0`, retorno natural ao menu. Foram **41.985 intervalos** do SurfaceFlinger, com sobreposição em todas as leituras; a captura de B3 foi recuperada do RK após falha do ADB, sem repetir a passagem. O pequeno ganho agregado da intro inverteu em ABBA. Em 80–85 s o agregado caiu. Nas 27 janelas houve 16 melhoras, um empate e dez pioras; nos 21 cortes, dez melhoras, um empate e dez pioras. P95 global **50,043 → 50,034 ms**. Maior sequência contínua a um refresh: **4,653 → 4,787 s**; **0/8 intros a 60 FPS sustentados**. O RK voltou ao APK `74c7823e…c463`, às 29 opções anteriores e ao menu `dxonly`. A correção de `Base` passou nas variantes experimentais e continua em aberto no APK restaurado. Evidência: `intro-append-base-20261206-124002/{checks.txt,stable.txt,isolated.csv,combined.txt,paired-cadence.csv,one-refresh.csv,restored.json,rebuilt.txt,candidate.patch}` em `%LOCALAPPDATA%/Temp/opencode`.

**Oportunidade no BSP da intro, independente do índice de apoios:** no trace do APK restaurado, o envio de um único intervalo estático por `drawStaticRanges` → `glDrawArrays` respondeu por **167 e 73 amostras** dentro da chamada, ou **2,01 e 0,89 ms de CPU da principal por quadro** em 70–75 e 80–85 s. Dessas amostras, 118 e 38 vieram da vista espelhada. A instrução `0x23c4fc` foi conferida na desmontagem. Uma sonda no RK contou chamadas desse ponto sem alterar o desenho: nos 120 quadros da cena espelhada, **2.126/2.126** intervalos cabiam em índices sequenciais de 16 bits (maior vértice: 24.479); nos 16 quadros adicionais da intro foram **294/294**. Já no robô da ilha, só **600/1.320** cabiam. Isso delimita onde testar a técnica já usada nos buffers de streaming e onde o fallback é necessário; o custo amostrado não é ganho demonstrado. Ver `static-range-audit/{call-site.txt,profile.csv,eligible.csv}` na pasta da série.

**`staticrangeindices` — descartado.** O APK PGO b13 `5fd55f8b…0fba` mantém `sequentialrangeindices=1` nas duas variantes. Com a nova opção ligada, um único intervalo estático não vazio usa o EBO sequencial de 16 bits se seu último índice for no máximo 65.534. A geometria tem um VAO auxiliar que lê o mesmo VBO, sem substituir o EBO de 32 bits dos lotes BSP preparados. Intervalos fora do limite usam `glDrawArrays`; lotes de vários intervalos mantêm o caminho anterior.

No RK3566, **259 quadros RGBA e 240 ticks por variante** coincidiram com a referência histórica. As duas animações mudaram nas 119 transições, com reconstrução de malha nos 120 quadros. A sonda conferiu os índices no EBO e comparou, byte a byte, os vértices na ordem de submissão de cada intervalo estático. Os offsets absolutos dentro do VBO podem variar entre processos. No candidato, **2.938 dos 3.807** intervalos estáticos couberam no formato e foram convertidos, incluindo **2.126/2.126** na sequência espelhada; os demais **869** mantiveram arrays. O teste de limites conferiu o índice reservado 65.535, os três EBOs de streaming do BSP, a alternância independente das duas opções e a recriação da geometria.

| FPS apresentados, arrays → índices nos intervalos estáticos elegíveis | Intro inteira | 70–75 s | 80–85 s |
|---|---:|---:|---:|
| ABBA | 39,27 → 40,04 | 20,80 → 21,00 | 22,00 → 21,70 |
| BAAB | 41,31 → 41,65 | 23,20 → 23,50 | 24,20 → 23,70 |
| Agregado | 40,29 → 40,85 | 22,00 → 22,25 | 23,10 → 22,70 |

As oito intros a 640×480 com VSync e `perfhud 0` partiram de *Play Intro* e voltaram naturalmente ao menu. O SurfaceFlinger registrou **43.371 intervalos**; houve sobreposição entre todas as leituras consecutivas. A captura B1 foi recuperada do próprio RK após interrupção do Wi-Fi, sem repetir a passagem. A média subiu nas duas ordens, mas em ambas houve queda entre 80 e 85 s. Das 27 janelas, 15 melhoraram, uma empatou e 11 pioraram; nos 21 cortes, oito melhoraram, três empataram e dez pioraram. O pior corte, centrado em 69,75 s, passou de **26,38 para 25,00 FPS**. P95 global **50,026 → 50,021 ms**; maior sequência a um refresh **3,419 → 4,320 s**. **Nenhuma das oito intros sustentou 60 FPS.** Evidência: `%LOCALAPPDATA%/Temp/opencode/intro-static-range-20261206-131908/{checks.txt,scene-motion.jpg,combined.txt,validated.txt,one-refresh.csv,candidate.patch}`.

No perfil separado, o custo amostrado da chamada estática caiu de **2,01 para 1,59 ms/quadro** em 70–75 s e de **0,89 para 0,61 ms** em 80–85 s. As duas trocas de VAO somaram **0,09 e 0,06 ms/quadro** no candidato. O render completo da principal passou de **17,79 para 18,24** e de **18,21 para 18,62 ms/quadro** nessas passagens diagnósticas. No APK mantido, a principal executou **38,11 e 41,53 ms/quadro** no total; houve jobs do jogo pendentes no Mali durante **11,57 e 7,87 ms/quadro**, parcialmente sobrepostos à CPU. Nos **207/207 quadros completos** a principal excedeu 16,67 ms. Os tempos dos jobs contam a união dos períodos com ao menos uma submissão pendente, sem contar duas vezes as filas sobrepostas. O APK `74c7823e…c463` voltou a `dxonly` com as 29 opções anteriores; recompilar sem o candidato reproduziu a `libmain.so` byte a byte. Dados: `candidate-trace/{comparison.csv,budget.csv,verified.json}`, `restored.json` e `rebuilt.txt` na pasta da série.

**`indexradiusactors` — manter ligado na configuração experimental do RK3566.** O APK b13 `094af6af…0d4f` usa o índice de classes de `AllActors` para `RadiusActors` quando o script pede uma subclasse específica. O iterador segue a ordem dos slots e lê a localização e o raio de colisão ao chegar a cada ator. Solicitar `Actor` ou nenhuma classe mantém a varredura normal.

| FPS apresentados, desligado → ligado | Intro inteira | 70–75 s | 80–85 s |
|---|---:|---:|---:|
| ABBA | 40,51 → 41,93 | 22,50 → 23,90 | 24,20 → 25,30 |
| BAAB | 39,70 → 42,97 | 22,20 → 23,50 | 22,90 → 23,80 |
| Agregado | 40,11 → 42,45 | 22,35 → 23,70 | 23,55 → 24,55 |

As oito intros, em processos distintos, voltaram naturalmente ao menu: **44.127 intervalos do SurfaceFlinger**, sem perda de histórico. Foram mantidos VSync, 640×480 e as 29 opções da configuração anterior. O candidato melhorou em 23/27 janelas e 18/21 cortes; a pior janela continuou em **70–75 s**. Os intervalos que perderam ao menos um refresh passaram de **8.774/21.437** para **8.002/22.690**. O p95 foi **50,020 → 49,929 ms**. A maior sequência a um refresh passou de **3,319 para 3,470 s**, em cerca de 133,6 s de reprodução; nenhuma intro sustentou 60 FPS.

No Mali, antes da medição, coincidiram **259 quadros RGBA e 240 ticks por variante**. Robô e cena espelhada tiveram movimento nas 119 transições e reconstruções de malha nos 120 quadros. Pelo iterador real da VM foram conferidos classe-base, distância no limite, origem explícita ou implícita, resultados em ordem e mudanças diretas de localização, raio, spawn e destruição entre retornos. Fora da intro cronometrada, em 2.435 slots da ilha, a consulta sem projétil próximo custou **143,44 → 5,12 µs** com o índice reutilizável e **147,13 → 99,27 µs** quando a versão era invalidada a cada consulta (mediana de cinco blocos de 80). Evidência: `%LOCALAPPDATA%/Temp/opencode/intro-radius-index-20261206-150842/{candidate.patch,checks.txt,scene-motion.jpg,combined.txt,validated.txt,one-refresh.csv,B4-1-settings.json}`.

Após a reconexão por ADB Wi‑Fi, o APK instalado, `indexradiusactors=1` e as 30 opções foram reconfirmados em `dxonly`. Uma passagem diagnóstica separada, sem repetir o A/B, voltou naturalmente ao menu. No trace de 68,35–90,88 s, houve 106/103 quadros completos em 70–75/80–85 s. A CPU da principal foi **36,64/40,57 ms por quadro**, incluindo **16,82/20,40 ms de tick** e **17,87/18,13 ms de render**. Na simulação, as pilhas de `World::destroy` somaram **3,03/5,28 ms** e as de `cleanupDestroyed`, **3,18/3,76 ms** na principal. A limpeza em paralelo consumiu ainda **1,96/2,31 ms** no worker, concorrentes com a principal. O Simpleperf reportou zero amostras perdidas; o Perfetto não reportou perda de dados. Evidência: `device-final.json` e `candidate-trace/{verified.json,tick-analysis/windows.csv,tick-analysis/groups.csv}` na pasta da série.

No mesmo trace, os jobs pendentes do Mali cobriram **11,56 e 7,80 ms por quadro**; **9,91 e 5,87 ms** coincidiram com execução da principal. A principal sozinha excedeu o orçamento de 16,67 ms nos **209/209 quadros** dessas duas janelas. Dados: `candidate-trace/budget.csv`.

**Dividir a limpeza por origem (`splitscrubsources`) — descartado.** Na sonda isolada com 790 objetos de runtime vivos e 1.983 destruídos, a mediana da limpeza caiu de **2,62 para 2,20 ms**. Na intro, porém, houve **42,94 → 40,63 FPS** em ABBA e **40,05 → 41,55 FPS** em BAAB. Somando os 44.146 intervalos das oito intros: **41,49 → 41,09 FPS**, **23,90 → 23,10** em 70–75 s e **24,85 → 24,50** em 80–85 s. Piorou em 17/27 janelas e 14/21 cortes; nenhuma intro inteira a 60 FPS. Os 259 quadros RGBA e 240 ticks por variante passaram, incluindo movimento do robô e da cena espelhada. O RK voltou ao APK `094af6af…0d4f` com as 30 opções conferidas em `dxonly`; retirar o experimento reproduziu a biblioteca mantida byte a byte. Evidência: `intro-split-scrub-20261206-160951/{checks.txt,isolated-cost.txt,combined.txt,validated.txt,one-refresh.csv,restored.json,rebuilt.txt}`.

**Reaproveitar o prefixo do índice de classes (`reuseclassslotprefix`) — descartado.** A primeira tentativa assumia que nenhum callback mudava os slots anteriores à compactação. No RK, um `LostChild` trocou dois atores de lugar sem atualizar a versão da lista: o controle devolveu `Switch1`, o candidato devolveu `Actor`. A série foi interrompida antes da primeira passagem cronometrada com a opção ligada. Na versão corrigida, o índice confere as classes dos slots antes do reuso. A consulta voltou a devolver `Switch1` nos dois modos. Também coincidiram os cursores, os orçamentos de slots e os resultados nas consultas com spawn, destruição, compactação, duplicatas e reordenação externa; 259 quadros RGBA e 240 ticks por variante coincidiram com as referências.

| FPS apresentados, reconstrução → prefixo conferido | Intro inteira | 70–75 s | 80–85 s |
|---|---:|---:|---:|
| ABBA | 39,35 → 41,55 | 21,90 → 24,20 | 22,90 → 24,50 |
| BAAB | 40,62 → 41,07 | 22,90 → 23,30 | 24,40 → 23,90 |
| Agregado | 39,99 → 41,31 | 22,40 → 23,75 | 23,65 → 24,20 |

Foram **43.463 intervalos** nas oito intros do mesmo APK `3bb77dee…97e8`. A média melhorou nas duas ordens, mas a janela de 80–85 s piorou em BAAB. A melhor sequência a um refresh foi **3,486 → 3,619 s**. O stall interno de 517 ms em B4 está incluído. O APK `094af6af…0d4f` e suas 30 opções foram restaurados no RK; a recompilação após retirar o experimento reproduziu a biblioteca mantida byte a byte. Evidência: `intro-class-prefix-20261206-164255/callback-result.txt` e `intro-verified-class-prefix-20261206-165505/{checks.txt,callback-result.txt,combined.txt,validated.txt,one-refresh.csv,restored.json,rebuilt.txt}`.

**Aproximar `Owner` e `Touching` na memória (`packactorrelations`) — descartado.** No teste isolado sem vínculos, a mediana por destruição caiu de 517 para 193 µs. Na reprodução real pelo *Play Intro*, o candidato perdeu FPS nas duas ordens. Oito retornos naturais no mesmo APK b13 `176465ee…7cbd`, com 44.166 intervalos do SurfaceFlinger a 640×480 com VSync; só as cargas de entrada e saída foram excluídas.

| FPS apresentados, controle → candidato | Intro inteira | 70–75 s | 80–85 s |
|---|---:|---:|---:|
| ABBA | 41,12 → 40,26 | 22,60 → 21,70 | 23,20 → 23,40 |
| BAAB | 43,07 → 40,81 | 23,70 → 22,20 | 24,70 → 24,10 |
| Agregado | 42,10 → 40,53 | 23,15 → 21,95 | 23,95 → 23,75 |

Os 259 quadros RGBA e 240 ticks por variante coincidiram com as referências. As duas variantes leram os saves de teste gravados por ambas. Nenhuma das oito intros sustentou 60 FPS; a maior sequência do candidato a um refresh durou 3,069 s. A mudança foi retirada. No encerramento, o RK estava no menu `dxonly` com o APK mantido `094af6af…0d4f`, as 30 opções conferidas e o INI original. A recompilação PGO b13 reproduziu a `libmain.so` mantida byte a byte. Evidência: `intro-relation-layout-20261206-172612/{checks.txt,save-check.txt,isolated-cost.txt,combined.txt,validated.txt,one-refresh.csv,restored.json,restored-ini.txt,rebuilt.txt}`.

**Entrega ao Antigravity (6 de dezembro de 2026):** [estado final da intro, APK restaurado, 30 opções, protocolo e evidências](RETOMADA_ANTIGRAVITY.md). O goal foi encerrado sem atingir 60 FPS sustentados; os registros da ilha abaixo são históricos.

Registro de decisões, medições e próximos experimentos. Atualizar este arquivo quando um teste gerar evidência nova ou mudar a prioridade. Última atualização: 4 de dezembro de 2026.

### Critério para avançar para outra área

Primeiro demonstrar 60 FPS apresentados sustentados e p95 de 16,67 ms na vista fixa da ilha no RK3566. Só então medir outros locais do jogo, escolher um em que a apresentação fique abaixo de 60 FPS e otimizá-lo, mantendo a ilha como teste de regressão.

### 4 de dezembro — CPU da principal nos quadros atrasados da ilha

**Envio de vértices dos atores em blocos de 128 bytes — descartado.** Nos perfis `ten-tail-214651_{1,2}`, 82/551 e 83/531 amostras dentro de `DX_Actors` na principal tiveram como chamada mais próxima do motor a cópia de `q.ref` para o VBO mapeado (`flushBatches`, `0x1d566c`). O candidato `blockactorupload` (APK `5cd689fa…b487`, PGO b13) mudou apenas a cópia, mantendo ordem e quantidade dos vértices. Os 120 ticks (37.452.148 bytes), os 120 quadros RGBA em movimento e os 19 quadros adicionais do Mali coincidiram nas quatro execuções; apoios aprovados nos três modos. Oito janelas válidas de 30 s: controle → candidato, ABBA **58,05 → 57,60 FPS SF**, BAAB **57,80 → 57,62**; conjunto **57,93 → 57,61**, p95 **16,960 → 16,962 ms**, intervalos longos **243/6.949 → 281/6.911**. Código experimental retirado. Evidência: `actor-draw-20261204-014016/{summary.txt,checks.txt,motion.png,based.txt,fixed-summary.txt}`.

Nos dois traces sincronizados existentes, os 668/667 intervalos foram ligados a renders consecutivos. Nos 111/112 intervalos atrasados, a CPU mediana executando em `DX_Actors` foi **2,686/2,815 ms**, ante **2,211/2,362 ms** nos quadros pontuais. Em `DX_BSPOpaqueSubmit`, **2,725/2,701 ms** ante **2,507/2,488 ms**. A espera mediana por escalonamento da principal nos atrasados foi **0,080/0,137 ms** e **0,081/0,125 ms**, respectivamente. A CPU mediana do HUD não aumentou. Investigar as chamadas de desenho de atores na principal; estes valores não medem ganho recuperável nem substituem o benchmark sem trace. Evidência: `island-submit-20261204-013434/{analyze.py,summary.txt}`.

### 4 de dezembro — ler `bSpecialLit` do receptor uma vez por folha BSP

**Descartado.** No APK b13 `452274d3…9cee`, `leafreceiverlit` reutilizou a flag do ator apenas durante a varredura de `permeating`; ordem, limite de 120 e marcadores por luz permaneceram iguais. Antes de medir, os estados dos 120 ticks (37.452.148 bytes, SHA-256 `db3cc957…997d`, incluindo os três marcadores de iluminação) e os 120 quadros RGBA coincidiram entre biblioteca mantida, controle, candidato e repetição. Houve movimento nas 119 transições e reconstrução de malha em 120/120 quadros. Os 19 quadros adicionais no Mali e os três modos de apoios passaram.

Na fixa, mesmo APK, dez opções de referência, janelas de 30 s a 640×480 com VSync e câmera verificada nas duas pontas. Primeira série: ABBA **58,09 → 58,12** e BAAB **57,72 → 57,74 FPS SF**; no conjunto, **57,90 → 57,93**, p95 **16,962 → 16,938 ms**, 246 → 243 intervalos longos. Confirmação independente: ABBA **57,87 → 57,62**, BAAB **57,65 → 57,77**; conjunto **57,76 → 57,70**, p95 **17,017 → 16,981 ms**, 263 → 271 intervalos longos. O pequeno ganho inicial não se repetiu. Código retirado. Evidência: `leaf-receiver-20261204-011247/{checks.txt,sim-compare.txt,based.txt,motion.png,summary.txt,confirmation/summary.txt}`.

### 4 de dezembro — filtrar emissores de luz em uma passagem

**Descartado.** No APK b13 `2d02141a…6575`, `singlepasslightsenders` omitiu o `erase/remove_if` antes da coleta de candidatos: `consider` já rejeita emissores nulos ou destruídos, e a lista é reescrita em seguida. Antes do A/B, os estados dos 120 ticks, incluindo `LightingTag`, `SpecialTag` e `ExtraTag`, ficaram idênticos entre biblioteca mantida, controle, candidato e repetição (**37.452.148 bytes**, SHA-256 `db3cc9572bca3c3e80ecfdaa2364b8cf95b7b983a9b7d3c679a4793ce13f997d`). Os 120 quadros RGBA coincidiram, houve movimento nas 119 transições e `meshRebuild > 0` nos 120 quadros. Os 19 quadros Mali adicionais e os três modos de apoios passaram.

Oito janelas válidas de 30 s na vista fixa a 640×480 com VSync, dez opções de referência iguais: ABBA **57,79 → 57,21 FPS SF**; BAAB **57,12 → 57,26**. Conjunto **57,46 → 57,23**, p95 **17,021 → 17,450 ms**, intervalos longos **300/6.892 (4,35%) → 327/6.865 (4,76%)**. Sem ganho nas duas ordens. Variante retirada do código. Após a reconexão USB, o APK mantido foi restaurado; o SHA-256 do `base.apk` instalado no RK3566 passou de `2d02141a…6575` para `48af03c2…09d3`. Evidência: `light-senders-20261204-003540/{checks.txt,based.txt,motion.png,summary.txt,restored.txt}`.

Nos dois perfis `ten-tail-214651` já coletados, o cruzamento das amostras de CPU do worker com os intervalos `DX_ActorPrewarm` atribuiu **19/30 e 15/27** das amostras próprias de `selectActorLights` à lista de luzes da folha BSP (`scene_renderer.cc:2940–2942`), incluindo os filtros de `consider` chamados por esse laço. Os denominadores são amostras dentro da função, sem recorte por atraso de apresentação. Isso prioriza a lista `permeating` para o próximo experimento; não mede ganho de FPS. Evidência por endereço e linha: `light-senders-20261204-003540/selection-pcs-all.txt`.

### 4 de dezembro — seleção de luzes e consultas de cache após reconstruir a malha

No APK diagnóstico b13 `e1fbee7f…3dd3`, os marcadores começam depois de `cache.groupsDirty = true` em `prewarmMesh` e terminam antes da pré-iluminação dos vértices ou no retorno antecipado. Duas capturas da fixa, a 640×480 com VSync e dez opções de referência, associaram 670/670 e 664/664 apresentações ao swap. A câmera foi conferida no início e no fim. Houve **110/669 e 115/663 intervalos de dois ciclos**. A tabela traz médias por quadro atrasado, corpo e armas, **apenas enquanto a principal aguardava o worker**. As parcelas não se sobrepõem (ms, captura 1 / 2).

| Parcela pós-reconstrução | Decorrido | Worker executando | Worker pronto, aguardando CPU |
|---|---:|---:|---:|
| Seleção de luzes, descontada a consulta ao mapa de emissores | 0,1234 / 0,1383 | 0,0682 / 0,0813 | 0,0551 / 0,0570 |
| Consultas/testes de cache: emissores, fonte dos triângulos e guarda final | 0,0044 / 0,0048 | 0,0038 / 0,0036 | 0,0006 / 0,0012 |
| Cópia da seleção para `cache.workerLights` | 0,0040 / 0,0040 | 0,0040 / 0,0040 | 0,0000 / 0,0000 |
| Zona, ambiente e propriedades do ator | 0,0039 / 0,0048 | 0,0039 / 0,0040 | 0,0000 / 0,0008 |
| **Total** | **0,1357 / 0,1519** | **0,0800 / 0,0928** | **0,0557 / 0,0590** |

Dentro da seleção, a coleta e filtragem de candidatas antes da ordenação foi a maior parcela: **0,0466 / 0,0544 ms de CPU** e **0,0387 / 0,0372 ms pronta** durante a espera. O teste de visibilidade/aceitação consumiu **0,0106 / 0,0142 ms de CPU**; a ordenação, **0,0022 / 0,0026 ms**. O mapa de emissores já tinha entrada em todas as consultas medidas. Houve **zero chamadas a `sameLights`** nesse caminho: `sameGeometry` é falso após reconstruir. Considerando a execução inteira do worker, inclusive antes da espera da principal, a seleção sem o mapa consumiu **0,1098 / 0,1275 ms de CPU** por quadro atrasado, contra **0,0060 / 0,0057 ms** das consultas/testes. Nos quadros de um ciclo, todo o trecho pós-reconstrução coincidiu com a espera por apenas **0,0089 / 0,0117 ms**.

Controle intercalado no mesmo APK com marcadores internos desligados: **51,56 FPS SF**; ligados: **51,49 / 51,10** sob trace. Esta medição não é um A/B de desempenho. Instrumentação removida e APK `48af03c2…09d3` restaurado e verificado. Evidência: `postlight-20261204-002936/{summary.txt,analyze-postlight.py,parts-{1,2}.bin,parts-{0,1,2}.csv,capture-{0,1,2}.pftrace,restored.txt}`.

### 4 de dezembro — transformação de posições e normais com NEON no worker

**Descartada.** O APK b13 `18f1a131…d130` processou quatro vértices por vez em `prewarmMesh`, com normalização em dupla precisão e cauda escalar. Antes de medir FPS, foram idênticos os estados dos 120 ticks da ilha (**33.705.460 bytes**) e os 120 quadros RGBA nas quatro execuções: biblioteca mantida, controle, NEON e repetição. Houve `meshRebuild > 0` nos 120 quadros e movimento nas 119 transições. Os 19 quadros de referência Mali e os três modos de apoios passaram.

Com dez opções fixas, nas oito janelas válidas de 30 s a 640×480 com VSync, controle → NEON: ABBA **57,51 → 56,32 FPS SF**, BAAB **56,54 → 56,59**. Conjunto: **57,02 → 56,46 FPS SF**, p95 **33,177 → 33,328 ms**; intervalos longos **351/6.839 (5,13%) → 420/6.772 (6,20%)**. A primeira tentativa da janela 4 foi excluída por divergência da câmera ao final; a série foi retomada nessa janela. Sem ganho nas duas ordens; variante retirada e APK `48af03c2…09d3` restaurado e verificado. Evidência: `neon-world-20261204-001212/{checks.txt,motion.png,based.txt,world-four-asm.txt,summary.txt,restored.txt}`.

### 4 de dezembro — reutilizar o índice de pose na reconstrução de LOD

**Medição posterior: interpolação, transformações e montagem da topologia.** No APK diagnóstico b13 `11e83402…4de7`, os marcadores foram coletados em memória durante a reconstrução no worker. Na fixa, 672/672 e 660/660 apresentações foram associadas a swaps consecutivos, sem perda registrada no Perfetto. Houve 107/671 e 120/659 intervalos de dois ciclos. Médias em ms **por quadro atrasado** (inclusive quadros sem chamada da etapa), captura 1 / 2, somando malhas principais e armas. A CPU integral inclui o tempo anterior ao `worker.wait()`; as três últimas colunas consideram somente a interseção com essa espera.

| Etapa | CPU integral | Decorrido na espera | Executando na espera | Pronto, aguardando CPU na espera |
|---|---:|---:|---:|---:|
| Interpolação linear entre frames de animação | 0,0403 / 0,0418 | 0,0705 / 0,0388 | 0,0249 / 0,0262 | 0,0456 / 0,0126 |
| Transformação da pose para coordenadas locais da malha (`transformPose`) | 0,0223 / 0,0267 | 0,0146 / 0,0374 | 0,0137 / 0,0162 | 0,0009 / 0,0212 |
| Montagem efetiva de triângulos (`ULodMesh::lodTriangles`) | 0,0437 / 0,0818 | 0,0518 / 0,0731 | 0,0264 / 0,0491 | 0,0255 / 0,0241 |
| Transformação de posições e normais para o mundo | 0,0511 / 0,0516 | 0,0724 / 0,0441 | 0,0320 / 0,0336 | 0,0403 / 0,0105 |

O custo de CPU da interpolação entre frames foi parecido nas duas capturas. A montagem do LOD ocorreu **0,897 / 1,192 vezes por quadro atrasado**, exclusivamente nas malhas principais; o custo variou mais que o da interpolação. A linha de interpolação exclui cópias sem interpolação, transições entre sequências e mistura de animações; a montagem exclui o ajuste de vértices por morph. Os resíduos, chamadas, demais fases e valores para quadros de um ciclo estão no resumo. A reconstrução inteira coincidiu com a espera por **0,338 / 0,317 ms**, sendo **0,167 / 0,206 ms de CPU**; não se deve atribuir todo o tempo decorrido à aritmética.

Controle intercalado com a medição interna desligada: **51,95 FPS SF**; ligada: **51,71 / 50,72** (p95 **33,36 / 33,38 ms** sob trace). Sem alteração de produção. Instrumentação removida; APK `48af03c2…09d3` restaurado e verificado. Evidência: `pose-phases-20261204-000529/{summary.txt,analyze-phases.py,parts-{1,2}.bin,parts-{0,1,2}.csv,capture-{0,1,2}.pftrace,restored.txt}`.

**Descartado.** No APK b13 `54264361…eed3`, `reuselodposeindex` guardou no vetor de marcações de `ULodMesh::lodTriangles` o resultado de `poseVertex` para cada canto (`wedge`) resolvido. As faces que compartilham o canto passaram a reutilizar o índice durante a mesma chamada, mantendo a ordem das faces, o remapeamento e o cálculo das UVs.

Antes do A/B, 120 ticks de 20 ms com câmera fixa no `SecurityBot0` produziram simulação idêntica em quatro execuções (APK mantido, controle, candidato e repetição): **33.705.460 bytes**, SHA-256 `1c55e4d6f9298dca9038792d6cf30bb760521a11a1ca0bc0a5b007f890a52965`. Os 120 quadros RGBA corresponderam à referência, com `meshRebuild > 0` nos 120 e movimento nas 119 transições. Passaram também os 19 quadros de referência no Mali e os três modos dos testes de apoios.

Na vista fixa a 640×480 com VSync, dez opções de referência iguais e câmera verificada antes/depois das oito janelas de 30 s, o controle superou o candidato nas duas ordens: ABBA **57,69 → 57,59 FPS SF**, BAAB **57,42 → 57,29**. No conjunto: **57,56 → 57,44 FPS SF**, p95 **16,967 → 17,090 ms** e intervalos longos **288/6.903 (4,17%) → 302/6.889 (4,38%)**. Nos traces curtos, a CPU por `DX_ActorPrewarm` foi **0,706–0,711 → 0,703–0,722 ms**; a medida inclui a preparação inteira. Opção retirada e APK `48af03c2…09d3` restaurado e verificado no RK. Evidência: `lod-pose-index-20261203-234705/{checks.txt,motion.png,based.txt,summary.txt,short-stages.txt,restored.txt}`.

### 3 de dezembro — qual etapa perde o prazo de apresentação na ilha?

**Dentro da preparação de malhas: acertos, reconstruções e armas.** No APK diagnóstico b13 `23de05d0…4dfa`, duas capturas da ilha associaram 663/663 e 666/666 apresentações a swaps consecutivos com câmera conferida antes/depois. Houve 117/662 e 114/665 intervalos de dois ciclos. A tabela mostra médias **por quadro atrasado, apenas enquanto a thread principal esperava**, em ms (captura 1 / 2). Intervalos disjuntos do worker; a linha de armas inclui o cálculo de encaixe de uma malha de arma válida e a chamada aninhada inteira, excluída das linhas do corpo.

| Parcela da espera pelas malhas | Decorrido | Worker executando | Worker pronto, aguardando CPU |
|---|---:|---:|---:|
| Chamadas do corpo com retorno por acerto de cache | 0,112 / 0,178 | 0,077 / 0,091 | 0,035 / 0,087 |
| Reconstrução efetiva da geometria do corpo | 0,155 / 0,216 | 0,115 / 0,146 | 0,040 / 0,070 |
| Armas anexas | 0,040 / 0,071 | 0,035 / 0,058 | 0,006 / 0,013 |
| Pré-iluminação de vértices do corpo | 0,083 / 0,131 | 0,054 / 0,082 | 0,030 / 0,049 |
| Seleção, transformações e demais verificações/iluminação | 0,209 / 0,311 | 0,135 / 0,163 | 0,074 / 0,148 |
| **Total das malhas** | **0,600 / 0,906** | **0,415 / 0,540** | **0,185 / 0,367** |

Nos quadros atrasados houve **43,86 / 44,53** acertos em **47 / 48** chamadas do corpo, mas só **2,94 / 3,31** reconstruções por quadro. Mesmo assim, a geometria consumiu mais CPU durante a espera do que todos os acertos somados. Dentro da reconstrução, **0,074 / 0,094 ms de CPU** foram pose e LOD até o início das normais; **0,041 / 0,053 ms** foram normais, transformação para o mundo, esfera e atualização do cache. Das **9 / 10** chamadas de arma por quadro, só **0,41 / 0,66** reconstruíram geometria. Dos demais custos, o trecho entre o fim de uma reconstrução e a pré-iluminação/retorno tomou **0,112 / 0,153 ms decorridos**, dos quais **0,053 / 0,068 ms em CPU**. Nos quadros de um ciclo toda a espera pelas malhas foi **0,050 / 0,072 ms**.

Tempos coletados em memória e cruzados com `DX_ActorWait` e `thread_state`. Sob trace, o mesmo APK deu **51,72 FPS SF** com os marcadores desligados e **50,95 / 51,18** com eles ligados; não usar esses números como benchmark de ganho. A instrumentação foi retirada e o APK `48af03c2…09d3` foi restaurado e verificado no RK. Evidência: `mesh-parts-20261203-234023/` contém `summary.txt`, `analyze-mesh.py`, CSVs por quadro, buffers de timestamps, fontes instrumentadas e os três traces.

**Dentro de `prepareAsyncActors`, a espera concentra-se nas malhas.** O APK de diagnóstico b13 `608e97cc…9b5e` registrou timestamps monotônicos por candidato no worker, em memória e sem alterar a ordem da preparação. Duas capturas na fixa (640×480, dez opções de referência, câmera conferida antes/depois) associaram 674/674 e 672/672 apresentações ao número do buffer e ao swap; 106/673 e 107/671 intervalos perderam um ciclo. Cruzamos cada trecho com o estado do worker e `DX_ActorWait`. A tabela é **média por quadro atrasado, apenas enquanto a principal esperava**, em ms, captura 1 / captura 2:

| Trecho | Decorrido | Worker executando | Worker pronto, aguardando CPU |
|---|---:|---:|---:|
| Visibilidade de peões, incluindo seleção e consulta ao cache | 0,046 / 0,093 | 0,028 / 0,035 | 0,018 / 0,058 |
| Preparação de malhas, incluindo transformações e armas anexas | 0,803 / 0,941 | 0,454 / 0,512 | 0,349 / 0,428 |
| Demais custos do laço e da medição | 0,058 / 0,068 | 0,046 / 0,044 | 0,012 / 0,024 |
| **Total de `prepareAsyncActors`** | **0,907 / 1,101** | **0,528 / 0,591** | **0,379 / 0,511** |

Nos quadros atrasados, 13,02 / 14,00 peões por quadro entraram na checagem e apenas 2,49 / 2,78 atualizaram a linha de visão; 47,02 / 48,00 candidatos prepararam malhas. Fora e dentro da espera somados, a CPU do worker por quadro atrasado foi **0,048 / 0,054 ms** para visibilidade e **0,781 / 0,833 ms** para malhas. Nos quadros apresentados em um ciclo, a parcela das malhas que coincidiu com a espera foi apenas **0,055 / 0,085 ms** decorridos. As malhas explicam **89% / 85%** da espera atribuída ao prewarm nos quadros atrasados; nem todo esse tempo é trabalho de CPU recuperável. O próximo alvo é distinguir acertos de cache, reconstrução de geometria e anexos dentro da preparação de malhas.

Controle no mesmo APK com medição interna desligada: **51,65 FPS SF**; ligada: **51,80 / 51,71**, p95 **33,36 / 33,37 ms** sob trace. As capturas são diagnósticas e não alteram a referência de **56,74 FPS**. Instrumentação removida e APK `48af03c2…09d3` restaurado e verificado no RK. Evidência: `actor-parts-20261203-233313/{summary.txt,analyze-parts.py,parts-{1,2}.csv,capture-{0,1,2}.pftrace,restored.txt}`.

**Decomposição do worker e teste de pilha local.** Cruzamos as slices `DX_ActorGather` e `DX_ActorPrewarm` **do worker** com `thread_state`, usando os mesmos 1.335 intervalos já associados ao swap e à apresentação. A tabela dá médias por quadro, em ms, para os quadros de dois ciclos (111/112 nas capturas 1/2). “Pronto” é o tempo executável aguardando CPU (`R`/`R+`).

| Etapa | Executando (1 / 2) | Pronto (1 / 2) | Sobreposição com `worker.wait()` na principal (1 / 2) |
|---|---:|---:|---:|
| `gatherActorCandidates` | 2,015 / 1,973 | 1,074 / 0,952 | 0,544 / 0,438 |
| `prepareAsyncActors` | 0,872 / 1,023 | 0,382 / 0,690 | 0,767 / 1,161 |

Nos quadros de um ciclo, o gather usou 1,723 / 1,728 ms de CPU e ficou pronto apenas 0,067 / 0,079 ms. O prewarm usou 0,702 / 0,793 ms de CPU e ficou pronto 0,069 / 0,046 ms. A coleta foi a etapa mais cara; o prewarm foi a maior parcela da espera final. Cálculo reproduzível: `sync-island-20261203-230450/worker-split.{py,txt}`.

No mesmo APK b13 `e05c8681…b524`, `localgatherstack` trocou o vetor reutilizado de `sphereReachesVisible` por uma pilha local para até 257 índices. A travessia, ordem dos filhos e limite de 256 visitas foram preservados em todos os chamadores. Antes do A/B, quatro execuções (biblioteca mantida, controle, candidato, repetição) renderizaram a ilha com câmera fixa no `SecurityBot0`, um tick de 20 ms por quadro e orçamento de IA por relógio desligado. Os snapshots dos 120 ticks foram idênticos (**33.705.460 bytes**, SHA-256 `1c55e4d6f9298dca9038792d6cf30bb760521a11a1ca0bc0a5b007f890a52965`), assim como os 120 quadros RGBA entre as execuções. Houve movimento nas 119 transições e `meshRebuild > 0` nos 120 quadros. Também passaram os 19 quadros de referência Mali e os três modos do probe de apoios.

**Descartado:** oito janelas de 30 s, dez opções fixas e câmera conferida no início e fim. Controle → candidato: ABBA **56,49 → 57,12 FPS SF**, BAAB **57,04 → 56,77**; conjunto **56,77 → 56,95**, p95 **33,298 → 33,260 ms**, intervalos longos **383/6.809 → 361/6.830**. Nos traces curtos, o custo de CPU por coleta caiu de **1,784–1,800 para 1,682–1,684 ms**, mas não houve ganho de apresentação nas duas ordens. Opção retirada; APK `48af03c2…09d3` restaurado e verificado. Evidência: `gather-stack-20261203-231244/{summary.txt,short-stages.txt,checks.txt,based.txt,motion.png,restored.txt}`.

No APK mantido `48af03c2…09d3`, com as dez opções de referência e câmera conferida antes e depois, duas capturas na fixa a 640×480 sincronizaram `android.surfaceflinger.frame`, `sched_switch`, as etapas `DX_*` e os jobs Mali por processo. Os **669/669 e 668/668** timestamps de apresentação da camada BLAST corresponderam ao `PresentFenceSignaled`. Os intervalos medidos corresponderam, em ordem e sem lacunas, a 668 e 667 chamadas de swap do jogo. As capturas com instrumentação deram **51,41 e 51,34 FPS SF**, p95 **33,37 ms** em ambas; a referência de desempenho sem trace continua em **56,74 FPS**.

**Prazo perdido:** em **105/111 e 109/112** intervalos de dois ciclos, o buffer já estava na fila, mas o SurfaceFlinger registrou `fence unsignaled` nessa camada e só o apresentou no ciclo seguinte. Nas duas capturas, o buffer entrou na fila **5,14 / 5,18 ms** antes da tentativa (`latchBuffers`, mediana), e o sinal de pronto chegou **1,53 / 1,46 ms** depois. Em **203 das 214** recusas havia um job Mali do jogo pendente nesse instante. Nove intervalos ficaram sem atribuição inequívoca.

| Mediana por quadro (ms) | Captura 1: um ciclo → dois | Captura 2: um ciclo → dois |
|---|---:|---:|
| `DX_Tick` (tempo decorrido) | 4,49 → 4,22 | 4,29 → 4,07 |
| `DX_Render` (tempo decorrido) | 10,85 → 13,15 | 11,00 → 13,34 |
| CPU principal em execução dentro de `DX_Render` | 9,52 → 10,36 | 9,63 → 10,45 |
| `DX_ActorWait` dentro de `DX_Render` | 0,005 → 1,19 | 0,005 → 1,56 |
| Jobs Mali do jogo pendentes entre enfileiramento e sinal de pronto (união dos slots) | 6,63 → 6,53 | 6,66 → 6,60 |

A diferença mais recorrente antes do swap foi a espera da thread principal pelo worker de atores (`scene_renderer.cc`, `worker.wait()` antes de `drawActors`). Nos quadros de dois ciclos, somando as duas capturas, o worker passou **188,68 ms executando** e **156,52 ms pronto, aguardando CPU**, durante **350,19 ms** dessa espera. A associação aponta para investigar a sobreposição de `gatherActorCandidates`/`prepareAsyncActors` com o BSP; não demonstra que eliminar a espera recuperaria todos os quadros. Evidência em `sync-island-20261203-230450/`: `capture-{1,2}.pftrace`, `present-{1,2}.txt`, `frames-{1,2}.csv`, `analyze.py` e `attribution.txt`.

### 3 de dezembro — `streamrangehint` no RK3566

**`World::tickActor`: adiar a distância ao jogador no teste de estase — descartado.** Nos dois perfis existentes (`ten-tail-214651_{1,2}`), o PC `0x3ab380` (desvio após ler `bStasis`) recebeu 11/105 e 14/111 amostras próprias; `0x3ab3e4` (leitura de posição para a distância) teve 7/8. Também se destacaram os testes do dono em `0x3ab310` e `0x3ab320`. A desmontagem da referência mostra a distância ao quadrado calculada antes do teste de tempo da zona. No APK b13 `acaf723e…12d7`, `lazystasisdistance` evitou essa consulta quando a zona já estava há mais de 5 s sem ser renderizada, sem mudar os limites, a destruição de atores transitórios ou o fallback sem posição de jogador.

Antes do A/B, o probe aqueceu por 220 ticks e comparou os 120 seguintes (passo de 20 ms, 4,4–6,8 s, atravessando o limite de estase). Os estados registrados, incluindo `DistanceFromPlayer`, `LastRenderTime`, paridade dos atores e eventos de IA, foram idênticos na biblioteca anterior, controle, candidato e repetição: **34.378.736 bytes**, SHA-256 `5c9e5ff8cc77bdd9985b25fd041bd95b87774a7dcc63824649efb1a4b32eda30`.

Na fixa a 640×480 com VSync e as dez opções mantidas, oito janelas válidas de 30 s deram **57,39 → 57,22 FPS SF**; ABBA **57,27 → 57,12**, BAAB **57,51 → 57,32**. p95 **17,137 → 17,414 ms**; intervalos de pelo menos 1,5 períodos **308/6.884 (4,47%) → 328/6.864 (4,78%)**. Série curta BAAB: SF **55,51 → 55,40**, engine **55,17 → 55,30 FPS**; nos traces separados, CPU por tick **4,414–4,483 → 4,438–4,489 ms**, jobs Mali **7,922–7,949 → 7,920–7,935 ms/intervalo**. Opção retirada e APK `48af03c2…09d3` restaurado e verificado no RK. Evidência: `ten-tickactor-pcs.txt`, `stasis-sim-20261203-225133`, `stasis-fixed-20261203-225254/summary.txt`, `stasis_short_20261203_225935_*`.

**`World::tick`: pré-busca de `StateFrame::latentAction` descartada.** Nos perfis existentes `ten-tail-214651_{1,2}`, a instrução mais amostrada foi `0x3ad750` (`cbnz w11`, após ler `latentAction` no offset `0x48`), com 32/142 e 28/156 amostras próprias. Outros PCs recorrentes foram os testes dos ponteiros `pa->stateFrame` em `0x3ad728` (21/23) e `pa->data` em `0x3ad704` (20/22) na pré-busca dos próximos atores. No APK b13 `5e2a8a6c…5a22`, o candidato mudou apenas o endereço da pré-busca já existente, do início de `StateFrame` para o campo a 72 bytes, mantendo distância de três atores, ordem e critérios do tick.

Antes do A/B, 120 ticks determinísticos de 20 ms na ilha produziram **31.157.356 bytes idênticos** na biblioteca anterior, controle, candidato e repetição do controle. O snapshot incluiu `bTicked` por ator, estado latente, física, animação e estado dos eventos de IA. SHA-256 `3332674bf4d70c691da6953d781ee0be5b1acee067920518c8f03efba66d7256`.

Na fixa com as dez opções mantidas, oito janelas válidas de 30 s deram **56,79 → 57,04 FPS SF**, com **56,91 → 56,79** em ABBA e **56,67 → 57,29** em BAAB. p95 **33,308 → 33,174 ms**; intervalos de pelo menos 1,5 períodos **380/6.812 (5,58%) → 350/6.839 (5,12%)**. Na série curta BAAB: SF **55,61 → 56,91**, engine **55,36 → 56,69 FPS**; nos traces separados, CPU por `DX_Tick` **4,449–4,472 → 4,400–4,423 ms** e jobs Mali **7,933–7,944 → 7,908–7,936 ms/intervalo**. A redução de CPU não resultou em mais FPS sustentados nas duas ordens. Opção retirada e APK `48af03c2…09d3` restaurado e verificado no RK. Evidência: `ten-tick-pcs.txt`, `latent-sim-20261203-223714`, `latent-fixed-20261203-223820/summary.txt`, `latent_short_20261203_224500_*`.

**`World::moveActor`: validação dos apoios em blocos de oito — descartada.** Nos perfis `ten-tail-214651_{1,2}`, **62/75 e 49/68** amostras próprias de `moveActor` no tick caíram no PC `0x1a94c0` (`cmp x11,x12`), logo após a leitura indireta do slot `Base` em `0x1a94bc`. Símbolos com Build ID `c76056a7…a92d`, `collision.cc:1232–1233`: é a validação para reusar o índice entre ticks. O APK b13 `375586dd…883c` agrupou oito comparações independentes antes do desvio, conservando todas as verificações, inclusive a cauda. Não usou prefetch.

Antes do A/B, os quatro modos do probe de apoios passaram (mudança por callback, escrita direta, spawn, destruição e movimento seguinte). Em 120 ticks determinísticos de 20 ms da ilha, snapshots dos atores e da IA ficaram idênticos na biblioteca anterior, opção desligada, ligada e repetição desligada: **29.908.460 bytes**, SHA-256 `fb5ade711635700d47419173c752114caa8ee794783d918b8858d862f88c339b`.

Nas oito janelas válidas de 30 s da fixa, com dez opções mantidas no mesmo APK: **57,19 → 57,28 FPS SF**, ABBA **57,31 → 57,11**, BAAB **57,07 → 57,46**; p95 **17,694 → 17,219 ms**. Intervalos de pelo menos 1,5 períodos **332/6.860 (4,84%) → 321/6.869 (4,67%)**. Série curta BAAB: SF **56,76 → 56,71**, engine **56,85 → 56,31 FPS**; CPU por tick **4,401–4,455 → 4,400–4,436 ms**, jobs Mali **7,935–7,956 → 7,929–7,941 ms/intervalo**. Sem ganho de apresentação nas duas ordens; opção retirada e APK `48af03c2…09d3` restaurado e verificado no RK. Evidência: `ten-move-pcs.txt`, `groupbase-sim-20261203-222218/{based,cmp}.txt`, `groupbase-fixed-20261203-222351/summary.txt`, `groupbase_short_20261203_223030_*`.

**`UEventManager::process`: pré-busca do próximo receptor descartada.** Reanálise das 63/64 amostras próprias de `ten-tail-214651_{1,2}`, com símbolos de mesmo Build ID (`c76056a7…a92d`): os desvios `0x211c38` (teste de `receiver->deleted`) e `0x211c84` (teste de `active`) concentraram respectivamente **5/19 e 9/11** amostras. O teste da passagem subsequente de detecção de eventos atrasados (`0x212a90`, linha 1157) teve **7/4**. A amostragem localiza as instruções; não mede diretamente faltas de cache. O APK b13 `784e832a…ef93` testou apenas a pré-busca de `deleted` e `active` via `procNext`, sem antecipar callbacks ou alterar a ordem da lista.

Antes do A/B, 120 ticks de 20 ms na ilha, com corte de IA por relógio desativado, produziram **29.908.460 bytes idênticos** na biblioteca anterior, opção desligada, ligada e repetição desligada (SHA-256 `fb5ade711635700d47419173c752114caa8ee794783d918b8858d862f88c339b`). Além dos atores, os snapshots conferiram a ordem dos receptores, flags, último slot, score, parâmetros de entrega e histórico dos emissores.

Com as dez opções mantidas nos dois modos, oito janelas válidas de 30 s deram **57,92 → 58,08 FPS SF**, mas o ganho não se repetiu: ABBA **57,96 → 58,32**, BAAB **57,87 → 57,84**. p95 **16,920 → 16,920 ms**; intervalos de pelo menos 1,5 períodos **245/6.947 (3,53%) → 225/6.967 (3,23%)**. Série curta BAAB: SF **55,15 → 56,06**, engine **55,08 → 55,86 FPS**; em traces separados, CPU por tick **4,407–4,426 → 4,362–4,394 ms**, Mali **7,945–7,950 → 7,920–7,964 ms** por intervalo. Opção retirada; APK anterior `48af03c2…09d3` restaurado e verificado no RK. Evidência: `ten-event-pcs.txt`, `airecv-sim-20261203-220734`, `airecv-fixed-20261203-220841/summary.txt`, `airecv_short_20261203_221521_*`.

**VM, teste isolado de despacho direto de propriedades — descartado.** Nos perfis `ten-tail-214651_{1,2}`, respectivamente, `Frame::step` ocupou 225/998 e 210/1.011 amostras próprias de `DX_Tick`. Os PCs mais frequentes foram `0x15014c` (comparação inicial do opcode com `0x60`: 23/20 amostras) e `0x150214` (comparação do handle com a entrada do cache: 10/21). A verificação de carregamento no caminho de resolução do handle (`0x15046c`) teve 11/9. São locais de amostragem, não contagens de falhas de cache ou de predição. O candidato b13 `daaa51e0…d05a` testou um desvio antes da tabela de despacho para os tokens `0x00..0x02`, chamando o mesmo `stepProperty`, sem mudar cache, bytecode nem overrides.

Antes do A/B, os estados registrados a cada um de 120 ticks fixos de 20 ms na ilha foram idênticos byte a byte na biblioteca anterior, controle, candidato e repetição: 26.229.696 bytes por execução, 2.605 atores no fim, SHA-256 `371e0e22393d8b7a02fc605165ecd989d05e686122299f39d947997510b6458a`. O probe compara posição, velocidade, rotação, base, física, temporizadores, animação e estado latente com o orçamento de tempo de IA desativado para determinismo. No jogo normal, com as dez opções fixas no mesmo APK, oito janelas de 30 s deram **57,66 → 57,72 FPS SF**, ABBA **58,27 → 57,99**, BAAB **57,04 → 57,46**; p95 **16,958 → 16,981 ms**. A série curta BAAB deu **57,41 → 56,66 FPS SF**; CPU executada por `DX_Tick` **4,396–4,412 → 4,440–4,504 ms**. O compilador também mudou a disposição de `Frame::step` nos dois modos deste binário; não atribuir a diferença frente aos 56,74 do APK anterior ao desvio testado. Opção removida e APK `48af03c2…09d3` restaurado no RK. Evidência: `directprop-sim-20261203-215201`, `directprop-fixed-20261203-215320/summary.txt`, `directprop_short_20261203_220003_*`.

**Melhor média da fixa: 56,74 FPS apresentados com dez opções no APK b13 `48af03c2…09d3`.** Com as nove opções de referência ligadas, apenas `bakedlightmapshader` variou: **54,83 → 56,74 FPS SF** (+1,91), ABBA **55,71 → 57,09**, BAAB **53,95 → 56,39**. O controle variou entre as ordens. Nas oito janelas de 30 s, intervalos de pelo menos 1,5 períodos **615/6.576 (9,35%) → 386/6.806 (5,67%)**, p95 **33,381 → 33,310 ms**. Faltam **3,26 FPS** para a meta. No Mali, 19 quadros RGBA idênticos em controle/candidato/repetição (ilha, treino, água, 16 posições da intro). `baked-over-nine-20261203-213345/{summary.txt,pixels.txt}`.

**Diagnóstico curto da mesma configuração:** quatro janelas BAAB de 10 s: SF **52,70 → 53,80**, engine **52,70 → 53,77 FPS**. Capturas da câmera fixa inspecionadas. Nos traces separados, CPU da thread principal **16,177–16,252 → 16,143–16,211 ms/intervalo**; atividade Mali **8,748 → 7,893–7,921 ms/intervalo** (um único controle válido para GPU; outro excluído por pareamento ambíguo). Dois novos perfis da fixa com as dez opções registraram zero amostras perdidas; em `DX_Tick`, `Frame::step` teve 225/998 e 210/1.011 amostras próprias; `UEventManager::process`, 63 e 64. Nenhuma mudança na VM ou na simulação. `baked_nine_short_20261203_214340_*`, `ten-tail-214651-phases.txt`.

**`bakedlightmapshader` isolado, confirmação no APK original `db4c5eec…4305` via ADB Wi-Fi:** oito novas janelas válidas de 30 s, sem aproveitar janelas do dia anterior. Com as seis opções de referência mantidas ligadas, **53,60 → 54,40 FPS SF**, ABBA **53,39 → 54,32**, BAAB **53,81 → 54,47**. Intervalos de pelo menos 1,5 períodos: **763/6.429 (11,87%) → 667/6.525 (10,22%)**; p95 **33,387 → 33,377 ms**. Ganho nas duas ordens, ainda sem atingir um ciclo no p95. `baked-confirm-20261203-212627/summary.txt`.

**Comparação direta com `actormultitex` ligado nos dois modos:** adicionar `streamrangehint` e `groupedlightupload` elevou a fixa de **53,83 para 54,60 FPS SF** no mesmo APK. ABBA **53,89 → 54,52**, BAAB **53,77 → 54,67**. Com a câmera validada nos dois extremos das oito janelas de 30 s, os intervalos de pelo menos 1,5 períodos caíram de **735/6.457 (11,38%) para 643/6.549 (9,82%)**, mas o p95 continuou em dois ciclos (**33,396 → 33,393 ms**). O par acrescentou **0,77 FPS** nesta série; a medição não separa a contribuição individual das duas opções. `range-lights-over-actor-20261203-205802/summary.txt`.

**Três opções juntas (`actormultitex`, `streamrangehint`, `groupedlightupload`), contra as seis de referência no mesmo APK `48af03c2…09d3`: 51,68 → 54,57 FPS SF** na fixa. ABBA **51,62 → 54,66**, BAAB **51,74 → 54,49**. Nas oito janelas válidas de 30 s, os intervalos de pelo menos 1,5 períodos caíram de **993/6.199 (16,02%) para 646/6.545 (9,87%)**, com p95 **33,387 → 33,390 ms**. Os 19 quadros RGBA passaram em controle/candidato/repetição no Mali. O controle nesta série foi 1,13 FPS mais lento que no teste isolado de `actormultitex`; a diferença entre as médias de 54,57 e 56,01 não mede a contribuição das outras duas opções. `actor-range-lights-20261203-204855/{summary.txt,pixels.txt}`.

**`actormultitex` corrigido, FPS isolado sobre as seis opções:** na fixa a 640×480 com VSync, **52,81 → 56,01 FPS SF** nas oito janelas válidas de 30 s. ABBA **52,86 → 55,84** e BAAB **52,77 → 56,19**. Intervalos de pelo menos 1,5 períodos **857/6.334 (13,53%) → 473/6.719 (7,04%)**; p95 **33,391 → 33,353 ms**. Faltam 3,99 FPS e o p95 ainda ultrapassa um ciclo. `actor-implicit-20261203-202258/summary.txt`.

Nas quatro janelas curtas BAAB, média SF **53,65 → 55,05 FPS**; nos benchmarks do engine, **53,40 → 54,87 FPS**. Desenhos por quadro **167 → 131** e tempo de submissão das meshes **1,06–1,08 → 0,59–0,62 ms**. Nos traces separados: execução da thread principal por intervalo **16,565–16,570 → 16,160–16,164 ms**; atividade dos jobs Mali **8,846–8,848 → 8,800–8,819 ms**. Capturas do candidato e do controle inspecionadas. Manter experimental até a verificação temporal no Retroid. `actor_implicit_short_20261203_202325_*`.

**`streamrangehint` + `groupedlightupload`: 53,81 → 54,99 FPS apresentados** sobre as seis opções de referência no mesmo APK b13. O ganho apareceu nas duas ordens: ABBA **53,54 → 55,26**, BAAB **54,09 → 54,72**. Os intervalos de pelo menos 1,5 períodos caíram de **737/6.454 (11,42%) para 595/6.596 (9,02%)**; p95 **33,386 → 33,365 ms**. As oito janelas válidas têm 30 s e câmera conferida nos dois extremos; a primeira tentativa da sétima terminou fora da posição e foi excluída. As duas últimas foram medidas após a retomada, no mesmo APK. Os 19 quadros RGBA foram idênticos no Mali com ambas ligadas. Evidência: `range-and-lights-20261203-200837/{verified-summary.txt,pixels.txt,fixed-20261203-201112-071,replacement/fixed-20261203-201901-993}`.

**`actormultitex` corrigido (`48af03c2…09d3`, PGO b13):** a amostragem implícita com todos os samplers vinculados passou nas comparações de 19 quadros no Mali: ilha, treino, água e 16 posições da intro, em controle/candidato/repetição. Na ilha, o probe observou **269 → 204 → 269** chamadas de desenho; **0 → 23 → 0** usaram o programa especializado. Os testes de atores apoiados passaram nos três modos. O SHA-256 do APK instalado foi conferido após a reconexão USB. Evidência: `actor-implicit-20261203-202258/{coverage,pixels,based}.txt`.

**`actormultitex`: a primeira variante falhou no teste de água do Mali.** Apesar dos 72 pares idênticos em ANGLE, `textureGrad` alterou 14 dos 307.200 pixels, com diferença máxima de 3 em um canal; a repetição do controle foi exata. Na mesma biblioteca e cena, trocar apenas a amostragem por `texture()` antes da seleção do sampler restaurou a igualdade byte a byte. A primeira variante foi rejeitada antes da medição de FPS. `actor-water-20261203-202035/{record,repeat,grad,implicit}.txt`.

**Novo candidato: `actormultitex`** (desligado por padrão, APK b13 `64cbf3af19fbbb57c120b5a11c411d7f320f0b8af32cd4f46f4044b567f35ca9`). Nos dois perfis `four-tail-063032`, `flushBatches` chamou o desenho de vértices no mesmo PC em 242 e 262 amostras de `DX_Actors`; a cópia para o VBO aparece em 76 e 62. Probe no Mali, quadro da ilha após aquecimento: de 52 draws em `flushBatches`, 44 satisfizeram os critérios de estado e contiguidade; a simulação de grupos de até quatro texturas deu 12 draws, reprodução idêntica. É um teto de 32 chamadas poupadas, ainda não um resultado de FPS. A variante não reordena nem reescreve vértices: o shader seleciona a textura por `gl_VertexID` e usa os gradientes das UVs no filtro mipmap. Exclui blend translúcido/modulado, lightmap, clip e MRT. O teste sintético ANGLE conferiu 72 pares RGBA idênticos em desenhos com 2–4 texturas, offsets de VBO não nulos, filtro trilinear e alpha test. `actor-diag-dec03-{record,repeat}.txt`, `rk-actor-flush-pcs-dec03.txt`, `check-actor-mips.py`, `actor-mips-host.txt`.

**`groupedlightupload`, série curta e traces:** quatro janelas de 10 s, ordem BAAB, controle → candidato **54,25 → 54,80 FPS SF**, engine **54,03 → 54,51 FPS**, p95 SF **33,36–33,38 ms**. Na série separada com trace, CPU por passe `DX_BSPOpaqueSubmit` **1,307–1,326 → 1,275–1,278 ms**; tempo de jobs do jogo no Mali por intervalo **8,82–8,83 → 8,77–8,78 ms**. Capturas da ilha inspecionadas nos dois modos. `grouped_short_20261203_200017_*`, `grouped_short_20261203_200017-{main,gpu,cpu-stages}.txt`.

**`groupedlightupload` isolado: 54,60 → 54,90 FPS SF.** Após reconectar por USB, `adb install --no-streaming -r` instalou o APK b13 `58c8e8fa…2a11` (hash conferido no dispositivo). Na fixa, seis opções de referência ligadas e `streamrangehint` desligado: ABBA **54,67 → 54,99**, BAAB **54,52 → 54,81 FPS SF**. Câmera e avanço de frames confirmados nas oito janelas de 30 s. Intervalos de pelo menos 1,5 períodos de tela **643/6.549 (9,82%) → 607/6.585 (9,22%)**; p95 agrupado **33,372 → 33,367 ms**. O ganho apareceu nas duas ordens, mas é pequeno e não leva o p95 a um ciclo. Manter experimental. Evidência: `grouped-rk-20261203-195429/fixed-20261203-195925-808/{summary.txt,results.csv,*-present-ns.txt}`.

**`groupedlightupload`, regressão visual no Mali:** as quatro cenas passaram nos três modos: 19 quadros RGBA idênticos ao controle (ilha, treino, água e 16 posições da intro). A repetição voltou às 216 chamadas separadas e aos mesmos 1.740 vec4. Os testes de atores apoiados passaram nos três modos. Resultados: `grouped-rk-20261203-195429/{island,00_Training,water,00_Intro}-{record,candidate,repeat}.txt` e `based.txt`.

**Envio agrupado de luzes, primeira observação no Mali (APK distinto):** depois da série de `streamrangehint`, o probe EGL da ilha registrou **216 chamadas separadas → 72 chamadas agrupadas** em `glUniform4fv`, nos dois casos **1.740 vec4 ativos** e zero divergências entre o tamanho enviado e `uLightCount`. O contador considera apenas localizações ativas das luzes, após a inicialização. Isso verifica o caminho de renderização real; não mede ganho de FPS. `grouped-rk-20261203-195429/island-{record,candidate}.txt`.

**Fixa a quente, oito janelas válidas de 30 s:** `streamrangehint` passou de **54,20 para 54,88 FPS SF** (+0,68 no mesmo APK). O ganho apareceu nas duas ordens: ABBA **54,24 → 54,81** e BAAB **54,16 → 54,96**. A câmera foi verificada antes e depois de cada janela, com avanço de frames. Nos timestamps brutos, intervalos de pelo menos 1,5 períodos de tela: **691/6.501 (10,63%) → 609/6.582 (9,25%)**; p95 agrupado **33,380 → 33,371 ms**. Ainda faltam **5,12 FPS** para 60, e o p95 continua em dois ciclos. Manter a opção experimental, sem somar esse ganho ao de outros APKs. `streamrange-soak-dec03/fixed-20261203-194821-412/{results.csv,summary.txt,*-present-ns.txt}`, `summarize-fixed-present-dec03.py`.

**Comparação visual completa no Mali:** treino (1 quadro), água (1) e intro (16 posições) passaram em controle/candidato/repetição com a biblioteca do APK `streamrangehint`. Somando a ilha já conferida: **19/19 quadros RGBA idênticos byte a byte**. O teste de atores apoiados também passou nos três modos. Capturas da câmera fixa em `streamrange_194327_fixed_{1_1,2_0}.png`; logs `streamrange-dec03-{00_Training,water,00_Intro}-{record,candidate,repeat}.txt` e `streamrange-dec03-based.txt`. A verificação temporal no Retroid continua separada.

Com o APK b13 `e4f5869c…88867`, na vista fixa da ilha (640×480, VSync), mantendo as outras seis opções ligadas: as quatro janelas de 10 s na ordem BAAB deram **54,25 → 54,75 FPS apresentados** (médias dos valores arredondados por janela); engine **53,58 → 54,01 FPS**. P95 SF **33,37–33,38 → 33,39 ms**. A câmera estava em `PlayerWalking` na posição de referência; as capturas do controle e do candidato foram inspecionadas. Nos traces separados, CPU em `DX_RenderTranslucent`: **0,587–0,590 → 0,539–0,545 ms** por passe. Jobs do jogo no Mali: **8,81–8,82 → 8,81–8,84 ms** por intervalo. A redução de aproximadamente 0,05 ms no passe não resolve a perda de um ciclo da tela no p95. Fonte: `streamrange_194327_fixed_*`, `streamrange_194327_fixed-{cpu-stages,main,gpu}.txt`. Medições de 30 s em série separada.

### Ponto de retomada — `v0.7.1.1-beta` (`f702e7b`), 2 de dezembro

**Variante pronta: `opt groupedlightupload 0|1` (Android, padrão 0).** APK ARM64 compilado com PGO b13 e `-Werror`: `f702e7b-groupedlightupload.apk`, SHA-256 `58c8e8fa5c6276a9fd90597aed17edea6a90a9e745fecb755a697363accd2a11`. Com `n` luzes, o controle envia três blocos de `n` vec4; o candidato envia os mesmos blocos consecutivos em uma chamada `glUniform4fv` com `3*n` vec4. A contagem é enviada separadamente nos dois modos. A variante mantém a ordem e até 32 luzes; os programas agrupados são compilados na primeira ativação, antes da janela medida, com fallback individual ao programa original se o driver não compilar a variante.

Teste fora do aparelho: `check-grouped-light-egl.py` (ANGLE/D3D11, Intel) compilou e vinculou os pares controle/candidato dos 12 programas gerais (clip por software) e do shader `LIT_LIGHTMAP`. Na sequência de contagens `0,1,7,32,3,16,1,0` por par, cada vec4 ativo lido do driver coincidiu bit a bit com a entrada; **104/104 pares RGBA** coincidiram e a iluminação alterou a imagem nos 13 pares de programas. Fontes GLSL testadas conferidas byte a byte na `libmain.so` do APK; `scene_pixels` ARM64 vinculado contra essa biblioteca. Evidência: `grouped-light-egl-result.txt`. Ainda não medido no Mali. Ao reconectar o RK, concluir **primeiro** o A/B de FPS de `streamrangehint` no APK próprio. Depois testar `run-scene-pixels.ps1 -Apk <apk> -Option groupedlightupload` e `measure-island-fixed.ps1 -OutputDirectory <dir> -Toggle groupedlightupload -WithActorIndex -ReloadEachWindow` no APK agrupado.

**Onde a CPU gasta tempo ao enviar luzes na vista fixa:** nas duas coletas `four-tail-063032`, 32/37 e 55/62 amostras com `UberShader::setDynamicLights` na pilha da submissão opaca apontaram para as três chamadas `glUniform4fv`. A desmontagem de `fourcandidates-symbols.so` identifica os PCs `0x174d54`, `0x174d64` e `0x174d74`: respectivamente posição/raio (39 amostras), cor (21) e direção/cone (27). São 87 de 1.142 amostras da submissão opaca; esse custo inclui o driver. Isso favorece testar a redução de chamadas de upload antes de otimizar o laço que copia os floats. Não é ganho medido de FPS nem indicação para reduzir o número de luzes. Reprodução: `rk-opaque-light-sites.py` com `llvm-nm.exe`, a biblioteca com símbolos e os dois `.pftrace`; contagens em `rk-opaque-light-sites.txt`.

**`streamrangehint`, primeira verificação no Mali:** com a biblioteca b13 `e4f5869c…88867`, o probe da câmera fixa leu os índices diretamente do EBO e conferiu os limites enviados ao GLES. Em 110 desenhos indexados (aquecimento + quadro medido), controle/candidato/repetição usaram `glDrawRangeElements` **104/110/104** vezes, com **zero divergências**. Quatro dos seis desenhos adicionais tinham índices fora de ordem. O quadro RGBA da ilha coincidiu byte a byte nos três modos. Evidência: `range-coverage-115844/island-{record,candidate,repeat}.txt`. A conexão USB caiu durante a bateria das demais cenas; ainda não há FPS do candidato nem validação completa de regressão. Na tentativa de retomar o BAAB do lightmap, o processo do jogo existia, mas o launcher do aparelho estava em primeiro plano e o jogo não consumiu os comandos. Nenhuma janela dessa tentativa entrou na série.

Nos perfis anteriores da **submissão opaca** (`four-tail-063032_{1,2}`), o frame de engine mais próximo da amostra foi `drawStaticIndexed` ou `drawStaticRanges` em **390/569** e **363/573** amostras; `setDynamicLights` em **37/569** e **62/573**. Isso localiza custo de submissão incluindo chamadas ao driver; não mede tempo de GPU nem atribui a `streamrangehint` o custo de todas as chamadas. `rk-opaque-sites.{py,txt}` (fase selecionada: `DX_BSPOpaqueSubmit`).

**`bakedlightmapshader`, fixa de 30 s:** o ABBA completo (`baked-verified/fixed-20261202-113429-558`, janelas 1–4) deu **51,59 → 52,21 FPS SF** com as outras seis opções fixas. Pelos timestamps de apresentação, **502/3.094 → 465/3.131 intervalos** duraram pelo menos 1,5 períodos de tela (**16,22% → 14,85%**); p95 agrupado **33,40 → 33,38 ms**. Posição/orientação verificadas pelo runner nos dois extremos de cada janela. A ordem BAAB foi interrompida após a primeira janela; o resultado não confirma ganho nas duas ordens. `streamrangehint` tem APK b13 compilado (`e4f5869c74e9cfa496aaecb8e15443305f5f17d95f794b1b12f3b3cf48f88867`); o aparelho saiu do ADB antes da execução do probe.

**Overrides no jogo em primeiro plano:** as duas coletas `four-tail-063032_{1,2}` contêm, respectivamente, 5.423 e 5.467 amostras da thread da simulação. A pilha passou por `nativeCheckEnemyPresence` em **73/77** amostras, `nativeDeusExDecorationTick` em **44/41**, `nativeDeusExMoverTick` em **2/4**, e `nativeDeusExPlayerViewFlash` em **1/0**. `nativePatrollingPickStartPoint` não apareceu; ausência em amostragem não comprova fallback. Símbolos resolvidos com `fourcandidates-symbols.so`. Isso comprova execução, nessas coletas do jogo, de quatro das cinco implementações nativas não vinculadas no probe; não usar as contagens de dispatch do probe para estimar seu custo no jogo. Evidência: `four-tail-normal-overrides.txt`.

**Referência verificada na vista fixa: 46,59 → 53,59 FPS apresentados** com o conjunto de seis, em oito janelas válidas de 30 s (ABBA **46,53 → 53,48**, BAAB **46,66 → 53,71**). A oitava janela substituta (`six-verified-window8/fixed-20261202-112505-335`) deu **53,49 FPS**, p95 **33,39 ms**; do quadro 70.990 ao 72.730, yaw/pitch iguais nos dois extremos. A leitura original dessa janela foi excluída. As quatro janelas ativas tiveram p95 de **33,39 ms**. Faltam **6,41 FPS** e cerca de **2 ms** no intervalo médio de apresentação para chegar a 60; reduzir a média sem eliminar os quadros de dois refreshes não resolve a cauda.

**Critério de aceitação: 60 FPS apresentados na vista fixa da ilha.** Medir no RK3566 com VSync a 640×480, jogo e simulação ativos, em `(-4717.8, 10461.1, -256.2)`, yaw/pitch `57332/853`. A decisão se baseia nas janelas do SurfaceFlinger dessa câmera, com p95 contra os 16,67 ms do display. A caminhada é diagnóstico secundário. Com seis opções, o primeiro bloco ABBA com câmera conferida nos dois extremos passou de **46,53 → 53,48 FPS SF**. No BAAB, a oitava captura terminou em yaw `56367`; excluir a leitura mesmo que o script SF tenha produzido uma média. Como cada janela recarrega o mapa, repetir apenas a janela inválida, documentando a substituição. Evidências: `six-verified/fixed-20261202-111801-283`.

**Oportunidade de CPU identificada na própria vista fixa:** das 58 amostras de `drawStaticRanges` no passe translúcido dos traces `four-tail-063032`, **45** chegaram ao PC `0x320a90`. A desmontagem AArch64 da biblioteca com símbolos confirma `bl glDrawElements@plt`; somente cinco chegaram ao `glUnmapBuffer` e três ao `glMapBufferRange`. O hint `bsprangehint` atual só cobre o EBO preparado para os lotes opacos. Se testar o outro caminho, calcular limites de fato nos ranges não vazios, sem presumir que estão ordenados, sem reordenar nenhuma primitiva. `rk-translucent-range-sites.{py,txt}`, `rk-translucent-range-lines.txt`.

**Seis opções juntas (cinco de renderer + `indexallactors`, mesmo APK b13):** caminhada ABBA **52,43 → 54,44 FPS SF** (engine 52,45 → 54,88; p95 SF 33,35 → 33,35 ms), BAAB **52,41 → 52,78 FPS SF** (engine 52,52 → 53,01; p95 SF 33,41 → 33,38 ms). Oito passagens em `PlayerWalking`. Na fixa em quatro janelas de 10 s, **46,65 → 52,70 FPS SF**, engine **46,51 → 52,44**, p95 SF 33,38–33,40 ms. Capturas da ilha inspecionadas. Nos traces do candidato, 317 de 635 intervalos excederam 16,67 ms só de CPU; os jobs do jogo no Mali foram de **12,25–12,28 → 8,83–8,84 ms** por intervalo. `six-{110957,111109}-summary.txt`, `six_110957_fixed_*`, `six-{overbudget,mali-jobs}.txt`.

Descartar o ensaio de 30 s `sixheat_111451`: na verificação da quarta janela a posição ainda era a da doca, mas a câmera havia passado de yaw/pitch `57332/853` para `56442/596`. Para repetir com o mesmo trecho de simulação em todas as janelas, `tests/android/measure-island-fixed.ps1 -ReloadEachWindow` recarrega o mapa antes de cada janela e exige um estado novo da câmera antes e depois da medição.

**Próximo shader em A/B:** `bakedlightmapshader` restringe a especialização aos desenhos com textura + lightmap sem luz dinâmica (`flags=3`, 39 de 134 draws no probe da ilha). As operações de cor e gamma não mudam. O custo extra de alternar programas também conta; exigir contagem GLES de uso, RGBA idêntico e SF no aparelho antes de manter a variante.

No APK b13 `db4c5eeceee66661aff545950f6495e33b113d30b9019a28eada4b35eb5b4305`, a opção foi usada em **0/78/0** dos 269 desenhos do probe da ilha em controle/candidato/repetição, incluindo aquecimento. Os 19 quadros das cenas coincidiram byte a byte; apoios aprovados nos três modos. Nas quatro janelas de 10 s da vista fixa, **52,40 → 53,65 FPS apresentados** e **52,14 → 53,71 FPS do engine**. P95 SF **33,38–33,40 ms**. Nos traces separados, jobs do jogo no Mali **8,81–8,85 → 8,00–8,02 ms**, CPU da principal **16,81–16,86 → 16,70–16,73 ms**. O shader reduziu tempo no Mali, mas 53–54,5% dos intervalos do candidato excederam 16,67 ms só de CPU. Capturas da ilha inspecionadas. `baked-coverage-112552`, `baked-112552-{pixels,based}.txt`, `baked_112552_fixed_*`, `baked-{gpu-cpu,main-cpu}.txt`. A série térmica interrompida pelo USB após uma janela não é confirmação.

**Resultado isolado de `indexallactors` na fixa (USB):** no APK do teste, mantendo as cinco opções do renderer ligadas, **53,40 → 53,55 FPS apresentados** nas janelas de 10 s e **53,34 → 53,49 FPS do engine**. Nas oito janelas de 30 s: ABBA **53,11 → 53,39**, BAAB **52,82 → 53,88 FPS SF**. P95 SF **33,38–33,39 ms** nos dois modos, temperatura **66,25–70,00 °C**. A diferença na fixa tem o mesmo sinal nas duas ordens, mas varia em magnitude; na caminhada o sinal muda. Nos traces separados, CPU dentro de `DX_Tick`: **4,639/4,613 → 4,600/4,430 ms**. As capturas da ilha foram inspecionadas. Manter experimental, desligado por padrão; medir as seis opções juntas antes de atribuir ganho ao conjunto. `allindex_usb_110200_*`, `allindexheat_110433_*`, `allindex-usb-tick-cpu.txt`.

**Diagnóstico de VM (fora do jogo em primeiro plano):** `inspect-rk-overrides.cc`, ligado à biblioteca exata do APK, carregou ilha e treino em processos separados, avançou um tick e consultou as funções já vinculadas. Nos dois mapas, `PickStartPoint` teve os 355 bytes esperados, mas FNV-1a do bytecode carregado `7ed55d889ea34e85` (registrado: `b45989be0204541a`); `guard_match=0 bound_override=0`. O mesmo fallback ocorreu nas outras quatro funções inspecionadas. Isso explica por que o probe de ticks contou bytecode dessas funções; não prova que a inicialização pelo launcher produza os mesmos handles. `src/core/object.cc` converte referências do pacote em handles/índices durante a leitura antes da verificação do hash. Não trocar os hashes registrados a partir desse probe. `inspect-overrides-{01_NYC_UNATCOIsland,00_Training}.txt`.

**`indexallactors`: tick mais curto, sem ganho de apresentação confirmado.** Mesmo APK b13 `20ae1c656f5b3d89303c5daa6978af9f38dfc760eff984a73ac29417645f1419`, cinco opções de renderer ligadas nas duas variantes. Caminhada ABBA **54,43 → 54,00 FPS apresentados** e BAAB **53,60 → 53,96**. Tick do engine **5,26 → 5,17** e **5,44 → 5,06 ms**; FPS do engine **54,50 → 53,97** e **53,72 → 54,71**. P95 SF **33,35 → 33,37** e **33,37 → 33,39 ms**. As oito passagens terminaram em `PlayerWalking`; capturas da ilha inspecionadas. `allindex-{080413,080534}-summary.txt`.

Com a opção ligada, os três modos de apoios passaram. Os snapshots dos atores em 120 ticks da ilha coincidiram byte a byte com o controle e a repetição (`allindex-sim-*`, SHA-256 `371e0e22393d8b7a02fc605165ecd989d05e686122299f39d947997510b6458a`). Após reconectar o RK3566 por USB, `test-allindex-unit-usb.ps1` executou `allindex-unit 'AllActors*'` com a `libmain.so` do APK: **35 verificações em 2 testes, todas aprovadas** (`allindex-unit-results.txt`). O caso de mudança de tag, destruição e spawn durante `foreach AllActors` conferiu a sequência dos atores e o valor nulo na saída nos dois modos. A primeira série fixa foi interrompida após duas janelas (52,85 no candidato e 51,94 no controle); excluir o par. A repetição USB usa nova série de 10 s e oito janelas de 30 s no mesmo APK, com as cinco opções de renderer ativas.

**Cinco opções na fixa, confirmação concluída:** mesmo RK3566 via Wi-Fi. Em oito janelas de 30 s, ABBA **45,67 → 52,09**, BAAB **45,69 → 52,01 FPS apresentados**. Média por modo **45,68 → 52,05**, p95 SF **33,39–33,41 → 33,38–33,39 ms**. Nas quatro janelas de 10 s: **45,64 → 52,80 FPS SF**; engine **45,65 → 52,96**. Capturas da câmera fixa inspecionadas. `fivecandidates_wifi_075213_*`, `fivecandidates-soak/fixed-20261202-075451-570/results.csv`. A meta é 16,67 ms; o conjunto permanece experimental.

Nos traces separados, execução da principal **18,21–18,55 → 16,73–17,03 ms** por intervalo; **52–63%** dos intervalos com as cinco opções ainda excederam 16,67 ms só de CPU. Jobs do jogo no Mali **12,27–12,29 → 8,84–8,87 ms**, em parte simultâneos à CPU. Resultados `fivecandidates-{frame-cpu,mali-jobs}.txt`.

**Próximo A/B de CPU: `opt indexallactors 0|1`.** Nos dois perfis `four-tail-063032`, todas as 46 amostras próprias de `vm::iterate` durante o tick tinham `nativeAllActors` como chamador. O candidato reutiliza o índice de slots por classe de `CycleActors` e verifica a tag e a extensão da lista a cada retomada. Não substitui nenhum script. Diagnóstico independente, sem renderer: `five-dispatch-080008` contou 1.821.089 entradas observáveis em `Frame::step` nos 120 ticks da ilha após aquecer 30; 745.856 em `ScriptedPawn.Patrolling.PickStartPoint`. Repetição idêntica. Essa contagem mede chamadas, não tempo ou FPS da caminhada. O mesmo diagnóstico GLES viu de 1 a 16 luzes nos 72 draws especializados da ilha, sem um único número de luzes dominante.

**Conjunto de cinco no mesmo APK b13:** as oito caminhadas terminaram em `PlayerWalking`. ABBA **51,20 → 53,61 FPS apresentados** (engine 51,30 → 54,09, p95 SF 33,38 → 33,37 ms); BAAB **53,20 → 52,74** (engine 52,99 → 53,05, p95 SF 33,38 → 33,42 ms). Apesar da redução de 110 → 92,5–93 draws, o ganho na caminhada não se repetiu nas duas ordens. Os 19 quadros do probe EGL `-Option all` coincidiram com a referência e a repetição. Artefatos `fivecandidates-{074641,074754}-summary.txt`, `fivecandidates-scene-pixels.txt`. Na fixa, a conexão USB caiu após a primeira janela completa; excluir a série parcial do A/B e repetir todas as janelas via ADB Wi-Fi no mesmo serial físico.

**Shader dinâmico confirmado a quente, ainda experimental:** nas oito janelas de 30 s da vista fixa (`litmapheat_073918`), as quatro opções anteriores ficaram ligadas e só `litlightmapshader` variou. ABBA **51,84 → 53,86**, BAAB **51,74 → 54,22 FPS apresentados**; média das quatro janelas por modo **51,79 → 54,04 FPS** (+2,25). P95 apresentado **33,36–33,39 ms**, temperatura 75,6–78,8 °C. Ganho nas duas ordens da fixa e da caminhada, mas sem 60 FPS sustentados. A série seguinte compara as cinco opções juntas contra as cinco desligadas no mesmo APK e mantém PGO b13. O novo modo `-Option all` do probe EGL inclui as duas variantes de shader.

**Resultado `tickclassfirst`:** na vista fixa a quente (`tickclassheat_071756`, oito janelas de 30 s), ABBA **52,46 → 52,27 FPS SF** e BAAB **52,18 → 52,99**. O tick ficou mais barato, mas a apresentação não melhorou nas duas ordens, nem na caminhada. **Experimento retirado.** O probe da ilha comparou byte a byte 120 ticks de 20 ms entre controle, candidato e repetição, incluindo posição, velocidade, rotação, dono, base, física, timers, animação, estado e ação latente dos atores. SHA-256 `371e0e22393d8b7a02fc605165ecd989d05e686122299f39d947997510b6458a`. Só nesse probe foi desativado o limite de IA por relógio para permitir a comparação determinística. Os três modos de apoios também passaram com a variante explicitamente ativa. Artefatos `tickclass-sim-*`, `tickclass-on-based-*`, `check-tickclass-simulation.ps1`.

**Por que o compositor repete quadros na vista fixa:** em oito traces, cada ciclo completo do SurfaceFlinger sem `latchBuffer` inspecionou a camada do jogo, e todas as verificações dessa camada no ciclo retornaram `fence unsignaled`. No conjunto de quatro, isso ocorreu em **99/384 e 102/384** ciclos no controle e **79/384** em cada captura com as opções ativas. Nos quatro traces `tickclass_fixed_*`, 78–79 de 383–384 ciclos. Reprodutor `rk-sf-latch.py`, saída `rk-sf-latch-summary.txt`. A cerca indica que o buffer ainda não estava pronto na verificação; não distingue submissão tardia pela CPU de duração do trabalho na GPU. O FrameTimeline deste sistema mostrou só a trilha do compositor, sem tokens de superfície do jogo.

**Em avaliação: `opt litlightmapshader 0|1`.** Foram 36 desenhos de textura + lightmap + iluminação dinâmica entre 134 desenhos no probe da ilha. Testar uma variante de fragmento com os mesmos flags (`19`) em tempo de compilação, conservando o cálculo de luz, gamma e vertex shader. Não selecionar no MRT, recorte, lightmap suave, alpha test ou canvas multitextura. O runner exige uso real do programa na ilha, referência e repetição RGBA e os 19 quadros de cena antes dos benchmarks. As quatro opções anteriores ficam ativas nos dois modos; `tickclassfirst` e o cache ampliado da VM foram retirados.

**Primeiro A/B do shader dinâmico:** APK b13 SHA-256 `a0a4b957e8df768fec075e77721e7253ddacbb9e4f6f6158eb1429988f7df2cb`. O probe GLES observou 0/72/0 desenhos com o programa especializado em controle/candidato/repetição (269 draws incluindo aquecimento). Os 19 quadros comparados no Mali foram idênticos, probe de apoios aprovado nos três modos, capturas da ilha inspecionadas. Nas janelas de 10 s da vista fixa: **49,74 → 53,90 FPS apresentados**, engine **49,78 → 53,60 FPS**, p95 SF ≈ 33,39 ms. Caminhada ABBA **52,75 → 53,61**, BAAB **52,75 → 54,06 FPS SF**; engine 52,74 → 53,62 e 52,99 → 54,35; p95 SF 33,41 → 33,37 e 33,44 → 33,36 ms. As oito passagens terminaram em `PlayerWalking`. `litmap-{073338,073455}-summary.txt`, `lit-coverage-073019`, `litmap-scene-pixels.txt`, `litmap-functional.txt`. A confirmação a quente usa oito janelas de 30 s. Retroid ausente no ADB.

Nos traces separados `litmap_fixed_*`, os jobs do jogo no Mali passaram de **11,81–11,83 → 8,84–8,89 ms** por intervalo de tick. A parte com job pendente **sem execução da principal** caiu de 2,82–2,83 para 1,76–1,90 ms; a parte simultânea passou de 8,99–9,01 para 6,99–7,08 ms. Essas parcelas medem intervalos de submissão, não ciclos ativos de shader. Ciclos do compositor sem novo buffer: 80/384 e 84/383 no controle, 66/384 e 71/384 no candidato. Usar `tests/android/mali_job_budget.py`, `rk-sf-latch.py`, resultados `litmap-cpu-gpu-overlap.txt` e `litmap-latches.txt`.

Para repetir a vista fixa com o APK já instalado, jogo em primeiro plano e VSync a 640×480: `.\tests\android\measure-island-fixed.ps1 -OutputDirectory "$env:LOCALAPPDATA\Temp\opencode" -Toggle litlightmapshader`. O script usa ABBA/BAAB, mantém as demais opções de renderer ligadas e grava FPS/p95 e estado da câmera em diretório novo. Para medir o conjunto, passar `-Toggle bsprangehint,canvasmultitex,lightscanprefetch,staticlightshader,litlightmapshader`. Não somar os ganhos de séries distintas.

**Validação dos quatro no Mali:** `tests/android/run-scene-pixels.ps1 -Apk <APK> -Option combined` passou nos **19 quadros** (incluindo 16 posições de câmera da intro), com repetição do controle. No teste separado do canvas, as duas configurações produziram RGBA idêntico com gamma 1,00 e 0,74; **40 → 17 draws** por sequência. Saídas `fourcandidates-{scene-pixels,canvas}.txt`. O probe funcional do mesmo APK passou nos três modos.

**Origem do custo no passe translúcido:** duas coletas simultâneas de Perfetto e Simpleperf com as quatro opções ativas, câmera fixa, `cpu-clock:u` a 700 Hz. Reprodutores locais: `profile-rk-tail.ps1` e `rk-profile-phase.py LLVM_NM fourcandidates-symbols.so four-tail-063032_1.pftrace four-tail-063032_2.pftrace`. Build ID `2c87a61baa1ee43dde3de316507024a5e7b41461`. Sem amostras perdidas. No interior de `DX_RenderTranslucent`, 95/120 e 88/122 amostras próprias estavam no driver Mali. Em 27/27 e 28/30 amostras com `GLRenderDevice::texture` como primeiro chamador do engine, o PC `0x1d01cc` mapeou para `texture_cache.cc:233`, **`glTexSubImage2D` ao reutilizar uma textura procedural**. A busca/upload de texturas teve 12,7–17,1 amostras por 100 quadros acima de 16,67 ms de CPU, contra 0,8–2,1 nos quadros dentro do orçamento. No tick, `Frame::step` teve 206/921 e 197/921 amostras próprias. São amostras sob profiler, não FPS de apresentação. Perfis brutos e estado da câmera em `four-tail-063032*`.

**Descartado: `opt redefineprocedural`** (APK b13 SHA-256 `795d51a8f5f6fb3553e5ef59ba0dfd53b76fc71d4096c00fae5403fbac460634`). Ao reutilizar cada um dos três slots de textura, a variante enviava os mesmos pixels, nas mesmas dimensões e cadência, via `glTexImage2D` em vez de `glTexSubImage2D`. Com as quatro opções anteriores ligadas, a CPU no passe translúcido ficou em **0,582–0,583 → 0,588–0,591 ms**. Em quatro janelas de 10 s na câmera fixa: **50,95 → 50,75 FPS apresentados**, engine 50,77 → 50,40; p95 SF ≈ 33,4 ms. Nas caminhadas ABBA e BAAB: **52,81 → 52,80** e **53,55 → 53,60 FPS apresentados**; engine 52,84 → 53,17 e 53,35 → 53,49. P95 SF 33,37 → 33,52 e 33,42 → 33,38 ms. Nenhum ganho repetível. Código retirado; não gerar PGO.

Os **49 quadros** (16 da ilha, 16 submersos, 16 da câmera da intro e um de treino) coincidiram byte a byte no Mali com repetição do controle. A contagem independente de chamadas GLES confirmou **14 subimagens → 14 redefinições** em cada uma das duas sequências de água; portanto o teste exercitou a mudança. As oito caminhadas terminaram em `PlayerWalking`; capturas da ilha inspecionadas, probe de apoios aprovado nos três modos. Artefatos: `redefine-{064030,064147}-summary.txt`, `redefine_fixed_*`, `redefine-translucent-cpu.txt`, `redefine-scene-pixels.txt`, `redefine-functional.txt`, `redefine-coverage-064606`. O probe anterior de **armazenamento imutável** reconheceu zero uploads nos dois modos (`proc-storage-*`) e não mede o desempenho dessa alternativa.

**Investigação da VM, `propstream-065202`:** o APK de diagnóstico (`b00b45a5c53b5d8565b7741d571c942faaa2e20ae437b1843c30b7c79334dff5`) registrou handles e o resultado de cada consulta ao cache de propriedades: duas vistas fixas e duas caminhadas em `PlayerWalking`. Com as primeiras 32.768 leituras usadas para aquecimento, restaram **1.117.383 consultas**. Zero divergências do replay nos slots de estado conhecido; nos slots ainda não observados o replay pode contar uma falta a mais que o jogo. Com 1.024 entradas, **9,15–9,20%** de faltas simuladas; com 2.048, **4,59–4,70%**; com 4.096, **2,63–2,66%**. Mantendo 1.024 entradas, misturar os bits com XOR piorou para 10,38–10,56%; hashing multiplicativo deu 8,94–9,01%. Comandos: `capture-property-stream.ps1` e `replay-property-stream.py <arquivos .bin>`; resultados `propstream-065202-summary.txt`. Não usar o APK instrumentado para FPS.

**A/B `opt vmlargepropcache 0|1`:** retirado o gravador de handles; comparar 1.024 (padrão) e 4.096 entradas, 16 e 64 KiB, no mesmo APK b13. As duas configurações usam o mesmo despacho e a mesma verificação do handle completo. Trocar o tamanho limpa o cache ativo; invalidações normais continuam atendendo ao tamanho selecionado. O custo de um cache maior na CPU ARM precisa ser medido, não inferido da redução de faltas no replay.

APK b13 `fb1bc0e03eabd4bf56237b3f6ce4c15d18359ce9e95dea5949ed851e435990a2`: caminhada ABBA **53,61 → 52,41 FPS apresentados**, BAAB **52,41 → 52,41**. Engine **53,42 → 52,67** e **52,70 → 52,65**; tick **5,30 → 5,47 ms** e **5,28 → 5,39 ms**; p95 SF entre 33,36 e 33,44 ms. Oito passagens em `PlayerWalking`. Na vista fixa, quatro janelas de 10 s: **50,50 → 51,80 FPS SF**, engine **50,25 → 51,56**, p95 SF ≈ 33,4 ms. Nos traces separados, o tick usou 4,395/4,481 ms de CPU no controle e 4,411/4,346 no candidato; HUD de script 1,010/1,008 → 0,968/0,979 ms. Confirmar a fixa em oito janelas de 30 s antes de concluir. Não há ganho de caminhada.

O teste de colisão (`34332` e `35356`) conferiu valor, lvalue, avanço do bytecode e invalidação após mudança de offset, inclusive ao alternar tamanhos. As 62 verificações `[vm-step]` passaram com a biblioteca do APK. Probe de apoios aprovado nos três modos; capturas da ilha inspecionadas. Reprodutores e resultados: `vm-cache-switch.cc`, `check-vm-cache-switch.ps1`, `vmcache-functional-070240`, `vmcache-{065702,065818}-summary.txt`, `vmcache_fixed_*`, `vmcache-tick-hud-cpu.txt`.

**Decisão: retirar `vmlargepropcache`.** Na confirmação de 30 s por janela (`vmcacheheat_070309`), a vista fixa deu **51,86 → 51,61 FPS** em ABBA e **51,87 → 52,28** em BAAB. P95 SF 33,38–33,39 ms, 75,6–78,8 °C. A melhora da série curta não se repetiu nas duas ordens, nem na caminhada. Restaurados o cache de 1.024 entradas e a máscara constante, sem gravador de handles.

**Novo A/B: ordem dos testes de ator ocioso (`tickclassfirst`).** Nos dois perfis completos `four-tail-063032`, 440 amostras próprias caíram em `World::tick`, 102 na linha do teste de `stateFrame`. Em três snapshots da ilha após 30, 60 e 90 ticks, o probe `rk-idle-gates.cc` avaliou as duas ordens sobre os mesmos atores: 766/771/771 candidatos, 463/468/468 elegíveis para `tickActor`, zero divergências. Entre 441 e 446 atores tinham uma função de tick de classe ativa. Antecipar a verificação de Pawn/Mover e da função de classe evita consultar o estado e as propriedades desses atores. Não mantém cache entre quadros. Na varredura isolada, 533–791 → 102–142 µs; esses tempos não medem a caminhada nem o engine. APK de desempenho e A/B no aparelho em andamento, quatro opções de renderer fixas em 1 e cache de propriedades original.

No mesmo APK b13 (`3a444106d4e22db5836ae7f5b266e00417780dee618632c931759e29bfaa932a`), a caminhada deu **52,80 → 53,20 FPS SF** em ABBA e **52,80 → 52,80** em BAAB. Engine 52,85 → 53,61 e 52,97 → 52,67; tick 5,31 → 5,16 e 5,41 → 5,34 ms. P95 SF 33,40 → 33,36 e 33,37 → 33,36 ms. Todas as oito passagens em `PlayerWalking`. Na vista fixa, quatro janelas de 10 s: **50,90 → 52,15 FPS SF**, engine 50,69 → 51,80; p95 SF 33,39 → 33,40 ms. Nos traces separados, CPU em execução dentro de `DX_Tick`: **4,412/4,522 → 4,317/4,335 ms**. Capturas inspecionadas. `tickclass-{071210,071327}-summary.txt`, `tickclass_fixed_*`, `tickclass-tick-cpu.txt`. A confirmação de 30 s está em andamento; não somar o ganho curto à média das quatro opções.

**Estado atual:** na vista aberta do RK3566, quatro opções juntas (`bsprangehint`, `canvasmultitex`, `lightscanprefetch`, `staticlightshader`) deram **46,65 → 51,61 FPS apresentados** em oito janelas de 30 s (+4,96 FPS). Na caminhada, **52,41 → 54,44** na ordem ABBA, mas **52,36 → 52,41** na BAAB. O p95 apresentado continua perto de 33,4 ms e não há 60 FPS sustentados. Nenhuma opção promovida a padrão; falta a validação em movimento no Retroid. PGO de referência: b13.

**Conjunto de quatro, mesmo APK `02826ecf…bee18`:** cache de visibilidade e índice de espelhos ligados nas duas variantes, VSync a 640×480. Na vista fixa a quente, ABBA **46,64 → 51,30** e BAAB **46,67 → 51,92 FPS** (médias de duas janelas por modo/ordem); 75,6–78,1 °C. Nas quatro janelas separadas de 10 s, engine **46,19 → 50,16 FPS**, SurfaceFlinger **46,10 → 50,35 FPS**. Na caminhada, engine **52,21 → 54,92** e **52,25 → 52,52 FPS**, oito passagens em `PlayerWalking`; p95 SF **33,41 → 33,39 ms** e **33,37 → 33,38 ms**. Capturas da ilha inspecionadas.

Nos traces separados do SF, a CPU média da principal passou de **18,05–18,07 → 16,68–16,71 ms**; **48,4–49,7%** dos quadros do candidato ainda excederam 16,67 ms só de CPU. Os intervalos de jobs Mali do jogo passaram de **12,26–12,29 → 11,82–11,83 ms**. Evidências: `fourcandidates_heat_062108_*`, `fourcandidates_fixed_*`, `fourcandidates-{061612,061725}-summary.txt`, `fourcandidates-{frame-cpu,mali-jobs}.txt`. O parser da caminhada passou a aceitar `moverCollect=-0.00`, que impedia a leitura da quarta passagem de `061612`; nenhum dado bruto foi alterado.

**Descartado: índices de 16 bits no BSP.** Mesmo APK e `bsprangehint=1`; lotes com índices até 65.534 usavam 16 bits, os demais permaneciam inteiros em 32 bits. Na caminhada, controle → candidato deu **52,03 → 52,41 FPS** na ordem ABBA e **52,85 → 52,03** na BAAB. Na câmera fixa, **48,19 → 48,40 FPS**; p95 ≈ 33,4 ms e submissão opaca principal **2,249 → 2,237 ms**. Não se justifica manter dois formatos por esse resultado. O teste de apoios passou nos três modos. As imagens da ilha foram inspecionadas. No teste EGL do Mali com mistura de formatos, alinhamento, índice 65.535 e `bsprangehint` ligado/desligado, o framebuffer RGBA foi idêntico nas quatro combinações. O driver não oferece `GL_EXT_multi_draw_arrays`. Artefatos: `shortindex-{035729,035845}-summary.txt`, `shortindex-fixed-summary.txt`, `shortindex_fixed_*`, `shortindex-functional.txt`, `rk3566-index-format-test.{cc,txt}`, `rk3566-glcaps.cc`. Código do experimento retirado.

**Tempo de espera no início do quadro:** nos quatro traces `rangehint_fixed_*`, `DX_RenderBeginFrame` mediu 3,11–3,27 ms de relógio, mas apenas **0,62–0,63 ms de execução** da thread. No trace `2_1`, 299 quadros, foram 2,53 ms/quadro adormecida. Há slices aninhados `dequeueBuffer` (não somá-los); 92 esperas seguidas por despertar via Binder somaram 739 ms e 301 seguidas por despertar da thread do Mali somaram 18 ms. Não atribuir esses 2,53 ms à atualização de texturas ou a trabalho de CPU. Reprodutor: `rk-beginframe-sched.py`; saída: `rangehint-beginframe-sched.txt`.

**Descartado: invalidar profundidade/stencil antes do swap.** No mesmo APK com PGO b13 e `bsprangehint=1`, controle → candidato nas caminhadas: **52,80 → 52,04 FPS** (ABBA) e **53,60 → 52,02 FPS** (BAAB), no SurfaceFlinger. Na vista fixa, 10 s por passagem, **48,74 → 48,54 FPS**, p95 ≈ 33,4 ms. No Perfetto, o tempo médio de espera no início do quadro continuou em cerca de 2,55 ms nos dois modos. A cor da ilha foi inspecionada nas duas variantes e o teste de apoios passou nos três modos. A invalidação foi removida. Artefatos: `swapdepth-{041026,041142}-summary.txt`, `swapdepth_fixed_*`, `swapdepth-beginframe-sched.txt`, `swapdepth-functional.txt`.

**Orçamento real de CPU do jogo:** nos mesmos traces, entre inícios sucessivos de `DX_Tick`, a thread principal esteve **executando 17,88/17,92 ms** em média no controle (85% dos quadros acima de 16,67 ms de CPU) e **16,80/16,80 ms** com `bsprangehint=1` (48,5/48,6% acima). Isso exclui tempo adormecido e pronto para executar; não inclui o trabalho paralelo dos workers. Mesmo que toda a espera no início do quadro fosse eliminada, quase metade dos quadros medidos da variante já excedeu o orçamento de CPU. São traces separados da coleta SF, portanto não os usar como FPS de apresentação. Script `rk-present-cpu.py`, saída `rangehint-frame-cpu.txt`.

- Usar `master` em `C:\Users\Accorsi\.gemini\antigravity\scratch\OpenDE-Android`. Os resultados abaixo de 40 FPS mais adiante neste documento são históricos. Referências informadas para a versão atual: **53,65 FPS do engine** na caminhada da doca (60 quadros) e **43,04 FPS apresentados** na vista aberta (10 s). PGO b13, sincronização do hash durante swap e overrides da VM já estão na base.
- Na câmera da doca olhando para a ilha, o perfil de 5 s do controle PGO b13 registrou 5.944 amostras de ciclos, sem perdas. Na thread principal (4.643 amostras), `occludeView` teve 486 próprias, `polygonVisible` 144 e `occlude` 85. O log mostrou que o primeiro controle parado ficou com `bspvisibilitycache=0` e `movermirrorindex=0` ao sair do runner. Os **39,61 FPS** dessa coleta **não servem** de controle para uma variante com esses índices ligados. Aguardar confirmação do bridge e separar cache ligado (jogo) e desligado (diagnóstico).
- **Candidato isolado:** eliminar a zeragem prévia de 64 registros de arestas em `src/render/span_buffer.cc`; cada campo usado já é escrito antes da leitura. A projeção, os limites conservadores, a sequência de cobertura e as dimensões não mudam. ARM64/PGO: código de `polygonVisible` caiu de `0x1474` para `0xb94` bytes e o de `occlude` de `0xf10` para `0x4c8`. Só em `polygonVisible`, 22 amostras do controle mapeiam para a inicialização da estrutura local.
- **Equivalência no RK3566:** dois executáveis ARM64 com o mesmo gerador determinístico compararam 12.000 polígonos por versão. Incluem polígonos finos, degenerados, recortados pela tela, 64 vértices, máscara inicial parcial e linhas que cruzam palavras de 64 bits. Hash de visibilidade, spans emitidos, cobertura por pixel e sequência de tiles: `250b8bb156014dac` em ambas. O probe `run-based-actor-index.ps1` passou nos três modos ligado à biblioteca do APK candidato. Capturas da ilha com a mesma câmera inspecionadas no RK3566; Retroid ausente no ADB.
- **Artefatos locais** em `%LOCALAPPDATA%\Temp\opencode`: `f702e7b-span-{control,edges}.apk`, `span-f702e7b.perf`, `span-control-source-profile.txt`, `span-edges-probe.cc`, `span-edges-equivalence.txt`, `span-edges-functional.txt`, `span-control-island.png`, `span-edges-b1.png`. `measure-f702e7b-island.ps1` fixa mapa, câmera e opções; `bench-rk3566-span-round.ps1` instala por Wi-Fi e usa a conexão USB do mesmo RK para coletar, porque uma leitura Wi-Fi do SurfaceFlinger foi interrompida.

Primeiro par com configuração confirmada, ordem **candidato → controle**, câmera fixa na ilha. Cada célula tem 300 quadros de engine e uma janela de 10 s no SurfaceFlinger; HUD do jogo ativo, overlay de diagnóstico desligado. Valores abaixo apresentados como controle → candidato:

| `bspvisibilitycache` | `occ` (ms) | FPS apresentados | p95 apresentado (ms) |
|---|---:|---:|---:|
| 0 (recalcular BSP) | 3,72 → 3,68 | 41,41 → 41,84 | 33,45 → 33,44 |
| 1 (padrão Android, câmera parada) | 0,01 → 0,01 | 47,02 → 47,15 | 33,38 → 33,40 |

Na caminhada com `bspvisibilitycache 0`, primeira dupla do controle: `occ=1,46/1,46 ms`; candidato: `1,44/1,46 ms`. O primeiro dump de 60 quadros do controle continha apenas 39 intervalos utilizáveis na janela; não usar seu FPS de apresentação. A cópia local `bench-island-walk-early-sf.ps1` recolhe `--latency` logo depois do resultado do engine, **antes** das consultas de posição via ADB. No controle seguinte (`rk3566-island-walk-030045.json`), recuperou 59/60 intervalos: **52,80/52,90 FPS apresentados, p95 33,36 ms**. Os JSONs originais e logs `span{A,B}_fixed*_cache{0,1}-{bench,sf}.txt` distinguem o diagnóstico com cache desligado da configuração normal.

**Decisão — candidato de arestas retirado.** Na ordem inversa, cache desligado, o custo ficou em **3,69 → 3,69 ms**, a apresentação em **41,64 → 41,31 FPS** e o p95 em **33,43 → 33,43 ms**. Com cache ligado, **47,25 → 46,44 FPS** e p95 **33,40 → 33,39 ms**. Na caminhada, medianas da dupla com janela SF completa: **52,85 → 52,41 FPS**, p95 **33,36 → 33,38 ms** (`030045` e `030547`). Reduzir o código gerado não se traduziu em ganho repetível. Nenhum código de culling desse experimento fica na árvore. Sem novo perfil PGO: nenhum lote foi aceito.

**Próximo alvo medido:** com a câmera aberta fixa e o cache ligado, Perfetto encontrou 264 chamadas a `DX_OccludeView` (média 0,013 ms). Nas 528 submissões BSP opacas, a média foi **1,886 ms por passe**; preparo de ranges e upload de índices custaram **0,065 e 0,043 ms por passe**, respectivamente. `DX_CanvasFlush`: **1,267 ms** em 263 chamadas. Priorizar pilhas de `drawBatch`/driver na submissão opaca, identificando qual custo se repete entre lotes. Não atribuir todos os passes à vista principal: o trace inclui céu. Evidências: `span-open-bsp.perfetto-trace`, `span-open-bsp-slices.txt`, `measure-island-bsp-slices.py`.

### Submissão do BSP opaco — perfil do controle

Separando os descendentes de `DX_Sky` no trace anterior: **3,416 ms por submissão opaca da vista principal** e **0,356 ms por submissão do céu**, 264 passes de cada. A média conjunta de 1,886 ms não representa um quadro completo.

Simpleperf do APK de controle `f702e7b`, PGO b13, `bspvisibilitycache=1`, vista aberta fixa, apenas a thread SDL, 8 s a 700 Hz. Antes da coleta, **46,65 FPS no SurfaceFlinger**, p95 **33,38 ms**. O perfil registrou **4.766 amostras sem perdas**, das quais **1.069** tinham tanto `drawBatch` quanto `drawLevelGeometry` na pilha. A desmontagem com símbolos do mesmo Build ID (`7201437c16f205f57271abc5c4d3205e25f27f0c`) separa os caminhos que o ThinLTO incorporou em `drawBatch`:

| PC no `drawBatch` | Amostras na pilha | Chamada |
|---|---:|---|
| `0x1d5ff8` | 576 | `glDrawElements`, BSP indexado normal |
| `0x1d6808` | 64 | `drawStaticIndexed`, caminho de máscara de fundo |
| `0x1d607c` | 211 | `glDrawArrays`, um só intervalo |
| `0x1d7078` | 90 | `setDynamicLights` (84 em pilhas no driver) |

O teste `bsprangehint` passa ao GLES os índices mínimo e máximo já conhecidos dos lotes indexados. Usa o mesmo EBO e a mesma ordem de vértices e de desenho. Os traces de `DX_BSPOpaqueSubmit` são separados das janelas SF; as duas ordens de caminhada usam o mesmo APK. Não inferir espera da GPU a partir das amostras de CPU no driver. Artefatos em `%LOCALAPPDATA%\Temp\opencode`: `open-opaque-stacks.{perf,py,txt}`, `opaque_control_cache{0,1}-{sf,bench}.txt`, `f702e7b-bsprangehint.apk`, `bench-bsprangehint-fixed.ps1`.

No mesmo perfil, `GLCanvas::flush` teve 300 amostras inclusivas: **260** em `UberShader::drawRange` (`0x1ae528`, linha 201 de `gl_canvas.cc`), **12** no bind da textura e **8** na seleção de blend. Na caminhada foram 37 batches, 37 trocas de textura e uma de scissor por quadro. Para um futuro lote do HUD, reduzir o número de desenhos é mais promissor que micro-otimizar o scissor. Não combinar esse experimento com o A/B do BSP.

**Resultado no RK3566: `bsprangehint` reduz o custo na vista aberta e na caminhada.** Mesmo APK debug otimizado com PGO b13 (SHA-256 `49d864044c6f3c583bbb82ca6e478452b5b17701f72d3cd3ee527424f3ffe059`), mesmo EBO de índices de 32 bits. Nas variantes 0 e 1 o BSP emite os mesmos lotes; a diferença é `glDrawElements` versus `glDrawRangeElements` com limites inclusivos dos intervalos ordenados.

| Controle → candidato (medianas por modo) | FPS no SurfaceFlinger | p95 no SurfaceFlinger | BSP do engine |
|---|---:|---:|---:|
| Caminhada, ordem `0,1,1,0` | 52,41 → 52,80 | 33,37 → 33,36 ms | 2,25 → 1,85 ms |
| Caminhada, ordem `1,0,0,1` | 52,10 → 52,81 | 33,36 → 33,37 ms | 2,26 → 1,86 ms |
| Vista aberta fixa, ordem `0,1,1,0`, 10 s por passagem | 46,10 → **49,40** | 33,40 → 33,40 ms | 4,45 → **3,29 ms** |

No Perfetto da vista fixa, a submissão opaca da vista principal caiu de **3,393 → 2,254 ms**, e a do céu de 0,358 → 0,334 ms. Traces separados das coletas de apresentação, 287–300 passes principais por trace. O número de draws foi 183 por quadro na vista e 110 na caminhada nas duas variantes. Os três modos do probe de apoios passaram. Capturas da câmera fixa inspecionadas no RK; não são prova de ausência de flicker no Adreno.

**Confirmação a quente:** quatro janelas de 60 s na mesma vista fixa, na ordem `1,0,0,1`, deram **50,21 / 47,09 / 47,12 / 50,07 FPS** no SurfaceFlinger. Médias das duas janelas por modo: **47,11 → 50,14 FPS**; o p95 foi **33,39 ms nas quatro**. Temperatura entre 75,6 e 76,3 °C nas leituras de início/fim. O ganho persistiu por um minuto em cada passagem; o p95 ainda excede 16,67 ms. Artefatos: `rangehint_soak_{1_1,2_0,3_0,4_1}.txt`, `rangehint-soak-temps.txt`.

**Estado para retomada:** opção experimental, desligada por padrão até verificar no Retroid `MC94528AYF122800013` (ausente no ADB) em treino, intro e água. Não promover nem atribuir o ganho a outros GPUs sem essa verificação. JSONs da caminhada: `rk3566-island-walk-{031810,031926}.json`; resumos: `bsprangehint-{031810,031926}-summary.txt`, `bsprangehint-fixed-summary.txt`; capturas, janelas e traces: `rangehint_fixed_{1_0,2_1,3_1,4_0}*`; testes: `bsprangehint-functional.txt`. **60 FPS sustentados ainda pendentes.**

No RK3566, comparação do corredor do treino e de dois instantes da intro em `rangehint-rk-controls.png`: as faixas de mármore sob ambas as colunas, pilares e paredes permaneceram visíveis nas capturas. A intro não é sincronizada por quadro; os prints não validam flicker temporal. O `vmprof 60` seguinte, na câmera fixa com a opção ligada, mediu `totalSelf=2,745 ms/f`, `PostRenderFlash=0,237 ms/f` próprio (`0,807` inclusivo) e `HUDObjectSlot.DrawWindow=0,112 ms/f` próprio. `ScriptedPawn.Tick` executou 4,7 vezes/quadro nessa cena; não comparar o total com o perfil histórico de 11,3 chamadas/quadro como ganho de VM. Log: `rangehint-on-vmprof.txt`.

**Água no RK3566:** nas duas variantes, sair da doca para `(-4717.8,11200,-500)`, yaw `50000`, pitch `3000`, deixou o jogador em `PlayerSwimming` (z observado ≈ −518). O tom azul, os pilares, a linha d'água e o casco aparecem nas duas capturas. O retorno à posição de referência restabeleceu `PlayerWalking`. Imagens `rangehint-watercheck-{water,dock}-{0,1}.png`, estados `rangehint-water-states.txt`. Não substitui o teste de reentrada a 120 Hz no Retroid.

### HUD — o que limita a fusão de desenhos na ilha

APK temporário de captura (`f702e7b-hud-capture.apk`), sem medição de FPS enquanto grava: registrar cada primitiva depois do recorte, sua textura, estado, limites conservadores e contagem real por flush. Três quadros na câmera fixa e um na caminhada, overlay de diagnóstico desligado. As quatro capturas tiveram **63 primitivas, 378 vértices, 29 texturas e 31 desenhos** no flush do HUD. São capturas pontuais; os 37 batches observados anteriormente são a média de outra janela.

- O replay da regra atual reproduziu os 31 desenhos. Testar os retângulos individuais em vez da caixa que envolve cada lote continuou em 31. Uma segunda simulação que respeita a ordem de **todos** os pares sobrepostos e escolhe a mesma textura quando possível também deu 31. Com uma textura por desenho, o limite inferior nesses quadros é 29; não justifica adicionar uma busca de sobreposição mais cara.
- Mantendo a ordem dos lotes já emitidos e todos os demais estados, o agrupamento **simulado** de texturas diferentes no mesmo desenho daria 19 desenhos com duas unidades, 15 com quatro ou 12 com oito. São contagens, **não tempos de GPU nem ganhos de FPS**. Próximo candidato do HUD: medir quatro amostras de textura por lote mantendo filtro, alpha, gamma, clipping, cor e ordem. A troca de shader e os binds adicionais precisam compensar no Mali.
- Nenhuma instrumentação de captura fica em `gl_canvas.cc`. Reproduzir com `replay-hud-primitives.py` sobre `rk3566-hud-primitives-{1,2,3}.csv` e `rk3566-hud-walk.csv`. Resultados: `rk3566-hud-{replay,walk-replay,sampler-budget}.txt`. O APK do A/B do BSP foi restaurado no aparelho.

**Em medição — `opt canvasmultitex 0/1`:** combinar até quatro texturas somente em lotes consecutivos com o mesmo estado e recorte, filtragem nearest sem mipmaps e estilo `Masked` ou `Translucent`. A ordem dos triângulos é a do canvas original. Estilos modulados, filtro suave e MRT permanecem no shader anterior. Medir `DX_CanvasFlush` separadamente do custo de script do HUD, conferir o número de desenhos e comparar a imagem. O teste independente `rk-canvas-pixels.cc` usa o `GLCanvas` da biblioteca do APK e seis texturas do jogo, com sobreposição, clipping e duas gamas.

Mesmo APK (`9dd39a724101d4d958035823c541722905d410cd05f8f904a2250b231dfa11e2`, PGO b13), `bsprangehint=1` nas duas variantes. No probe EGL com gama 1,00 e 0,74, **zero bytes RGBA diferentes**, sem erro GL, **40 → 17 desenhos**. O probe de apoios passou nos três modos. Nas capturas da ilha, o HUD e a geometria permaneceram visíveis.

| `canvasmultitex` desligado → ligado | FPS apresentados | p95 apresentado | Desenhos por quadro |
|---|---:|---:|---:|
| Caminhada ABBA | 53,25 → 53,20 | 33,36 → 33,46 ms | 110 → 91,5 |
| Caminhada BAAB | 51,65 → 53,16 | 33,42 → 33,44 ms | 110 → 92,5 |
| Vista fixa BAAB, 10 s | 49,05 → 48,49 | 33,39 → 33,40 ms | 183 → 167 |

Nos traces da vista fixa, `DX_CanvasFlush` passou de **1,177 → 0,928 ms** de relógio e **1,124 → 0,880 ms** de CPU. O último ensaio ligado mediu 46,52 FPS e teve aumento também em BSP, atores e tick; foi mantido no resultado. O ganho de CPU do canvas se repetiu, mas o ganho de apresentação do jogo não se confirmou nas janelas curtas. Verificação seguinte: mesma cena sem recarga, duas ordens, 30 s por janela, temperaturas e frequência observada. Logs: `canvasmulti-{042945,043101}-summary.txt`, `canvasmulti-fixed-summary.txt`, `canvasmulti-pixels.txt`, `canvasmulti-functional.txt`, `canvasheat_*`.

**Confirmação a quente, `canvasheat_043740`:** nas janelas fixas de 30 s sem recarregar o mapa, ABBA deu **48,38 → 48,73 FPS** e BAAB **48,09 → 49,12 FPS** (médias das duplas de cada ordem). Nas oito janelas, **48,23 → 48,93 FPS**; p95 33,38–33,39 ms. Temperaturas de início/fim 75,0–77,5 °C, leituras instantâneas de CPU em 1.992 MHz; essas leituras não excluem mudanças de frequência durante as janelas. No RK, capturas do treino, intro e reentrada na água inspecionadas (`canvasmulti-rk-visual.png`, `PlayerSwimming` em ambos os modos). Manter experimental, desligado por padrão: a economia de ~0,24 ms de CPU é repetível, mas o ganho geral é pequeno e as janelas de 10 s divergiram. Retroid ausente; sem novo PGO.

**Próxima hipótese independente:** na caminhada `033852`, o Simpleperf encontrou 50 amostras do worker em `collectLights`, incluindo 17 na leitura de `LightType`/brilho, 14 no acesso à região e 9 no loop de seleção do céu. Nos quatro traces `canvasmulti_fixed_*`, `DX_LightSkyScan` levou 0,475–0,480 ms e `DX_RenderLightWait` 0,627–0,653 ms. Testar `opt lightscanprefetch 0/1` no ARM64 antecipando as leituras dos campos `Region` e `LightType` do vetor de atores dinâmicos; não armazenar resultados de luz ou visibilidade. Dados: `rangehint-033852-worker.txt`. Comparar primeiro `DX_LightSkyScan` e a espera real; contagens de amostras não medem latência de memória.

**Resultado do prefetch no RK:** no mesmo APK (`1e2678d6b2b5ba4bc033e2b7200bb22ae9b87b3378d2a36835593be927d7868d`), `bsprangehint=1` e `canvasmultitex=0`. Na vista fixa, a varredura do céu passou de **0,509 → 0,272 ms** e a coleta total de luzes de **0,585 → 0,343 ms**. O tempo da thread principal esperando pelo worker caiu de **0,674 → 0,433 ms** (CPU executando dentro da espera: 0,026 ms nos dois). O SurfaceFlinger mediu **48,79 → 49,90 FPS**, p95 **33,40 → 33,38 ms**; em ambas as variantes houve 183 desenhos por quadro. Na caminhada ABBA, **52,80 → 52,80 FPS** (luzes 0,66 → 0,41 ms); em BAAB, **51,65 → 52,80 FPS** (0,68 → 0,37 ms). O trabalho do worker pode coincidir com a oclusão durante a caminhada. O teste de apoios passou nos três modos e as capturas da ilha foram inspecionadas. Artefatos: `lightscanpf-{044638,044754}-summary.txt`, `lightscanpf-fixed-summary.txt`, `lightscanpf_fixed_*`, `lightscanpf-functional.txt`.

### Três candidatos juntos: BSP, HUD e prefetch de luzes

Mesmo APK `f702e7b-lightscanprefetch.apk` (Build ID `abd11ccee4a5f01c8bbaf5aebc5a93098c0234cb`), PGO b13. `bspvisibilitycache=1` e `movermirrorindex=1` nos dois modos, inclusive durante a caminhada. Controle: `bsprangehint`, `canvasmultitex` e `lightscanprefetch` todos em 0; candidato: todos em 1.

| Controle → candidato | FPS do engine | FPS apresentados (SF) | p95 apresentado |
|---|---:|---:|---:|
| Caminhada ABBA, 60 quadros por passagem | 51,40 → 51,94 | 52,03 → 52,41 | 33,40 → 33,36 ms |
| Caminhada BAAB, 60 quadros por passagem | 51,94 → 51,43 | 51,77 → 51,27 | 33,38 → 33,36 ms |
| Vista fixa ABBA, 10 s por passagem | 46,72 → 51,10 | 46,80 → 51,50 | 33,40 → 33,37 ms |
| Vista fixa ABBA, 30 s por passagem | — | 46,14 → 49,77 | ≈ 33,4 ms |
| Vista fixa BAAB, 30 s por passagem | — | 45,67 → 49,71 | ≈ 33,4 ms |

Na caminhada, BSP **2,35 → 1,99 ms** e **2,37 → 2,02 ms** nas duas ordens; luzes **0,68 → 0,39 ms** e **0,70 → 0,40 ms**. As oito passagens terminaram em `PlayerWalking`. Na câmera fixa, o ganho médio de **3,84 FPS** persistiu nas duas ordens (leituras de início/fim entre 75,0 e 78,1 °C). O p95 segue em dois ciclos de VSync. Reprodutores locais: `bench-island-three-candidates.ps1`, `soak-island-three-candidates.ps1`; resultados `threecandidates-{045313,045426}-summary.txt`, `threecandidates_heat_045538_*`.

**Equivalência no RK:** `rk-scene-pixels.cc` chama o renderer da biblioteca do APK em um pbuffer EGL a 640×480, com mapa recarregado em cada processo e tempo fixo. Nas quatro vistas houve **zero bytes RGBA diferentes** entre controle/candidato e controle/controle, com 5.822 triângulos na ilha, 7.067 no treino, 3.777 na vista submersa e 10.548 na intro. A primeira câmera automática da intro estava preta e foi descartada; a câmera válida em `(0,-3040,-84)`, yaw `16384`, pitch `-2048`, mostra os personagens e o piso refletivo. Capturas e RGBA em `scene-pixels-050036` (ilha, treino e água) e `scene-pixels-050505` (intro). Esse teste não executa HUD, `ViewFlash` ou simulação entre os frames; o HUD foi comparado no probe EGL específico acima. Não valida flicker temporal no Adreno.

**CPU com as três opções:** nos traces `threecandidates_fixed_*`, a média de CPU executada entre ticks caiu de **17,68–17,69 para 16,30–16,33 ms**. Ainda houve **35,0–36,5%** de quadros acima de 16,67 ms só de execução da thread principal. Na caminhada com Simpleperf (`050608`), duas janelas de 60 quadros somaram 1.343 amostras na principal, 390 no tick, 176 em `drawBatch`, 134 em `occludeView` e 92 em `flushBatches` (inclusivas). Em `drawBatch`, 55 vieram de `drawStaticRanges`, 45 de `drawStaticIndexed` e 20 de `setDynamicLights`. Das 31 amostras próprias de `World::moveActor`, 21 estavam no mesmo PC da validação dos ponteiros `Base` (`0x1a8d14`, `collision.cc:1232`). Isso motivou um teste independente, `opt basedslotprefetch 0/1`, que preserva todas as comparações e antecipa a leitura dos slots dos atores. Resultados do perfil: `threecandidates-{frame-cpu,stacks-summary,render-stacks}.txt`.

**Descartado — `basedslotprefetch`:** com os três candidatos do renderer ligados, a validação dos apoios passou de **0,196–0,200 para 0,067–0,068 ms** na vista fixa, mas a caminhada apresentou **52,85 → 52,80 FPS** (ABBA) e **53,20 → 52,41** (BAAB). Na vista fixa, **50,55 → 50,70 FPS**; p95 ≈ 33,4 ms. O probe funcional passou inclusive no quarto modo, reuso com prefetch: detectou a alteração direta de `Base`, a mudança por callback, spawn e destruição. Imagens da ilha inspecionadas. O ganho local não justifica manter o código pelo resultado apresentado nas duas cenas. Artefatos: `f702e7b-basedslotprefetch.apk`, `basedslot-{051456,051613}-summary.txt`, `basedslot-validation.txt`, `basedslot-functional.txt`.

**Teste visual reproduzível:** `tests/android/run-scene-pixels.ps1 -Apk <APK> -Serial <ADB>` usa `tests/android/scene_pixels.cc` e a biblioteca de um APK compilado com os mesmos headers. Compara a cor RGBA integral no próprio aparelho, incluindo 16 posições sucessivas da câmera sobre o chão refletivo da intro e uma repetição completa do controle. Nos 19 quadros e quatro cenas, o teste passou no Mali (`scene-pixels-motion.txt`); a simulação e o HUD não participam deste probe.

**Descartado — `lightdirectioncache`:** na vista fixa sem HUD, o probe EGL observou **35 envios de `uLightDirection` em um quadro; todos os 35 repetiam o prefixo já presente naquele programa GLES**. As posições repetiram 5/35 e as cores 7/35. O experimento comparou o prefixo das direções/cones byte a byte por programa. Os três candidatos anteriores estavam ligados nas duas variantes. Perfis e probe: `rk-light-uniforms.{cc,txt}`, `threecandidates-render-stacks.txt`.

Mesmo APK com PGO b13 (`36649940ec9504333005c53e6e7518df3bbf6b411993a9bd5ed18ea5d355ec3b`): na caminhada ABBA **52,81 → 52,80 FPS apresentados**, BAAB **52,08 → 52,08**. Na vista fixa BAAB de 10 s, **49,95 → 51,25 FPS**, p95 ≈ 33,39 ms. Na submissão BSP opaca (céu e vista principal somados por quadro), a CPU passou de **2,53 → 2,46 ms**. O probe de apoios passou nos três modos, as capturas da ilha foram inspecionadas e os 19 quadros do teste visual foram idênticos. Teste GLES separado: 1.926 vetores lidos de volta em 144 sequências com mudanças de cone, direção, contagem de 0 a 32, programa, MRT, recorte, alfa e liga/desliga da opção (`rk-lightdir-check.cc`, `lightdir-changes.txt`). As janelas de 30 s, em duas ordens, verificam se o ganho de apresentação da vista fixa persiste a quente. Artefatos: `lightdir-{052614,052731}-summary.txt`, `lightdir-budget.txt`, `lightdir-{functional,scene-pixels}.txt`.

**Confirmação a quente:** oito janelas de 30 s, temperatura de 77,5 a 79,4 °C: ABBA **51,35 → 51,29 FPS**, BAAB **51,24 → 51,46 FPS**, p95 33,38–33,39 ms. O ganho da janela curta não persistiu e a caminhada não melhorou. Não manter o cache nem gerar PGO. Arquivos: `lightdirheat_053449_*`.

**Descartado — `bspnodeprefetch`:** 27 das 94 amostras próprias de `occludeView` na caminhada `050608` caíram após a leitura de `OccNode::hasBound` e 11 após `iPlane`. Além do início do nó, a variante antecipava a linha destes campos. ABBA: oclusão **1,53 → 1,40 ms**, mas **53,14 → 51,67 FPS apresentados**; BAAB: oclusão **1,50 → 1,42 ms**, **52,81 → 52,41 FPS**. Vista fixa, cache ligado (oclusão ≈ 0,01 ms): **49,89 → 49,75 FPS**; p95 ≈ 33,4 ms nos dois cenários. As oito caminhadas terminaram em `PlayerWalking`, o probe funcional passou nos três modos e os 19 quadros EGL coincidiram nas quatro cenas. Capturas da ilha inspecionadas. Código retirado. APK SHA-256 `2a19b1d979440d9e45d361fb4a504e97da6d18e1f31e6fa17fc7818b369d14e1`; artefatos `bspnode-{054103,054220}-summary.txt`, `bspnode_fixed_*`, `bspnode-{functional,scene-pixels}.txt`, `threecandidates-occlude-asm.txt`.

### VM — perfil da caminhada com a otimização de BSP ligada

**Orçamento do Mali, sem inferir tempo de GPU a partir do swap.** Perfetto com os eventos `mali_JM_SUBMIT`/`mali_JM_JOB_DONE`, agrupados por PID, contexto e slot. APK `bspnodeprefetch`, prefetch de nós e cache de direções desligados, os três candidatos anteriores ligados. União dos intervalos entre submissão ao slot e conclusão, dividida pelos intervalos entre ticks:

| Cenário (sem usar FPS sob trace para classificar o APK) | Slot 0 do jogo | Slot 1 do jogo | Qualquer slot do jogo | Qualquer processo |
|---|---:|---:|---:|---:|
| Vista fixa, 296 intervalos | 10,64 ms | 1,65 ms | 12,29 ms (57,1% do tempo) | 12,54 ms |
| Caminhada `055107`, 58 intervalos interiores por janela | 9,86–9,87 ms | 0,78–0,80 ms | 10,64–10,67 ms (50,4–51,2%) | 10,93–10,95 ms |

Não houve mais de uma submissão pendente por contexto/slot do jogo nos três traces. Esses tempos incluem espera depois da submissão; não medem ciclos ativos de fragment shader e não se somam à CPU que roda em paralelo. Para repetir: config `rk-mali-jobs.pbtxt`, runner `bench-island-walk-mali-jobs.ps1`, análise `rk-mali-job-budget.py TRACE [--log LOG_MONOTONIC]`, saída `rk-mali-job-budget.txt`. No probe EGL da ilha sem HUD, **98 de 134 desenhos** não usaram `SHADER_Dynamic` (`rk-draw-flags.{cc,txt}`). Candidato `staticlightshader`, desligado por padrão: nesses passes, usar a variante sem o laço de luzes dinâmicas; preservar o shader original nos passes com luzes dinâmicas, recorte, lightmaps suaves ou MRT. Teste visual isolado: `tests/android/run-scene-pixels.ps1 -Apk <APK> -Option staticlightshader`.

Para reproduzir a tabela na câmera fixa (ADB conectado ao RK, jogo em primeiro plano, Python com o pacote `perfetto`):

```powershell
adb -s d253a2f17256ab3 push tests/android/rk3566-mali-jobs.pbtxt /data/local/tmp/rk-mali-jobs.pbtxt
adb -s d253a2f17256ab3 shell perfetto --txt -c /data/local/tmp/rk-mali-jobs.pbtxt -o /data/misc/perfetto-traces/island.pftrace
adb -s d253a2f17256ab3 pull /data/misc/perfetto-traces/island.pftrace island.pftrace
python tests/android/mali_job_budget.py island.pftrace
```

Na caminhada, usar `--log <logcat-monotonic>` e o nome do trace igual ao label do benchmark. O analisador do repositório reproduziu os números das três capturas acima.

O APK `staticlightshader` com PGO b13 (SHA-256 `02826ecfdbd2511c1595a6703045ed7bf9f065c554c0602eb7ee120f94bbee18`) passou nas comparações RGBA dos 19 quadros contra o controle e a repetição (`staticlight-scene-pixels.txt`). A primeira tentativa de medição da caminhada foi interrompida pelo ADB, sem uma série válida.

Na repetição completa com o mesmo APK, todas as oito caminhadas terminaram em `PlayerWalking`. Vista fixa em 10 s: **50,14 → 50,45 FPS apresentados**, engine 49,50 → 50,18 FPS, p95 apresentado 33,39 ms nos dois modos. Caminhada ABBA: **52,03 → 53,20 FPS apresentados**, p95 33,39 → 33,37 ms, engine 52,26 → 52,94 FPS; BAAB: **52,47 → 52,80**, p95 33,37 → 33,38 ms, engine 52,34 → 53,04 FPS. Os quatro traces da vista fixa confirmaram **12,27–12,28 → 11,83 ms por intervalo de tick** para os jobs Mali do jogo. O BSP do engine, por outro lado, ficou mais caro: na caminhada, 1,86–1,87 → 1,99–2,05 ms. O probe funcional passou nos três modos; capturas da ilha inspecionadas. Arquivos `staticlight-{060328,060445}-summary.txt`, `staticlight-mali-jobs.txt`, `staticlight_fixed_*`, `staticlight-functional.txt`.

**Confirmação isolada do shader, vista fixa a quente:** em oito janelas de 30 s, médias das duas passagens de cada modo: ABBA **51,21 → 51,36**, BAAB **50,90 → 51,54 FPS apresentados**; p95 33,38–33,39 ms, 75,6–78,1 °C (`staticlightheat_060933_*`). O ganho na apresentação é pequeno e há sobreposição entre janelas individuais. Manter experimental, sem promover nem gerar PGO. Os testes do conjunto de quatro usam `bench-island-four-candidates.ps1`, `bench-fourcandidates-fixed.ps1` e `soak-island-four-candidates.ps1`; não somar resultados de APKs ou séries independentes.

**Onde a principal excede o orçamento:** com os três candidatos anteriores ativos, mas sem o shader novo, 113/309 e 108/309 intervalos entre ticks excederam 16,67 ms de **CPU em execução** na vista fixa. Agrupando por esse critério, a CPU média passou de 15,56–15,66 ms nos quadros dentro do orçamento para 17,58–17,60 ms acima. Nas duas capturas, o tick explica uma diferença de **0,93 ms** entre as médias, e `DX_RenderTranslucent`, **0,45–0,46 ms**. Na submissão BSP opaca, a diferença é de só 0,03 ms. Medição exclusiva por fase da principal, sem somar slices aninhados. Não equivale a atribuir um quadro perdido do SurfaceFlinger a um destes eventos. Script `rk-loop-tail.py`, resultados `threecandidates-loop-tail.txt`.

O probe `rk-island-vm-metadata.cc` leu os bytecodes instalados no RK sem registrar overrides. `Extension.PlayerPawnExt.PostRenderFlash` tem **21 bytes**, FNV-1a `ab4e36990e144e53`, e começa com o native 1051, `PostRenderWindows`, que desenha a árvore de janelas. O tempo próprio do profiler da VM inclui trabalho nativo disparado dentro da função; não representa 0,237 ms de interpretação de 21 bytes. `Extension.PlayerPawnExt` não forneceu `scriptText` no pacote. Tamanhos e hashes dos outros quatro alvos em `island-vm-metadata.txt`; um hash por si só não demonstra equivalência de comportamento.

Duas passagens de 60 quadros (`033852`), `bsprangehint=1`, cache de visibilidade e índice de espelhos ligados; Simpleperf/DWARF sem perdas. Apenas nas janelas do benchmark houve 202 e 193 amostras no tick. A VM apareceu em 98 e 92, respectivamente; `Frame::step` teve **48 + 44 amostras próprias**. Os tempos sob profiler não são usados como A/B de apresentação. Biblioteca com símbolos conferida contra o APK (`5f6b704dbc8a414863e14aec8d626346ffb174ea`). Evidências: `rk3566-rangehint-on-tick-stacks.txt`, `rangehint-vmstep-pcs.txt`, `rk3566-island-walk-033852.json`.

**Retirado:** testar `[[gnu::noinline]]` em `Frame::stepSlow` impediu o ThinLTO de incorporar o despacho lento, sem mudar o bytecode. Na desmontagem, o controle reservava `0x3b0` bytes além dos registradores no prólogo de `step`; o candidato reservou `0x3a0`, mas o corpo de `step` **cresceu** de `0x3714` para `0x3dcc` bytes. Na caminhada com `bsprangehint=1`, as medianas das duplas em ordem A/B/B/A foram **52,85 / 52,02 / 52,03 / 52,03 FPS apresentados**; tick **5,37 / 5,34 / 5,45 / 5,25 ms** e p95 de apresentação **33,35 / 33,37 / 33,42 / 33,36 ms**. Na vista fixa, 46,44 / 46,75 / 46,85 / 47,05 FPS: a variação mudou de sinal com a ordem. Não houve ganho reproduzível no tick nem na apresentação.

O teste de apoios passou nos três modos. Nos testes focados da VM, controle e candidato tiveram as mesmas cinco falhas em 134 verificações: `core_test.cc:330,336` (`singular`), `:383` (`GotoState`) e `:405,408` (trocas de estado). Não registrar a suíte como verde. Artefatos locais: `rk3566-vm-slow-outline.apk`, `vm-outline-{034449,034559,034709,034819}-summary.txt`, `vm_outline_{a1,b1,b2,a2}-{bench,sf}.txt`, `vm-outline-check/{control,candidate}.txt`. O aparelho voltou ao APK do BSP; a anotação foi retirada da árvore.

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

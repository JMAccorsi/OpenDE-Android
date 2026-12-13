# Retomada no Antigravity — OpenDE Android / RK3566

## Entrega de 6 de dezembro de 2026 — intro completa

**Goal encerrado a pedido do usuário. A intro não sustentou 60 FPS.** No A/B que definiu a referência final, a configuração mantida apresentou **42,45 FPS** na intro inteira, **23,70 FPS** entre 70–75 s e **24,55 FPS** entre 80–85 s. O último candidato piorou a apresentação e foi retirado. O RK terminou em `dxonly` com o APK de referência, as 30 opções e o INI original conferidos. **Não há restauração, build ou série de testes pendente.**

### Qual estado abrir

- **Código:** usar este [workspace](file:///C:/Users/Accorsi/.gemini/antigravity/scratch/OpenDE-Android/) em `master`, HEAD `f702e7b14b9eaf3875f5f4193dd5051d15e7ccc8` (`origin`: `JMAccorsi/OpenDE`). As mudanças e os testes locais ainda estão sem commit, tag ou push. Um clone desse HEAD não contém o estado medido.
- **Aparelho:** RK3566 físico `d253a2f17256ab3`, ADB Wi‑Fi `192.168.1.2:5555`, `com.opende.deusex`, 640×480, VSync ligado, `perfhud 0`. A [conferência final no aparelho](file:///C:/Users/Accorsi/AppData/Local/Temp/opencode/intro-relation-layout-20261206-172612/restored.json) é o registro após a restauração; o `device-final.json` **da pasta do último experimento** ainda descreve o APK experimental.
- **APK instalado:** [intro-radius-index-20261206-150842/candidate.apk](file:///C:/Users/Accorsi/AppData/Local/Temp/opencode/intro-radius-index-20261206-150842/candidate.apk), SHA-256 `094af6af01754e099e5f7d89edfed329b8ea588a413d237d4a9c00ee23240d4f`. O nome local é `candidate.apk` porque foi o candidato **aceito** dessa série. `74c7823e…c463` é a base anterior, sem `indexradiusactors`.
- **Build:** ARM64, JDK 17, NDK `26.3.11579264`, [perfil PGO b13](file:///C:/Users/Accorsi/AppData/Local/Temp/opencode/pgo/opende_b13.profdata) (SHA-256 `ce4153704f8d0d7392d73b9de2342a72cdb122b2b7c5086611b06cf9d755b1fe`). Após retirar o último patch, a `lib/arm64-v8a/libmain.so` recompilada coincidiu **byte a byte** com a do APK instalado: `00f6776c7e93891aa7a63aa889b251e31a042c19f3d538512b2e5631ebd1af25`.

**Opções do processo, não defaults do app.** Após reiniciar o jogo, o runner da **série aceita** (`intro-radius-index-20261206-150842/series.py final-1`) prepara o menu, reaplica as opções e as confere no log do novo PID sem iniciar uma intro. Ele pressupõe o APK correto já instalado. Os valores em `restored.json` são:

| Valor | Opções |
|---|---|
| 1 (24) | `bsprangehint`, `canvasmultitex`, `lightscanprefetch`, `staticlightshader`, `litlightmapshader`, `indexallactors`, `streamrangehint`, `groupedlightupload`, `actormultitex`, `bakedlightmapshader`, `canvasfast`, `detailfast`, `mirrorfast`, `mirrorworker`, `movermirrorindex`, `bspvisibilitycache`, `skylightscan`, `singlescrub`, `quadscrub`, `classexports`, `parallelscrub`, `provedestroyrelations`, `sequentialrangeindices`, `indexradiusactors` |
| 0 (6) | `clipactormultitex`, `paralleldestroy`, `mirrorbspbatch`, `shortscrub`, `liveruntimescrub`, `blockdestroyrelations` |

### O que mudou e por quê

O [handoff de entrada do Antigravity](RETOMADA_CODEX.md) documenta a ilha, o treino e as 13 opções herdadas, incluindo `canvasfast`, `detailfast` e `mirrorfast`. Na primeira medição da **intro**, o APK recebido (`cefa8d31…727f`) apresentou **37,90 FPS** em 133,61 s. Depois, `singlescrub`, `quadscrub` e `parallelscrub` reduziram o trabalho de limpar referências de objetos destruídos; `classexports` evitou buscas repetidas de classes pelo HUD. Este último melhorou a média, mas não as duas janelas críticas de forma consistente. `provedestroyrelations` passou a procurar o primeiro vínculo real antes do laço de callbacks, preservando escritas diretas e a releitura dos slots após cada callback.

| Últimas mudanças mantidas, cada uma contra o controle **do próprio APK** | Intro inteira | 70–75 s | 80–85 s |
|---|---:|---:|---:|
| `sequentialrangeindices`: índices sequenciais de 16 bits no streaming; volta a `glDrawArrays` quando o intervalo não cabe | 39,50 → 41,70 | 22,25 → 23,55 | 21,85 → 24,40 |
| `indexradiusactors`: `RadiusActors` reutiliza o índice de classes de `AllActors`; ordem, localização e raio são respeitados a cada retorno da VM | 40,11 → 42,45 | 22,35 → 23,70 | 23,55 → 24,55 |

Ambas ficam desligadas por padrão. Na segunda série houve **44.127 intervalos**: a intro melhorou em ABBA (40,51 → 41,93 FPS) e BAAB (39,70 → 42,97). Com a opção ligada, p95 **49,929 ms** e maior sequência com uma apresentação por refresh de **3,470 s**. Os ganhos das séries não se somam.

| Experimento retirado | Resultado que decidiu |
|---|---|
| `destroyprefetch`, `meshvertextemplates`, `scanmovingbase`, `appendbasedindex`, `staticrangeindices` | Prefetch e reuso de vértices inverteram o ganho em BAAB; busca direta de apoios piorou nas duas ordens; índice incremental perdeu em ABBA; índices para BSP estático perderam em 80–85 s nas duas ordens. |
| `splitscrubsources` | Limpeza isolada 2,62 → 2,20 ms; intro 41,49 → 41,09 FPS. |
| `reuseclassslotprefix` | A primeira versão retornou `Actor` em vez de `Switch1` após `LostChild` reordenar slots sem mudar a versão. A versão corrigida passou nos testes e melhorou a média, mas caiu de **24,40 → 23,90 FPS** em 80–85 s na BAAB. |
| `packactorrelations` (último) | Aproximar `Owner` dos quatro `Touching` reduziu a destruição isolada sem vínculos de 517 → 193 µs. Nas oito intros (**44.166 intervalos**), perdeu nas duas ordens: **42,10 → 40,53 FPS** no agregado, **23,15 → 21,95** e **23,95 → 23,75** nas janelas críticas. Saves de teste gravados com cada layout foram lidos pelos dois. |

### Diagnóstico e limite conhecido

No [trace do APK mantido](file:///C:/Users/Accorsi/AppData/Local/Temp/opencode/intro-radius-index-20261206-150842/candidate-trace/) a principal excedeu o orçamento de **16,67 ms em 209/209 quadros** das duas janelas críticas. Perfetto e Simpleperf não reportaram perdas. Valores em ms por quadro:

| Janela | CPU da principal | Tick | Render | Busca `Owner`/`Touching` dentro do tick | Tempo com jobs Mali pendentes |
|---|---:|---:|---:|---:|---:|
| 70–75 s | 36,64 | 16,82 | 17,87 | 2,92 | 11,56 |
| 80–85 s | 40,57 | 20,40 | 18,13 | 5,13 | 7,80 |

Os jobs Mali se sobrepõem parcialmente à CPU. Os dados por quadro estão em `budget.csv`; as atribuições do tick em `tick-analysis/{windows,groups,sites}.csv`. Reduzir o custo de uma função isolada não garante que um quadro chegue antes ao display, como mostrou o último teste.

**Bug de simulação ainda aberto na referência:** em `World::moveActor`, se duas escritas diretas em `Base` trocarem o passageiro de uma plataforma entre dois movimentos no mesmo tick, sem alterar `StandingCount`, o índice pode deixar de mover o novo passageiro. É distinto do erro de `LostChild` do candidato retirado. [Reprodução no código mantido](file:///C:/Users/Accorsi/AppData/Local/Temp/opencode/intro-moving-base-20261206-115925/same-tick-maintained.txt). Não se observou essa divergência nos ticks ou pixels das cenas usadas para validação.

### Como conferir o trabalho sem repetir as intros

- **Protocolo de apresentação:** *Play Intro* em `(320,257)`, de `dxonly` a `00_Intro` e de volta ao menu naturalmente. Oito processos no mesmo APK PGO b13: ABBA e BAAB, uma opção por vez. O SurfaceFlinger mede a camada do jogo no próprio RK. Excluir apenas as duas cargas; incluir cortes e stalls internos. Analisar a intro inteira, 27 janelas disjuntas, ±1 s em 21 cortes e a maior sequência a um refresh. O critério final foi ganhar nas duas ordens sem perder em 70–75 **nem** em 80–85 s em nenhuma delas. Se o Wi‑Fi cair, recuperar a captura daquele `remote.txt`; não repetir passagens válidas.
- **Validação separada do cronômetro:** 259 quadros RGBA e 240 ticks por variante, incluindo 120 quadros do robô e 120 do piso espelhado, com movimento nas 119 transições. São amostras de equivalência, não todos os quadros da cinemática. O teste do iterador em [tests/unit/natives_test.cc](tests/unit/natives_test.cc) cobre mutações entre retornos da VM. Os testes Mali não substituem o teste visual no Retroid antes de promover mudanças de renderer.
- **Evidências:** [série aceita e APK](file:///C:/Users/Accorsi/AppData/Local/Temp/opencode/intro-radius-index-20261206-150842/), [série corrigida do índice de classes](file:///C:/Users/Accorsi/AppData/Local/Temp/opencode/intro-verified-class-prefix-20261206-165505/) e [última série e provas de restauração](file:///C:/Users/Accorsi/AppData/Local/Temp/opencode/intro-relation-layout-20261206-172612/). Em cada série: `combined.txt` traz os FPS por ordem, `one-refresh.csv` a cadência por reprodução e `checks.txt` a equivalência. Na última: `save-check.txt`, `restored.json`, `restored-ini.txt` e `rebuilt.txt`. Os artefatos estão fora do Git em `%LOCALAPPDATA%/Temp/opencode`.
- **Verificação offline**, a partir da raiz deste workspace, sem tocar no aparelho:

  ```powershell
  $t = Join-Path $env:LOCALAPPDATA 'Temp\opencode'
  python "$t\intro-relation-layout-20261206-172612\verify.py"
  ```

O [histórico de desempenho](PERFORMANCE_RK3566.md) contém as medições por ordem, os experimentos intermediários e os detalhes de cada rejeição. O [medidor da intro](tests/android/measure-play-intro.py) e as [regras do projeto](AGENTS.md) ficam no repositório.

<details>
<summary>Arquivo de 5 de dezembro — ilha fixa, APK antigo e procedimentos da época</summary>

Esta seção preserva o handoff anterior da ilha. O APK e a restauração descritos abaixo **não** se aplicam ao encerramento da intro em 6 de dezembro.

**Estado em 5 de dezembro de 2026.** A ilha ainda não chegou à meta. O conjunto mantido atingiu **56,74 FPS apresentados, p95 de 33,310 ms**. A última experiência (cópia de vértices em blocos) foi descartada e retirada do código. **Primeira ação no hardware: restaurar e verificar o APK de referência.** A restauração do experimento anterior (`leafreceiverlit`) foi concluída; a do último (`blockactorupload`) não foi. Ao preparar este documento, `adb devices -l` não listou aparelhos.

## Abra o workspace existente

`C:\Users\Accorsi\.gemini\antigravity\scratch\OpenDE-Android`, branch `master`, remoto `origin = https://github.com/JMAccorsi/OpenDE.git`, HEAD `f702e7b14b9eaf3875f5f4193dd5051d15e7ccc8`. **O HEAD sozinho não reproduz o trabalho.** Há modificações locais sem commit e testes não rastreados. Abrir esta pasta, não um clone limpo. `git status --short` mostra o inventário atual. Não fazer reset, clean, commit, tag ou push.

- [AGENTS.md](AGENTS.md): regras do projeto, builds, aparelhos e invariantes de Android.
- [PERFORMANCE_RK3566.md](PERFORMANCE_RK3566.md): histórico completo, resultados anteriores, simbologia, traces e experiências descartadas. As seções antigas descrevem o estado de cada data; para a próxima execução vale este ponto de retomada.
- O trabalho local inclui VM, mundo/colisão, canvas, renderer GLES, bridge de debug em `src/game/main.cc`, medição de apresentação e testes. Entre os arquivos ainda não rastreados estão `tests/android/{measure-island-fixed.ps1,run-scene-pixels.ps1,scene_pixels.cc,mali_job_budget.py,rk3566-mali-jobs.pbtxt}`.
- APKs, perfil PGO e capturas estão **fora do Git**: `C:\Users\Accorsi\AppData\Local\Temp\opencode`. Não limpar essa pasta antes da retomada. O índice de evidências abaixo é relativo a ela.

## Objetivo e referência

1. Atingir **60 FPS apresentados sustentados e p95 de 16,67 ms** na vista fixa de `01_NYC_UNATCOIsland`, sem regressão de pixels, movimento ou simulação.
2. **Só depois**, medir outros locais do jogo, identificar um abaixo de 60 FPS, registrar mapa/câmera/estado e referência reproduzíveis, e otimizá-lo. Continuar rodando a ilha como teste de regressão.

RK3566 `d253a2f17256ab3`, **640×480 com VSync**, `PlayerWalking`, posição `(-4717.8, 10461.1, -256.2)`, yaw `57332`, pitch `853`. A caminhada a partir de `(-4717.8, 10570.0, -256.2)`, yaw/pitch `0/0`, é diagnóstico secundário. O que decide são os timestamps de apresentação do **SurfaceFlinger** na camada do jogo, não o FPS da engine.

| Artefato | Nome em `Temp\opencode` | SHA-256 |
|---|---|---|
| APK mantido | `f702e7b-actormultitex-implicit-bound.apk` | `48af03c2e0e2e36acf8889c571fdcab4c756ae4a679341d82518ee2bc5db09d3` |
| Último candidato verificado no aparelho | `actor-draw-20261204-014016/candidate.apk` | `5cd689fa5898f967c27e2e4afb259073b8644c426879a0b146bf5f0ca424b487` |
| Perfil de referência | `pgo/opende_b13.profdata` | `ce4153704f8d0d7392d73b9de2342a72cdb122b2b7c5086611b06cf9d755b1fe` |

As dez opções ficam **desligadas por padrão**. Para reproduzir o conjunto mantido, ligar `bsprangehint`, `canvasmultitex`, `lightscanprefetch`, `staticlightshader`, `litlightmapshader`, `indexallactors`, `streamrangehint`, `groupedlightupload`, `actormultitex`, `bakedlightmapshader`. Manter `movermirrorindex`, `bspvisibilitycache` e `skylightscan` como no runner. Seis opções juntas haviam dado 53,59 FPS. No A/B que estabeleceu a referência de dez, ligar a décima (`bakedlightmapshader`) deu **54,83 → 56,74 FPS**, com ganho nas duas ordens. Não somar ganhos de APKs diferentes nem usar o FPS de um controle posterior como nova referência.

## Restaurar o RK antes da próxima experiência

O último USB caiu **durante o `adb push`, antes de `pm install`**. Não confiar em eventual `restore.apk` parcial em `/data/local/tmp/blockupload.80PFsB/`. Reconectar por USB ou, se disponível, `adb connect 192.168.1.2:5555` (autorizado). Em PowerShell 5.1, selecionar explicitamente o transporte online do RK e conferir o serial físico. O trecho abaixo não desinstala o app nem apaga dados:

```powershell
$t = Join-Path $env:LOCALAPPDATA 'Temp\opencode'
$apk = Join-Path $t 'f702e7b-actormultitex-implicit-bound.apk'
$expected = '48af03c2e0e2e36acf8889c571fdcab4c756ae4a679341d82518ee2bc5db09d3'
$candidate = '5cd689fa5898f967c27e2e4afb259073b8644c426879a0b146bf5f0ca424b487'
$d = 'd253a2f17256ab3'  # ou '192.168.1.2:5555' se esse for o transporte online
function Device { & adb -s $d @args; if ($LASTEXITCODE -ne 0) { throw "Falha ADB: $args" } }
function InstalledHash {
    $path = (Device shell pm path com.opende.deusex | Where-Object { $_ -match '/base\.apk\s*$' }).Trim().Substring(8)
    ((Device shell sha256sum $path) -split '\s+')[0]
}
if ((Device shell getprop ro.serialno).Trim() -ne 'd253a2f17256ab3') { throw 'Aparelho incorreto' }
if ((Get-FileHash $apk).Hash -ne $expected) { throw 'APK local incorreto' }
$before = InstalledHash
if ($before -eq $candidate) { Device install --no-streaming -r $apk }
elseif ($before -ne $expected) { throw "APK desconhecido: $before; conferir antes de substituir" }
$after = InstalledHash
if ($after -ne $expected) { throw "Restauração não verificada: $after" }
"serial=$d`nbefore=$before`nafter=$after" | Tee-Object (Join-Path $t 'actor-draw-20261204-014016\restored.txt')
```

## O que as medições mostraram

- **Apresentação:** 1.337/1.337 apresentações ligadas aos buffers. Em 214 das 223 perdas de um ciclo, o buffer já estava enfileirado e a fence ainda não tinha sinalizado; havia job Mali do jogo pendente em 203 dessas recusas. Isso não atribui todo o atraso à GPU. O worker também esteve pronto sem conseguir CPU.
- **Worker:** em quadros atrasados, `gatherActorCandidates` executou 2,015/1,973 ms e aguardou CPU 1,074/0,952 ms nas duas capturas. Na espera da principal atribuída ao prewarm, 89%/85% correspondiam a malhas. Foram medidos separadamente interpolação, transformações, montagem do LOD, seleção de luzes, consultas de cache e tempo pronto. A seleção foi maior que as consultas; o laço das luzes da folha BSP concentrou 19/30 e 15/27 amostras próprias de `selectActorLights`.
- **Principal:** nos 111/112 intervalos atrasados, `DX_Actors` executou medianas de 2,686/2,815 ms (pontuais: 2,211/2,362); `DX_BSPOpaqueSubmit`, 2,725/2,701 ms (pontuais: 2,507/2,488). Em perfis separados, a cópia de `q.ref` para o VBO em `flushBatches` apareceu em 82/551 e 83/531 amostras de `DX_Actors`. A experiência abaixo testou essa cópia; não resolveu o atraso.
- **Próxima investigação sugerida, ainda não testada:** decompor o custo das submissões `drawActorTextures` e `drawRange` na ilha (contagem, CPU da principal, espera e jobs Mali). Nos mesmos dois perfis, o frame de engine mais próximo foi `drawActorTextures` em 110/551 e 99/531 amostras; `drawRange` em 58/551 e 65/531. Isso inclui chamadas ao driver: não são medições de duração da GPU. Identificar trabalho que possa ser eliminado antes de mudar outra rotina de cópia.

### Experiências recentes que não devem ser repetidas sem nova evidência

| Candidato retirado | Resultado decisivo, controle → candidato |
|---|---|
| `localgatherstack` | Menos CPU na coleta; +0,63 FPS em ABBA e −0,27 em BAAB. |
| `reuselodposeindex` | 57,56 → 57,44 FPS, pior nas duas ordens. |
| `neonworldtransform` | NEON com quatro vértices: 57,02 → 56,46 FPS. |
| `singlepasslightsenders` | Varredura única de emissores: 57,46 → 57,23 FPS. |
| `leafreceiverlit` | `bSpecialLit` lido uma vez por folha: 57,90 → 57,93; confirmação 57,76 → 57,70 FPS. |
| `blockactorupload` | Blocos de 128 bytes: ABBA 58,05 → 57,60; BAAB 57,80 → 57,62. Oito janelas: **57,93 → 57,61 FPS**, p95 16,960 → 16,962 ms; intervalos longos 243/6.949 → 281/6.911. |

Também descartados: `directpropertydispatch`, `aireceiverprefetch`, `groupbasechecks`, `prefetchlatentaction`, `lazystasisdistance` e `basedslotprefetch`. Não retomar `testAndCoverPolygon`, SpanBuffer `128×96` nem ring de PBO para água. Preservar a resolução de referência do SpanBuffer, `polygonVisible()` com `floor - 1 .. ceil + 1` e testes de escrita direta em `Base` e callbacks. `actormultitex` mantido usa quatro samplers, `texture()` implícita e a ordem original dos triângulos: `textureGrad` divergiu em 14 pixels na água do Mali.

## Protocolo para o próximo candidato

1. Uma hipótese, uma opção desligada por padrão, controle e candidato **no mesmo APK ARM64 PGO b13**. Build de benchmark usado: JDK 17, NDK `26.3.11579264`, `.\android\gradlew.bat -p android assembleDebug -q --console=plain "-PopendePgoUse=$($env:LOCALAPPDATA.Replace('\','/'))/Temp/opencode/pgo/opende_b13.profdata"`. Não sobrescrever perfis; gerar `opende_b15.profdata` só após aceitar e validar um lote. Overrides novos de VM exigem tamanho e FNV-1a exatos do bytecode vanilla e fallback à VM para mods.
2. **Antes de medir FPS**, comparar biblioteca mantida, novo APK com opção desligada, ligada e repetição desligada. O probe de animação usa 120 ticks de 20 ms, orçamento de IA desativado e câmera no `SecurityBot0`. No último probe, incluindo `LightingTag`, `SpecialTag` e `ExtraTag`, as quatro execuções coincidiram: **37.452.148 bytes**, SHA-256 `db3cc9572bca3c3e80ecfdaa2364b8cf95b7b983a9b7d3c679a4793ce13f997d`. Exigir os 120 RGBA idênticos, movimento nas 119 transições e `meshRebuild > 0` em 120/120 se mexer em cache. Conferir também 19 quadros Mali (ilha, treino, água, 16 posições da intro), inspecionar capturas e rodar apoios nos três modos. O hash depende dos campos da versão do probe.
3. Jogo em primeiro plano, oito janelas quentes de 30 s, ABBA + BAAB (`0,1,1,0,1,0,0,1`), dez opções fixas; variar só a nova opção. Recarregar e verificar mapa, câmera, resolução e estado no início e no fim de cada janela. Descartar janela inválida. Recalcular FPS, p95 e intervalos longos pelos timestamps; exigir ganho reproduzível nas duas ordens. Exemplo completo: `actor-draw-20261204-014016/{probe.cc,measure.ps1,based.ps1,based_actor_index.cc}`. Copiar para diretório **novo**, adaptar o símbolo e o toggle (incluindo a lista permitida do runner); não reutilizar o toggle rejeitado. Para conferir uma série: `python "$t\summarize-fixed-present-dec03.py" "<pasta fixed-... com results.csv>"`.
4. Para diagnosticar, usar Perfetto/Simpleperf; separar CPU em execução, pronta aguardando escalonamento, tempo decorrido e jobs Mali. Há sobreposição. Os ~51 FPS sob trace não são A/B de apresentação. Se rejeitado, retirar só o código do candidato e restaurar o APK verificando o hash **no aparelho**.
5. **Antes de promover renderer**, validar no Retroid `MC94528AYF122800013`: colunas/reflexos em `00_Training.dx`, piso da intro com Bob Page e Walton Simons **em movimento**, e reentrada na água a 60–120 FPS. Continua pendente. Os 16 quadros EGL da intro e os testes Mali não substituem isso. Respeitar `groupsDirty`, Z-fighting de espelhos, gamma de translucência, MRT e demais invariantes de `AGENTS.md`.

## Índice das evidências locais

Todas as pastas abaixo ficam em [`Temp/opencode`](file:///C:/Users/Accorsi/AppData/Local/Temp/opencode/). Os números essenciais estão registrados neste repositório mesmo se a pasta temporária não estiver disponível.

| Pergunta | Evidência |
|---|---|
| De onde vêm 56,74 FPS e os pixels da referência? | `baked-over-nine-20261203-213345/{summary.txt,pixels.txt}` |
| Onde o quadro perdeu a apresentação? | `sync-island-20261203-230450/{attribution.txt,frames-1.csv,frames-2.csv,worker-split.txt}`, traces e análise na mesma pasta |
| Onde o worker gastou CPU? | `actor-parts-20261203-233313/`, `mesh-parts-20261203-234023/`, `pose-phases-20261204-000529/`, `postlight-20261204-002936/`: `summary.txt`, CSVs e traces |
| Quais experimentos já foram feitos? | `lod-pose-index-20261203-234705/`, `neon-world-20261204-001212/`, `light-senders-20261204-003540/`, `leaf-receiver-20261204-011247/` (inclui `confirmation/summary.txt` e sua restauração) |
| Qual foi a última decisão? | `island-submit-20261204-013434/summary.txt`; `actor-draw-20261204-014016/{analyze.py,summary.txt,fixed-summary.txt,sim-compare.txt,checks.txt,motion.png,based.txt}`. `summary.txt` é o perfil; **`fixed-summary.txt` é o A/B**. Dados brutos em `fixed-20261204-014637-834/`. |

</details>

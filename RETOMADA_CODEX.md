# Retomada das Otimizações RK3566 (Handoff Antigravity → Codex/ChatGPT)

Data: 2026-12-06  
Workspace: `C:\Users\Accorsi\.gemini\antigravity\scratch\OpenDE-Android`  
Dispositivo RK3566: `192.168.1.2:5555` (Wi-Fi ADB, `ro.serialno = d253a2f17256ab3`, Mali-G52, OpenGL ES 3.2, `640×480`, VSync ON)  
**Regra de Git:** NADA foi commitado, taggeado ou enviado (`git push`). Todas as novas opções continuam **OFF por padrão**, ativadas via `opt <nome> 1`.

---

## 1. Estado Atual & APK de Referência Instalado no RK3566

- **Novo APK de referência aceito (instalado em `192.168.1.2:5555`):**
  - Caminho: `C:\Users\Accorsi\AppData\Local\Temp\opencode\mirrorfast2-20261206-020352\candidate.apk`
  - **SHA-256:** `cefa8d31bb4d095a5be4484d9193f23773df27c4be74d707b1567aff622d727f`
- **APK anterior preservado (10 opções):**
  - `C:\Users\Accorsi\AppData\Local\Temp\opencode\f702e7b-actormultitex-implicit-bound.apk` (`SHA-256: 48af03c2e0e2e36acf8889c571fdcab4c756ae4a679341d82518ee2bc5db09d3`)
- **Perfil PGO de referência (NÃO substituir por captura curta):**
  - `C:\Users\Accorsi\AppData\Local\Temp\opencode\pgo\opende_b13.profdata` (`SHA-256: ce415370...`)
- **JDK para Gradle:** `C:\Program Files\Microsoft\jdk-17.0.21.21-hotspot`
- **Comando de build:**
  ```powershell
  $env:JAVA_HOME = 'C:\Program Files\Microsoft\jdk-17.0.21.21-hotspot'
  $pgo = ($env:LOCALAPPDATA -replace '\\','/') + '/Temp/opencode/pgo/opende_b13.profdata'
  Push-Location android
  .\gradlew.bat assembleDebug -q --console=plain "-PopendePgoUse=$pgo"
  Pop-Location
  ```
- **Instalação rápida via Wi-Fi ADB:**
  ```powershell
  adb -s 192.168.1.2:5555 shell am force-stop com.opende.deusex
  adb -s 192.168.1.2:5555 push <apk> /data/local/tmp/opende.apk
  adb -s 192.168.1.2:5555 shell pm install -r /data/local/tmp/opende.apk
  ```

---

## 2. Todas as 13 Opções Validadas (OFF por padrão)

**10 opções herdadas de `RETOMADA_ANTIGRAVITY.md`:**
1. `bsprangehint`
2. `canvasmultitex`
3. `lightscanprefetch`
4. `staticlightshader`
5. `litlightmapshader`
6. `indexallactors`
7. `streamrangehint`
8. `groupedlightupload`
9. `actormultitex`
10. `bakedlightmapshader`

**+ 3 novas opções implementadas e aceitas (ABBA + BAAB positivos, `based_actor_index` PASS nos 3 modos, inspeção visual OK):**

### 11. `canvasfast` (`opt canvasfast 0|1`)
- **Arquivos:** `src/engine/canvas.h`, `src/render/gl_canvas.h`, `src/render/gl_canvas.cc`, `src/game/touch_overlay.h`, `src/game/touch_overlay.cc`, `src/game/main.cc`
- **O que faz:**
  - Fast-path O(1) em `GLCanvas::prepare()` no `batches.back()` antes do scan linear para trás;
  - Upload zero-copy direto para o VBO mapeado (`shader.beginUpload` / `endUpload`) em `GLCanvas::flush()` quando há reordenação de spans (`needReorder == true`), eliminando a cópia intermediária em `sortedVertices`;
  - Novos métodos em lote `Canvas2D::drawSolidRects` e `drawSolidLines` (1× `prepare()` por bloco) + cache 100% bit-identical (`GameplayOverlayRecorder`) em `TouchOverlayManager::renderGameplayOverlays`.
- **Resultado em `01_NYC_UNATCOIsland` (ABBA+BAAB 8×30s, `-ReloadEachWindow`, com as 10 opções ON):**
  - ABBA: `57.11 → 57.97 FPS` (`p95: 18.824 → 16.908 ms`, `multi_refresh: 4.99% → 3.39%`)
  - BAAB: `57.54 → 57.82 FPS` (`p95: 17.139 → 16.958 ms`, `multi_refresh: 4.20% → 3.69%`)
  - Geral: **`57.32 → 57.90 FPS`** (`+0.58 FPS`, `p95: 17.450 → 16.934 ms`, `cf` em `OpenDE_Perf`: `1.50 → 0.89 ms`).
  - Artefato: `C:\Users\Accorsi\AppData\Local\Temp\opencode\canvasfast-20261206-002344\candidate.apk`

### 12. `detailfast` (`opt detailfast 0|1`)
- **Arquivos:** `src/render/scene_renderer.h`, `src/render/scene_renderer.cc`, `src/game/main.cc`
- **O que faz:**
  - Pré-computa `levelData.nodeDetails` em `buildLevel()` com `{first, count, surf, bmin, bmax}` indexado por BSP `node`;
  - Novo `SceneRenderer::drawDetailFastPass()` que itera apenas os nós visíveis (`levelData.batchRanges[index]`) em O(1) em vez de varrer todos os `batch.detailPolys` do mapa;
  - Faz **1 único `beginStaticIndexUpload(levelData.detailVao, ...)`** por frame para todos os detail batches (`drawStaticIndexed` com `bsprangehint`), e configura `SHADER_Detail` + `glPolygonOffset` apenas 1 vez fora do loop.
- **Resultado em `01_NYC_UNATCOIsland` (ABBA+BAAB 8×30s, `-ReloadEachWindow`, com as 11 opções ON):**
  - ABBA: `58.04 → 58.34 FPS` (`p95: 16.940 → 16.915 ms`, `multi_refresh: 3.30% → 2.77%`)
  - BAAB: `57.99 → 58.37 FPS` (`p95: 16.966 → 16.939 ms`, `multi_refresh: 3.39% → 2.71%`)
  - Geral: **`58.02 → 58.36 FPS`** (`+0.34 FPS`, pico `58.56 FPS`, `multi_refresh: 3.35% → 2.74%`).
  - Artefato: `C:\Users\Accorsi\AppData\Local\Temp\opencode\detailfast-20261206-005018\candidate.apk`

### 13. `mirrorfast` (`opt mirrorfast 0|1`)
- **Arquivos:** `src/render/render_device.h`, `src/render/gl_device.h`, `src/render/gl_shader.h`, `src/render/gl_shader.cc`, `src/render/scene_renderer.h`, `src/render/scene_renderer.cc`, `src/game/main.cc`
- **O que faz:**
  - Agrupa `MirrorSurface`s coplanares no mesmo plano `(normal, distance)` em 1 única `mirrorView` com `markMirrors()` (1× `glClear(DEPTH)` + `zoneMask`/spans/hull combinados);
  - Aplica `glScissor` (`enableScissor` / `disableScissor`) na bounding box de `openSpans` (margem conservadora de ±2 spans) durante `markMirrors` + `drawSky` + `drawFrameContent` no espelho;
  - Adiciona 3 programas de shader rápidos com `CLIP_PLANES` + `HARDWARE_CLIP` (`ClipStaticLightProgram`, `ClipLitLightmapProgram`, `ClipBakedLightmapProgram`) em `UberShader` — antes todos os espelhos caíam no uber-shader completo com loop de 32 luzes dinâmicas;
  - Pula `lightmaps.animate()` redundante quando `view.recursion > 0`.
- **Resultado em `00_Training` (`pos=[-1149.2, 825.8, -80.2]`, `yaw=0`, `pitch=0`, `perfhud 0`, ABBA+BAAB 8×30s, `-ReloadEachWindow`, com as 12 opções + `mirrorworker=1` ON):**
  - ABBA: `47.55 → 50.64 FPS` (`multi_refresh: 26.09% → 18.41%`, `+3.09 FPS`)
  - BAAB: `47.35 → 50.64 FPS` (`multi_refresh: 26.63% → 18.41%`, `+3.29 FPS`)
  - Geral: **`47.45 → 50.64 FPS`** (**`+3.19 FPS`**, pico `51.22 FPS`, `multi_refresh: 26.36% → 18.41%`).
  - Artefato: `C:\Users\Accorsi\AppData\Local\Temp\opencode\mirrorfast2-20261206-020352\candidate.apk`

---

## 3. Experimentos Testados e REJEITADOS / REVERTIDOS (Não Repetir!)

1. **`actormultitexcache`:** Falhou `scene_pixels` (`Reference mismatch: island frame 0`). Revertido limpo.
2. **`scriptedpawntick`** (overrides C++ com bytecode hash para `ScriptedPawn.Tick` [`size=560, 0x83bf267c24655685ULL`] e `DeusExDecal.ReattachDecal` [`size=61, 0x1a713dc323607701ULL`]):
   - `based_actor_index` PASS, mas ABBA em `01_NYC_UNATCOIsland` regrediu (`57.10 → 56.67 FPS`), BAAB `+0.68 FPS`. Revertido limpo.
3. **Novo PGO curto (`opende_11opt.profdata`, 30s parado na câmera fixa da ilha):**
   - Regrediu de `57.90 → 53.13 FPS` (`p95 = 33.40 ms`). Descartado; continuar usando `opende_b13.profdata`.
4. **`bspgatherfast`** (`nodeSurf[]` compacto + pool flat `batchHead`/`flatRanges` em `gatherVisible` + NEON `vst1q_u32` no EBO mapeado):
   - ABBA em `01_NYC_UNATCOIsland` regrediu (`57.59 → 57.42 FPS`), BAAB `57.71 → 58.52 FPS`. Revertido limpo.

---

## 4. Diagnóstico Atual de `00_Training` (Onde Estão os Próximos ~10 FPS até 60 FPS)

Câmera fixa de benchmark de `00_Training`:
- Mapa: `00_Training`
- Posição/Rotação: `pos=[-1149.2, 825.8, -80.2]`, `yaw=0`, `pitch=0` (`exec teleport -1149.2 825.8 -80.2 0`, `exec set DeusExPlayer ViewRotation (Pitch=0,Yaw=0,Roll=0)`)
- Scripts prontos em `C:\Users\Accorsi\AppData\Local\Temp\opencode\mirrorfast2-20261206-020352\`:
  - `measure-training.ps1` (8 janelas × 30s, `-ReloadEachWindow`, `perfhud 0`)
  - `summarize-training.py`

**Perfil medido em `00_Training` (`OpenDE_Bench` + `simpleperf` na main thread `SDLThread`):**
- `OpenDE_Bench` (com `mirrorfast=1`, `mirrorworker=1`, `perfhud 2`):
  - `tick=1.82 ms`, `render=17.52 ms`, `swap=2.05 ms`, `dc=171`, `tri=12304`
  - `bsp=1.22`, `act=2.42`, `sky=0.31`, `lgt=0.13`, `hud=1.125`, `ovl=~1.50`
  - **`mirrors[total=5.75 ms, occ=0.03, scene=5.63, views=2.0]`**
- **Descoberta chave de `OpenDE_MirrorDbg`:**
  - `view=1`: `n=(0,0,1)`, `d=-144.00`, **`spans=2`** (um espelho minúsculo de apenas 2 spans no `SpanBuffer 256×128` lá ao fundo!)
  - `view=2`: `n=(0,0,1)`, `d=-128.00`, **`spans=486`** (chão de mármore principal do hall)
- **Top símbolos `simpleperf` (main thread `SDLThread` em `00_Training`):**
  - `libmain.so`: `42.38%` | **`libGLES_mali.so`: `36.66%`** | `libc.so`: `10.23%` (`__memcpy` `6.77%`)
  - `Frame::step`: `5.98%`
  - **`SceneRenderer::sphereReachesVisible`: `4.51%`** (chamado nos espelhos!)
  - `SceneRenderer::drawMeshWith`: `2.57%`
  - `GLCanvas::drawRect`: `2.55%` (quando `PerfOverlay` está ligado)

### Próximos alvos de maior impacto em `00_Training` (`50.64 → 60 FPS`)
1. **Investigar `view=1` (`d=-144.00`, `spans=2`):**
   - Mesmo com `glScissor` apertado, `view=1` ainda faz toda a CPU + driver Mali de uma cena completa (`occludeView` + `markMirrors` + `glClear(DEPTH)` + `drawLevelGeometry` + `drawActors` + `drawDetail` + `flushBatches`, ~`2–3 ms/frame` + metade dos `dc=171`!).
   - Verificar se `view=1` é um falso positivo de baixa resolução do `SpanBuffer 256×128` atrás de uma porta/parede fechada ou se tem 0 geometria real visível no seu frustum/scissor.
2. **Acelerar `drawFrameContent` + shaders dentro de espelhos (`view.recursion > 0`):**
   - Habilitar `groupedLightUpload` em `ClipLitLightmapProgram` (`gl_shader.cc:880`) e `actormultitex` quando `state.clipCount > 0` (`gl_shader.cc:974`) — atualmente ambos ficam desligados nos espelhos!
   - Permitir `prepareAsyncActors` e `actorOccludedBySpanTiles` (ou frustum/cullPlanes check antes de `sphereReachesVisible`) dentro de `drawMirrors` — `sphereReachesVisible` está em `4.51%` da main thread em `00_Training`.
3. **Verificação de regressão pendente antes de promover defaults:**
   - Rodar `tests\android\run-scene-pixels.ps1` com as 13 opções ON e inspecionar visualmente `00_Intro.dx` (reflexo coplanar em `z = -128`), `00_Training.dx` e água (`01_NYC_UNATCOIsland`).

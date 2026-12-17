# Cadência a 60 FPS sem Frame Generation

Esta investigação tentou obter P95 de apresentação de 16,67 ms a 60 FPS sem
Frame Generation preservando a baixa latência do modo de apresentação imediata.
A referência é o MacBeth `19e085a`. O relatório anterior mediu 16,67 ms de P95
com `FNV_REFRESH_CADENCE=1` (`presentDrawable:afterMinimumDuration:`) ao custo
de uma mediana de 25,07 ms do hook até a exibição, ante 7,18 ms no controle.
Ver [medição anterior](SESSION-REPORT-2026-12-17-cpu-and-pacing.md).

## Método

- MacBook Air M1 (8 GB RAM), painel interno de 60 Hz, janela visível de
  1280 × 800 e renderização interna de 1088 × 680. Save 24, câmera parada na
  Strip, limite de 60 FPS, FG desligado, mtld3d p5 e VSync desativado nas
  preferências do jogo.
- Todas as variantes foram avaliadas com o mesmo perfil em cópias APFS isoladas
  de `GameData` e `UserDir`. Um processo novo carregou o save em cada execução.
  O analisador (`tools/bench/visible_pacing.py`) descartou três segundos após o
  primeiro command buffer de `SceneFX` e mediu os oito segundos seguintes. A
  captura de textura ocorreu depois da janela de medição.
- O intervalo apresentado (`display_ms`) é a diferença entre valores
  consecutivos de `MTLDrawable.presentedTime`. A latência do hook
  (`hook -> shown`) mede da entrada do hook até `presentedTime`. A estimativa
  `input -> shown` usa quadros com sequência correspondente e timestamps
  monotônicos; ela cobre mais etapas do pipeline, mas não inclui a latência
  física de periférico ou painel. Ver
  [timestamp de apresentação do Metal](https://developer.apple.com/documentation/metal/mtldrawable/presentedtime).
- O estado térmico foi monitorado continuamente (`thermal.csv` e
  `abba-thermal.log`): todas as amostras registraram condição nominal (`0`).

## Variantes testadas e resultados

Foram testados seis mecanismos distintos de apresentação/cadência em janela
visível a 60 FPS sem FG:

| Mecanismo / Variante | Execuções | FPS jogo | FPS tela | `display_ms` P95 (ms) | `display_ms` P99 (ms) | `hook -> shown` P50 (ms) | `hook -> shown` P95 (ms) | `input -> shown` P50 (ms) | Atrasados (>25 ms) | Não exibidos |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Controle imediato (`off`: `a0`, `a1`) | 2 | 59,77–60,01 | 58,81–59,87 | 27,85–30,34 | 38,32–43,13 | 4,95–16,31 | 26,66–45,64 | 22,05–30,73 | 6,40–17,57% | 1–8 |
| `FNV_REFRESH_CADENCE=1` (`m0`, `afterMinimumDuration: 16,17 ms`) | 1 | 60,00 | 60,00 | **16,67** | **16,67** | 29,45 | 29,46 | 44,97 | **0,00%** | **0** |
| Prazo absoluto (`deadline`: `d0`, `d1`, `presentDrawable:atTime:`) | 2 | 59,80–59,93 | 59,00–59,75 | **16,67** | 16,67–50,71 | 40,21–43,88 | 43,89–48,35 | 56,46–60,17 | 0,42–2,75% | 0–7 |
| Camada sincronizada (`displaySyncEnabled=YES`, 2 drawables: `layer2`, `synconly`, `phase5sync`) | 3 | 60,01–60,12 | 60,00 | **16,67** | **16,67** | 32,07–32,42 | 32,43–32,45 | 47,47–48,24 | **0,00%** | **0** |
| Camada sincronizada + `FNV_FRAME_LATENCY=1` (`synconlyQ1`, `phase5syncQ1`) | 2 | 60,00–60,01 | 60,00 | **16,67** | **16,67** | 32,04 | 32,11 | 47,77–47,78 | **0,00%** | **0** |
| `afterMinimumDuration:` reduzido (`short1` 1 ms, `short4` 4 ms, `min10` 10 ms, `min14` 14 ms) | 4 | 59,99–60,00 | 60,00 | **16,67** | **16,67** | **23,73**–31,83 | 23,74–31,87 | **39,78**–47,41 | **0,00%** | **0** |
| `CVDisplayLink` phase-lock + imediato (`phase3`) | 1 | 60,01 | 60,00 | **16,67** | **16,67** | 36,20 | 36,21 | 52,39 | **0,00%** | **0** |
| `CVDisplayLink` phase-lock + imediato (`phase4`) | 1 | 59,99 | 60,02 | 21,04 | 43,17 | 20,53 | 37,20 | 38,99 | 2,92% | **0** |
| `CVDisplayLink` phase-lock + imediato (`phase5`, inicial) | 1 | 59,99 | 59,99 | 17,73 | 18,46 | **6,17** | **7,62** | **22,00** | 0,21% | **0** |
| `CVDisplayLink` phase-lock + imediato (`phase6`) | 1 | 60,00 | 59,48 | 28,50 | 44,43 | 13,94 | 39,20 | 31,49 | 8,63% | 4 |
| `CVDisplayLink` phase-lock + imediato (`phase7`) | 1 | 59,98 | 59,09 | 20,03 | 37,17 | **6,11** | 23,54 | **21,60** | 3,81% | 7 |

## Diagnóstico técnico por mecanismo

### 1. Prazo absoluto (`presentDrawable:atTime:`)

O protótipo `FNV_REFRESH_CADENCE=deadline` rastreou o último `presentedTime`
real em nanosegundos e programou o próximo drawable para o múltiplo seguinte do
período dentro de uma janela de 1,5 a 12 ms no futuro usando
[`present(_:atTime:)`](https://developer.apple.com/documentation/metal/mtlcommandbuffer/present(_:attime:)).
Nos dois testes (`d0`, `d1`), os quadros agendados foram exibidos cerca de dois
ciclos (~33,33 ms) após o prazo solicitado, elevando a mediana de `hook -> shown`
para 40,21–43,88 ms. Foi o pior resultado de latência e foi descartado.

### 2. Sincronização de camada e `afterMinimumDuration:`

Habilitar `CAMetalLayer.displaySyncEnabled = YES` com `maximumDrawableCount = 2`
— com ou sem limitador de CPU e mesmo com `FNV_FRAME_LATENCY=1` — entregou P95 e
P99 exatos de 16,67 ms, mas manteve `hook -> shown` cravado em 32,04–32,42 ms
(~2 quadros no compositor WindowServer).

Reduzir `afterMinimumDuration:` (1, 4, 10 e 14 ms) continuou acionando a fila
síncrona do CoreAnimation/WindowServer: mesmo com `afterMinimumDuration:0.001`
a mediana foi 31,83 ms, e o melhor caso (`min14`, 14 ms) ficou em 23,73 ms —
ainda ~17–19 ms acima da apresentação imediata.

### 3. Alinhamento de fase via `CVDisplayLink` + apresentação imediata

Alinhar a liberação do limitador de CPU ao vblank (`CVDisplayLink`, com
`lead_ms` de 3 a 7 ms e limite de 1 entrega por ciclo) mantendo apresentação
imediata (`displaySyncEnabled = NO`) revelou uma janela extremamente estreita:

- Em `phase3`, o envio caiu dentro da janela de composição síncrona do
  WindowServer (P95 16,67 ms, mas `hook -> shown` saltou para 36,20 ms).
- Em `phase5`, a execução inicial atingiu P95 de 17,73 ms (P99 18,46 ms, 0,21%
  atrasados, 0 não exibidos) com apenas 6,17 ms de `hook -> shown` (P95 7,62 ms).
- Porém, `phase4` (21,04 ms P95 / 20,53 ms latência) e `phase6` (28,50 ms P95 /
  13,94 ms latência) degradaram imediatamente com ±1 ms de deslocamento.
- Na confirmação intercalada A/B/B/A (`phase5`, `off`, `off`, `phase5`) no mesmo
  Save 24 estático, `phase5` marcou P95 de **22,79 ms** (P99 33,33 ms, CPU P50
  10,86 ms) e **17,46 ms** (P99 27,10 ms, CPU P50 10,59 ms), contra **24,12 ms**
  e **25,70 ms** no controle `off`.

Ou seja: no modo imediato em janela, `presentedTime` não é quantizado ao vblank
e a margem de fase antes do prazo do WindowServer é menor que 1 ms. Uma variação
de apenas ~0,3 ms no tempo de CPU (ou qualquer troca de cena com custo de
CPU/GPU diferente) desloca a entrega para fora da janela, tornando o
alinhamento fixo por `lead_ms` frágil demais para uso em produção.

## Validação visual e testes

- **Paridade visual (SSIM)**: todas as capturas comparadas contra `new-60-0-a0.png`
  ficaram entre **0,998545** e **0,999835**, dentro da variação normal entre
  repetições da cena estática na Strip.
- **Testes automatizados**: `/usr/bin/python3 tests/postprocess_fastpath_test.py`,
  `tests/apple_fg_test.py` e `tests/performance_policy_test.py` passaram após
  reverter o protótipo `deadline` em `macos/FNVPostProcess.m`.

## Conclusão e recomendação

Em janela visível a 60 Hz no macOS, o compositor WindowServer impõe um piso de
~1,5 a 2 quadros (~23,7–32,4 ms de `hook -> shown`) em **todas** as APIs de
apresentação sincronizada com o vblank (`afterMinimumDuration:`, `atTime:` e
`displaySyncEnabled = YES`, mesmo com `maximumDrawableCount = 2` e
`FNV_FRAME_LATENCY=1`). Por outro lado, manter `displaySyncEnabled = NO` com
apresentação imediata preserva baixa latência (~5–7 ms), mas impede travar o
P95 em 16,67 ms de forma estável mesmo com alinhamento de fase por
`CVDisplayLink`.

Decisão adotada para o MacBeth:
- **Reverter** o protótipo `FNV_REFRESH_CADENCE=deadline` (`presentDrawable:atTime:`)
  e **não incorporar** `phaselock`, mantendo `macos/FNVPostProcess.m` limpo em
  `19e085a`.
- **Manter o padrão atual** (`FNV_REFRESH_CADENCE` desligado) para menor
  latência em modo janela.
- **Manter `FNV_REFRESH_CADENCE=1` opt-in** para quem prioriza cadência exata de
  16,67 ms aceitando a fila do compositor.
- Para atingir 16,67 ms sem latência de compositor no futuro, o caminho técnico
  viável no macOS é testar **direct-to-display fullscreen exclusivo** (contornando
  o WindowServer) ou painéis **ProMotion / VRR (120 Hz)**.

Os logs, JSONs, capturas, `timings.txt`, `visual-comparison.txt` e scripts de
teste ficaram arquivados em
`~/.codex/visualizations/2026/12/16/01a27fbd-5665-75e2-a09b-f03945e1fa06/pacing60`.

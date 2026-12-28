# Frame pacing no MacBeth com mtld3d 0.21.0-p1

O limitador de CPU continua como padrão. A apresentação nativa é uma opção experimental para quem prioriza intervalos regulares e aceita mais latência. Para comparar no jogo, use um limite positivo, desligue VSync e geração de quadros, inicie com `FNV_FRAME_PACING=cpu` ou `FNV_FRAME_PACING=native` e alterne com **Shift+F8**. Sem essa variável o atalho fica livre.

O bridge aplica `mtld3d_set_max_fps` ao dispositivo na thread de apresentação do jogo antes do próximo Present bloqueante. Ao voltar para CPU, passa zero para remover o limite nativo. Se o hook do MacBeth assume o drawable, ele agenda a mesma duração via `afterMinimumDuration`. O teste compara as estratégias completas. A chamada isolada da API usa o mesmo limite de `present.maxFps`.

## Medições de 28/12/2026

Fallout New Vegas, MacBook Air M1, painel interno de 60 Hz, alvo de 60 FPS. O P95 e o P99 são dos intervalos entre quadros exibidos em ms. A coluna de atrasos conta intervalos acima de 25 ms. A latência do hook é medida da entrada do callback até `MTLDrawable.presentedTime`.

| Cena | Modo | FPS tela | P95 | P99 | Atrasos | Não exibidos | Hook P50 / P95 (ms) | Entrada P50 / P95 (ms) | Pares de entrada / exibidos |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Strip direta | CPU | 59,72 | 19,41 | 22,14 | 0,94% | 0 | 4,70 / 20,00 | 21,79 / 37,41 | 879 / 955 |
| Strip direta | Nativo | 59,66 | 16,67 | 16,67 | 0,21% | 0 | 32,85 / 54,82 | 43,76 / 44,34 | 721 / 1429 |
| The Tops | CPU | 59,23 | 18,07 | 33,33 | 1,59% | 9 | 6,51 / 21,68 | 26,25 / 68,79 | 946 / 946 |
| The Tops | Nativo | 59,62 | 16,67 | 16,67 | 0,42% | 0 | 34,78 / 47,11 | 60,88 / 61,45 | 953 / 953 |
| Strip + ReShade | CPU | 59,41 | 23,77 | 27,63 | 3,58% | 1 | 4,80 / 13,87 | 21,75 / 31,81 | 928 / 951 |
| Strip + ReShade | Nativo | 59,75 | 16,67 | 16,67 | 0,21% | 0 | 48,42 / 48,67 | — | 0 / 956 |

Nas 13 rodadas, medimos 6.190 quadros exibidos. O modo nativo manteve P95 e P99 em 16,67 ms nos três cenários. A mediana do hook até a tela subiu entre 28 e 44 ms. No The Tops, onde todos os quadros exibidos tiveram pares válidos de entrada, a mediana estimada da entrada até a tela subiu 34,63 ms. Em janela com ReShade, nenhuma das duas rodadas nativas teve pares válidos para estimar a latência de entrada.

## Método e limites

- Cada rodada iniciou um processo novo da mesma compilação local, em cópias APFS de GameData e UserDocuments. A câmera ficou parada. Foram descartados os primeiros 3 s a partir do primeiro comando SceneFX e medidos os 8 s seguintes com [visible_pacing.py](../tools/bench/visible_pacing.py). Os percentis agrupam amostras de cada modo sem calcular intervalos entre execuções. FPS é a média das taxas por execução.
- Strip direta, save 24, fullscreen 2560 × 1600, escala 50%, bilinear. O hook devolveu 0. Ordem CPU, nativo, nativo, nativo e CPU. Uma rodada nativa extra compensou a ausência de pares válidos de entrada em outra, mantida na análise de apresentação.
- The Tops, save 31, fullscreen 2560 × 1600, escala 50%, MetalFX Spatial. O hook devolveu 2. Ordem nativo, CPU, CPU e nativo.
- Strip em janela, save 24, 1280 × 800 solicitados, drawable inicial de 1126 × 704, escala 100%, ReShade Vibrance a 0,15. O hook devolveu 2. Ordem CPU, nativo, nativo e CPU.
- Variáveis comuns para repetição com o save desejado como mais recente na cópia isolada.

```sh
export FNV_SKIP_LAUNCHER=1 FNV_STDERR=1 FNV_RENDERER=mtld3d FNV_FRAME_TRACE=1
export FNV_MAX_FPS=60 FNV_NOVSYNC=1 FNV_LSFG=0 FNV_AA=0 FNV_SHARPNESS=0
export FNV_SCENE_GTAO=2 FNV_SCENE_BLOOM=1 FNV_SCENE_CONTACT_SHADOWS=1
export MTL_HUD_ENABLED=0 FNV_QUIT_AFTER=42 FME_AUTORUN_FRAME=100 FME_AUTORUN=@latest
```

A estimativa de entrada usa o último poll do jogo e a exibição, com o mesmo número de quadro e ordem temporal válida, como em [frame_trace.py](../tools/bench/frame_trace.py). A cobertura varia entre rodadas. Dê preferência à latência do hook para comparar todos os quadros. A medição exclui o tempo físico do periférico e do painel.

As amostras térmicas foram nominais. O Mac passou de bateria para alimentação externa durante a sessão. As séries são curtas e cada cenário combina uma cena e uma configuração gráfica. Compare os modos dentro da mesma cena. Um único painel fixo de 60 Hz não permite prever o comportamento em ProMotion.

## Experimento de fila de apresentação (`FNV_FRAME_LATENCY=1` e `FNV_FRAME_LATENCY=2`)

As duas séries usaram a mesma compilação local `mtld3d-v0.21.0-p1`, `FNV_FRAME_PACING=native`, alvo de 60 Hz / 60 FPS, VSync e geração de quadros desligados, 3 s de aquecimento e 8 s medidos, estado térmico nominal (`0`) e `0` quadros não exibidos em todas as execuções: 12 execuções / 5.376 quadros exibidos em `q1` e 12 execuções / 5.682 quadros exibidos em `q2`.

Cada série usou uma matriz simétrica invertida de 12 execuções comparando `base` (fila padrão, `present.maxFrameLatency = auto`) com `q1` (`FNV_FRAME_LATENCY=1`) ou `q2` (`FNV_FRAME_LATENCY=2`). Em `q2`, o `shaderCache` também foi clonado via APFS, a alimentação permaneceu na tomada (`97% → 98%`) e os logs do `mtld3d` confirmaram explicitamente `present.maxFrameLatency = 2` em todas as 6 execuções `q2` e `auto` em todas as 6 execuções `base`.

Série `pacing-q1-0.21.0`:

| Cena | Fila | FPS tela | P95 | P99 | Atrasos | Não exibidos | Hook P50 / P95 (ms) | Entrada P50 / P95 (ms) | Pares de entrada / exibidos |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Strip direta | base | 59,75 | 16,67 | 16,67 | 0,21% | 0 | 48,49 / 48,77 | 43,43 / 44,40 | 338 / 955 |
| Strip direta | q1 | 57,81 | 16,67 | 16,67 | 0,33% | 0 | 21,35 / 21,86 | — | 0 / 925 |
| The Tops | base | 59,69 | 16,67 | 16,67 | 0,21% | 0 | 45,68 / 47,19 | 60,82 / 61,44 | 954 / 954 |
| The Tops | q1 | 39,64 | 33,33 | 33,33 | 50,08% | 0 | 28,84 / 29,78 | 43,85 / 44,30 | 635 / 635 |
| Strip + ReShade | base | 59,75 | 16,67 | 16,67 | 0,21% | 0 | 48,44 / 48,73 | — | 1 / 956 |
| Strip + ReShade | q1 | 59,44 | 16,67 | 16,67 | 0,32% | 0 | 21,51 / 21,80 | — | 0 / 951 |

Série `pacing-q2-0.21.0`:

| Cena | Fila | FPS tela | P95 | P99 | Atrasos | Não exibidos | Hook P50 / P95 (ms) | Entrada P50 / P95 (ms) | Pares de entrada / exibidos |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Strip direta | base | 59,69 | 16,67 | 16,67 | 0,21% | 0 | 48,83 / 54,71 | 44,05 / 44,34 | 347 / 954 |
| Strip direta | q2 | 57,80 | 16,67 | 16,67 | 0,33% | 0 | 32,84 / 38,16 | — | 0 / 924 |
| The Tops | base | 59,25 | 16,67 | 16,67 | 0,74% | 0 | 31,46 / 46,81 | 46,01 / 61,20 | 948 / 948 |
| The Tops | q2 | 59,37 | 16,67 | 16,67 | 0,53% | 0 | 27,27 / 31,04 | 41,68 / 44,88 | 950 / 950 |
| Strip + ReShade | base | 59,62 | 16,67 | 16,67 | 0,42% | 0 | 48,44 / 55,02 | — | 2 / 954 |
| Strip + ReShade | q2 | 59,50 | 16,67 | 16,67 | 0,32% | 0 | 38,54 / 40,35 | — | 0 / 952 |

Em `winrs-24-base` das duas séries, apenas 1–2 quadros tiveram pares válidos de entrada (`1 / 956` em `q1` e `2 / 954` em `q2`), por isso a latência de entrada foi omitida (`—`). Em `fs-31-q1`, o P50 individual foi de `16,67 ms` (execução 1, `50,00%` de atrasos) e `33,33 ms` (execução 2, `50,16%` de atrasos), agregando `33,33 ms`. Em `fast-24-q1-1` (`56,24 FPS`) e `fast-24-q2-1` (`56,11 FPS`), uma única trava isolada de `516,68 ms` ocorreu a `~0,33–0,41 s` dentro da janela medida, apenas na primeira execução de cada nova cópia APFS (mesmo com o `shaderCache` clonado em `q2`). Excluindo esse único evento, restam `60,00 FPS` (`q1`) e `59,86 FPS` (`q2`); a execução 2 sustentou `59,37 FPS` (`q1`) e `59,50 FPS` (`q2`) com `dmax = 83,33 ms`.

- Strip direta: `q1` reduziu `hook50` em `27,14 ms` (`48,49 → 21,35`); `q2` reduziu `hook50 / hook95` em `15,99 / 16,55 ms` (`48,83 / 54,71 → 32,84 / 38,16`).
- The Tops: `q1` regrediu para `39,64 FPS` e `50,08%` de atrasos (`P95 = P99 = 33,33 ms`, com P50 de `guest_cpu_ms` subindo de `16,24–16,35` para `17,11–17,24 ms`); `q2` restaurou `59,37 FPS` e `0,53%` de atrasos (`P95 = P99 = 16,67 ms`), reduzindo `hook95` em `15,77 ms` (`46,81 → 31,04`) e `poll95` em `16,32 ms` (`61,20 → 44,88`) em relação ao `base` da mesma sessão.
- Strip + ReShade: `q1` reduziu `hook50` em `26,93 ms` (`48,44 → 21,51`); `q2` reduziu `hook50 / hook95` em `9,90 / 14,67 ms` (`48,44 / 55,02 → 38,54 / 40,35`).

## Validação em modo CPU

As duas séries adicionais usaram `mtld3d-v0.21.0-p1`, alimentação na tomada (`AC Power`), estado térmico nominal (`0`) e logs do `mtld3d` confirmando `present.maxFrameLatency = 2` nas execuções `q2` e `auto` nas `base`, com `traces.zip` validado em 28 arquivos.

Série `pacing-cpu-q2-0.21.0` (12 execuções / 5.666 quadros exibidos, matriz invertida `base` vs. `q2`, `FNV_FRAME_PACING=cpu`, `AC Power` 100%):

| Cena | Fila | FPS tela | P95 | P99 | Atrasos | Não exibidos | Hook P50 / P95 (ms) | Entrada P50 / P95 (ms) | Pares de entrada / exibidos |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Strip direta | base | 59,85 | 20,16 | 45,45 | 2,62% | 0 | 4,58 / 33,05 | 21,55 / 49,49 | 890 / 956 |
| Strip direta | q2 | 57,95 | 19,53 | 22,63 | 0,86% | 1 | 4,95 / 16,90 | 22,39 / 35,09 | 874 / 928 |
| The Tops | base | 58,57 | 18,49 | 33,33 | 2,46% | 3 | 11,04 / 34,27 | 28,10 / 60,89 | 938 / 938 |
| The Tops | q2 | 59,39 | 20,18 | 38,77 | 2,22% | 5 | 7,47 / 38,14 | 27,75 / 60,05 | 946 / 946 |
| Strip + ReShade | base | 59,68 | 23,72 | 28,60 | 1,26% | 2 | 4,13 / 24,12 | 21,48 / 40,50 | 946 / 954 |
| Strip + ReShade | q2 | 58,97 | 21,71 | 45,17 | 4,88% | 12 | 5,17 / 34,57 | 21,97 / 51,79 | 937 / 944 |

Nota: `fast-24-q2-1` repetiu a trava inicial de `516,68 ms` (`0,32 s` dentro da janela); a execução 2 atingiu `59,73 FPS`, `0,42%` de atrasos, `0` não exibidos e P99 de `21,09 ms`. Agregado: `cpu-base` `5` não exibidos / `59,37 FPS` / `2,11%` de atrasos; `cpu-q2` `18` não exibidos / `58,77 FPS` / `2,67%` de atrasos.

Série controlada `pacing-cpu-q2-winrs-0.21.0` (1 warmup descartado + 6× `base` vs. 6× `q2` em ordem ABBA, `winrs-24`, `FNV_FRAME_PACING=cpu`, `AC Power` 100%, zero travas `>100 ms`, `dmax` de `50,00–93,84 ms`, 5.718 quadros exibidos):

| Cena | Fila | FPS tela | P95 | P99 | Atrasos | Não exibidos | Hook P50 / P95 (ms) | Entrada P50 / P95 (ms) | Pares de entrada / exibidos |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Strip + ReShade (6×) | base | 59,56 | 23,04 | 25,78 | 1,47% | 8 | 5,10 / 20,97 | 22,51 / 38,76 | 2.826 / 2.859 |
| Strip + ReShade (6×) | q2 | 59,58 | 23,61 | 26,61 | 2,00% | 7 | 7,70 / 34,55 | 24,45 / 46,82 | 2.832 / 2.859 |

Teste de permutação bilateral: não exibidos média `1,33` vs. `1,17` (mediana `1,50` vs. `0,50`, `p = 1,0000`); FPS `59,56` vs. `59,58` (`p = 0,8853`); `late_pct` `1,47%` vs. `2,00%` (`p = 0,6320`); `p95` `p = 0,2554`; `p99` `p = 0,7056`; `hook50` `p = 0,9329`; `hook95` `p = 0,3636`; `input50` `p = 0,6926`; `input95` `p = 0,4048`. Sensibilidade agregada 8×8 (com `pacing-cpu-q2-0.21.0`): não exibidos `10` vs. `19` (`p = 0,4724`), todas as métricas com `p ≥ 0,1843` — sem regressão estatisticamente significativa; o pico anterior em `winrs-24-q2` reflete ruído bimodal de fase/batimento também observado em `base`.

## Conclusão

Manter o **limitador de CPU** como padrão para a menor latência (`hook50 = 4,70–6,51 ms`, embora com P99 de `22,14–33,33 ms` e `10` quadros não exibidos em `fs-31` e `winrs-24`). **`FNV_FRAME_LATENCY=1`** não deve ser o padrão para o ritmo nativo pela regressão para `~40 FPS` em cenas pesadas como The Tops. **`FNV_FRAME_LATENCY=2`** é o melhor equilíbrio para o modo experimental **Smooth** (`P95 = P99 = 16,67 ms`, `0` quadros não exibidos, cerca de 1 quadro a menos de latência na cauda nos três cenários sem derrubar The Tops). A validação em modo CPU não mostrou regressão estatisticamente significativa; assim, `FNV_FRAME_PACING=native` agora usa `present.maxFrameLatency=2` por padrão em bibliotecas suportadas, a menos que `FNV_FRAME_LATENCY` (por exemplo `1`, `2` ou `auto`) ou `present.maxFrameLatency` em `MTLD3D_CONFIG` esteja definido explicitamente, enquanto o modo padrão, `FNV_FRAME_PACING=cpu` e bibliotecas mais antigas permanecem em `auto`.

Arquivos: `~/.codex/visualizations/2026/12/22/01a29ec3-f8f9-72b2-8629-2c5f18d469b4/pacing-q1-0.21.0/` e `~/.codex/visualizations/2026/12/22/01a29ec3-f8f9-72b2-8629-2c5f18d469b4/pacing-q2-0.21.0/`, cada um com `summary.csv`, `runs.csv` e `traces.zip` validado com 28 arquivos. Novos arquivos: `~/.codex/visualizations/2026/12/22/01a29ec3-f8f9-72b2-8629-2c5f18d469b4/pacing-cpu-q2-0.21.0/` e `~/.codex/visualizations/2026/12/22/01a29ec3-f8f9-72b2-8629-2c5f18d469b4/pacing-cpu-q2-winrs-0.21.0/`.

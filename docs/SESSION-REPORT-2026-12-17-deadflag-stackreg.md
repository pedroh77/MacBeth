# Eliminação de flags mortas e rastreamento de ponteiros de stack (`stack_regs`)

Esta investigação avaliou duas otimizações globais no tradutor C
(`tools/translate/flaglive.py` e `tools/translate/emit.py`) com o objetivo de
reduzir o tempo de CPU por quadro no cenário CPU-bound de Fallout: New Vegas
(Save 31, *The Tops Casino Main Floor*):

1. **Poda intra-instrução de flags e temporários `unique` mortos** usando as
   máscaras `live_for_mem_after` de `flaglive.py` (evitando emitir cálculos de
   `fCF`/`fOF`/`fSF`/`fZF`/`fPF`, `__builtin_popcountll` e declarações
   `uint8_t UQ[]` não utilizados).
2. **Rastreamento intra-bloco de GPRs derivados de stack (`stack_regs`)**
   propagando `LEA`/`MOV`/`ADD`/`SUB` a partir de `ESP` e `EBP` (com
   invalidação em alvos de salto, `CALL`/`CALLIND`/`CALLOTHER`, desvios
   intra-instrução, escritas parciais, pivô de stack e escape de ponteiro de
   stack para heap) para omitir barreiras TSO (`LDM`/`STM`/`LDMW`/`STMW`) em
   acessos provadamente locais à stack.

A referência (build **A**) é o MacBeth `9bd9938` (`-O1`, cache de objetos
existente); o candidato (build **B**) foi re-emitido e recompilado do zero em
`-O1` com as duas otimizações ativas.

## Método

- MacBook Air M1 (8 GB RAM), macOS, janela visível `1280 × 800`, renderização
  interna `1088 × 680` (`scale=85%`, `upscaler=metalfx-spatial`, `aa=off`,
  `sharpness=0`, `preset=4`), limite de 120 FPS, Frame Generation desligado,
  `FNV_NOVSYNC=1`, `FNV_SCRIPT_EXT=1`, `FNV_FRAME_TRACE=1`.
- Isolamento completo em `/tmp/macbeth-opt2` com clones APFS (`/bin/cp -cR`) de
  `GameData` e `UserDocuments`, `HOME` e `CFFIXED_USER_HOME` redirecionados
  para diretório temporário (`[modmgr] game=FalloutNV profile=Default mods=0
  plugins=17 saves_iso=0 ini_iso=0`).
- Sequência intercalada **A1, B1, B2, A2, A3, B3** carregando automaticamente
  `Save 31   Courier  The Tops Casino Main Floor  00 17 33.fos` via
  `FME_AUTORUN=@latest` (`FME_AUTORUN_FRAME=330`, `FNV_QUIT_AFTER=50`), com
  pausa de 5 s entre execuções e monitoramento térmico (`pmset -g therm`) antes
  e depois de cada rodada.
- Análise por `tools/bench/visible_pacing.py --target 120 --refresh 60
  --warmup 3 --seconds 8` (descarta 3 s após o primeiro command buffer de
  `SceneFX` e mede os 8 s seguintes) + extração de `guest_cpu_ms` na mesma
  janela temporal.

## Impacto estático (C gerado e binário ARM64 `-O1`)

| Métrica | Build A (`9bd9938`) | Build B (`dead-flag` + `stack_regs`) | Delta (B − A) |
| --- | ---: | ---: | ---: |
| Linhas de C geradas (382 TUs) | 21.685.307 | 19.071.156 | −2.614.151 (−12,1%) |
| Tamanho do C gerado (bytes) | 972.083.738 | 837.670.387 | −134.413.351 (−13,8%) |
| `__builtin_popcountll` no C | 455.130 | 161.965 | −293.165 (−64,4%) |
| `LDM` no C | 509.316 | 503.825 | −5.491 (−1,1%) |
| `STM` no C | 193.038 | 188.448 | −4.590 (−2,4%) |
| `LDMW` / `STMW` no C | 10.810 / 5.355 | 10.753 / 5.294 | −57 / −61 |
| Total de barreiras TSO removidas | — | — | **−10.199** |
| `__TEXT,__text` (bytes, `-O1`) | 90.816.064 | 90.655.732 | **−160.332 (−0,18%)** |
| `b_b70820` (#1 mais quente): insns / `ldapr` / `dmb` / `cnt` | 2.265 / 44 / 35 / 0 | 2.227 / 44 / 27 / 0 | −38 / 0 / **−8 (−22,9%)** / 0 |
| `g_43f8d0` (#2 mais quente): insns / `ldapr` / `dmb` / `cnt` | 1.602 / 55 / 56 / 0 | 1.602 / 55 / 56 / 0 | 0 / 0 / 0 / 0 |

## Resultados em runtime — Save 31 (intercalado A/B/B/A/A/B)

Todas as 6 rodadas completaram em condição térmica **nominal** (`CPU_Speed_Limit`
sem estrangulamento antes e depois de cada rodada).

| Rodada | Build | `guest_fps` | `display_fps` | `guest_ms` média (ms) | `guest_ms` P50 (ms) | `guest_cpu_ms` média (ms) | `guest_cpu_ms` P50 (ms) | `scene_gpu` P50 (ms) | Térmico |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| A1 | A | 56,90 | 56,79 | 17,57 | 17,51 | 17,56 | 17,49 | 7,78 | nominal |
| B1 | B | 56,40 | 56,40 | 17,73 | 17,66 | 17,72 | 17,66 | 7,84 | nominal |
| B2 | B | 56,82 | 56,58 | 17,60 | 17,56 | 17,58 | 17,54 | 7,83 | nominal |
| A2 | A | 56,68 | 56,30 | 17,64 | 17,60 | 17,63 | 17,58 | 7,70 | nominal |
| A3 | A | 57,08 | 56,96 | 17,52 | 17,48 | 17,51 | 17,48 | 7,73 | nominal |
| B3 | B | 57,01 | 56,63 | 17,54 | 17,48 | 17,53 | 17,47 | 7,71 | nominal |

**Resumo agregado (A vs B):**

| Métrica | A média (mediana) `[mín..máx]` | B média (mediana) `[mín..máx]` | Delta (B − A) |
| --- | --- | --- | ---: |
| `guest_fps` | 56,89 (56,90) `[56,68..57,08]` | 56,74 (56,82) `[56,40..57,01]` | −0,14 (−0,25%) |
| `guest_ms` média | 17,58 (17,57) `[17,52..17,64]` | 17,62 (17,60) `[17,54..17,73]` | +0,05 ms (+0,26%) |
| `guest_cpu_ms` média | 17,56 (17,56) `[17,51..17,63]` | 17,61 (17,58) `[17,53..17,72]` | +0,05 ms (+0,26%) |
| `guest_cpu_ms` P50 | 17,52 (17,49) `[17,48..17,58]` | 17,56 (17,54) `[17,47..17,66]` | +0,04 ms (+0,22%) |
| `scene_gpu` P50 | 7,74 (7,73) `[7,70..7,78]` | 7,79 (7,83) `[7,71..7,84]` | +0,05 ms (+0,71%) |

## Diagnóstico técnico

1. **Clang `-O1` já elimina quase todas as flags mortas e `popcountll`**:
   embora o código C tenha encolhido em **134,4 MB (−13,8%)** e perdido
   **293.165 `__builtin_popcountll`**, o binário ARM64 reduziu apenas
   **160 KB (−0,18%)**. Na função #1 (`b_b70820`), o baseline `-O1` já tinha
   **`0` instruções `cnt`** mesmo com `40` chamadas a `__builtin_popcountll` no
   C gerado. Além disso, a poda de flags mortas em `CMP` altera o número de
   ocorrências literais de constantes esperadas por `tools/script_ext_patches.py`
   em 5 blocos `CMP` (que assumem `expected_count == 3`).
2. **A redução de −160 KB veio quase integralmente das −10.199 barreiras TSO de
   `stack_regs`**, mas o impacto em runtime foi nulo (**−0,25%**, dentro do
   ruído de ±0,35%): nas funções mais quentes do Save 31, a vasta maioria das
   barreiras TSO recai sobre ponteiros de objetos no **heap** (não derivados de
   `ESP`/`EBP`). Mesmo removendo 8 `dmb` em `b_b70820` (`35 → 27`), `b_b70820`
   manteve `44 ldapr + 27 dmb` e `g_43f8d0` manteve `55 ldapr + 56 dmb` sem
   nenhuma barreira removida.

## Decisão e próximos passos

- **Alterações revertidas**: `tools/translate/flaglive.py`,
  `tools/translate/emit.py` e `tests/emit_perf_test.py` foram revertidos ao
  estado limpo de `37d3157` para evitar complexidade no tradutor (e acoplamento
  com `tools/script_ext_patches.py`) sem ganho mensurável em runtime.
- **Próximos experimentos de CPU de maior sinal**:
  1. Medir o **teto real do custo de TSO (`LDAPR`/`DMB`)** no Save 31 (build
     descartável comparando TSO ligado vs acessos sem barreira) para quantificar
     o ganho máximo possível antes de investir em análise de alias de heap.
  2. Avaliar **compilação seletiva (`-O2` / `-Os`) nas hot TUs** em vez de `-O1`
     global no mesmo benchmark intercalado do Save 31.

# Handoff de CPU Profiling, Recompilador e Continuação de Performance (MacBeth + mtld3d)

**Data:** 17 de dezembro de 2026  
**Continuação direta de:** `docs/HANDOFF-PERFORMANCE-PACING-AND-MTLD3D-SUITE-2026-12-16.md`  
**Máquina:** Apple Silicon M1, 8 GB RAM, macOS 27.3, display interno Retina 60 Hz (`maximumFramesPerSecond=60`)  
**Repositórios:** `/Users/pedro/git/MacBeth` (`main` @ `ba62249`) e `/Users/pedro/git/mtld3d` (`feat/macbeth-v0.19.0` @ `16965138`)

---

## 1. Resumo executivo (o que mudou desde o handoff de 16/12)

Todas as pendências abertas no handoff de 16/12 foram concluídas, fatiadas em commits limpos, publicadas e liberadas em release, e a investigação avançou para a **Prioridade 1 (gargalo de CPU na thread principal de gameplay na New Vegas Strip)** até entregar a primeira otimização estrutural do recompilador (`emit.py` + `flaglive.py`):

1. **Fechamento dos gates do `mtld3d` + release `mtld3d-v0.19.0-p5`**:
   - Corrigido o bug remanescente de RESZ escalado (`unix/unix/src/encoder/depth.rs`: `source_logical_size: destination_size`).
   - Todos os gates verdes com exit 0: `make check`, `make clippy-native-d3d`, `make test-e2e-native-d3d` (**1.302 passed, 0 failed, 15 ignored**), `make native-d3d`.
   - Fatiado em 3 commits limpos e enviado para `fork/feat/macbeth-v0.19.0` (`16965138`).
   - Workflow `.github/workflows/build-mtld3d.yml` executado com sucesso e release **`mtld3d-v0.19.0-p5`** publicada em `pedroh77/MacBeth` (`libmtld3d-macos-arm64.dylib` + `.sha256`), com `quick-install.sh` atualizado e endurecido (`b21a7b4`, `578ac29`).
2. **Fechamento da matriz visível 16/16 + rebase dos PRs `#23–#26`**:
   - Concluídas as 16 execuções válidas (`60_fg0`, `60_fg5`, `120_fg0`, `120_fg5` × baseline vs modificado × 2 repetições A/B/B/A) na Strip (Save 24), com validação visual por PNG e térmico `nominal→nominal`.
   - Mudanças do `MacBeth` fatiadas em 5 commits limpos (`2d80d49`..`c4c1453`), rebasadas sem conflito sobre os PRs `#23–#26` (`8637955`) e enviadas para `origin/main`.
3. **Prioridade 1 — Time Profiler da thread principal de CPU na Strip**:
   - Capturadas **11.087 amostras** (10.990 ativas de CPU) no Save 24 (`1280×800`, 120 FPS, FG off).
   - **Diagnóstico central**: o gargalo é **CPU-bound (10,52 ms P50 / 10,58 ms média)**, e **90,43% (9,563 ms/frame)** está dentro do **código recompilado do guest (`g_*` / Gamebryo)** — não em Metal, não em shims e 0,00% em Unicorn.
   - Alta concentração por TU: **Top 5 = 28,45%**, **Top 10 = 42,07%**, **Top 20 = 57,97%**, **Top 50 = 80,08%** do tempo de CPU do guest.
4. **Experimento `-O1` vs `-O2-top50` vs `-O3-top50` no M1 8 GB**:
   - M1 8 GB tolerou `-O3` nas top 50 TUs com `--jobs 2` (**0 swaps**, pico 634 MB RSS, 99,1 s).
   - Ganho de `-O3-top50` sobre `-O1`: **+2,85% Guest FPS (`91,34 → 93,94`)** e **−2,7% CPU P50 (`10,52 → 10,24 ms`)** (sinal pequeno mas positivo).
5. **Quick wins de runtime (`aa1ddb9`, commitado e enviado)**:
   - `shims_sync.c`: cache atômico relaxed de `FNV_TRACE_SYNC` + retorno antecipado antes de tocar `_Thread_local diagnostic_calls` (zerou 56/56 amostras de `_tlv_get_addr` vindas de `host_sync_boundary`).
   - `rt_dispatch.c`: guard único frio `a >= 0xFEE00000u` antes de `fme_macbeth_is_hostfn`/imports/scripts + guarda `rt_trace_voice()` antes das 5 comparações de endereço (`fme_macbeth_is_hostfn` caiu para 5 amostras).
   - Higiene confirmada via disassembly e sampling, mas impacto isolado no FPS da Strip abaixo do ruído de execução.
6. **Especialização de liveness por call-site no recompilador (`ba62249`, commitado e enviado)**:
   - Substituído o spill/reload global `SAVE_REGS`/`LOAD_REGS` por análise interprocedural *whole-program* (`may_write` + `entry_live_in`) + 3 passes intraprocedurais (`live_for_mem`, `may_dirty`, `need_local`) em bitmask de 23 bits cobrindo **GPRs + flags + x87 (`st0..st7`)** e especializando também `LOAD_ENTRY`, `RETURN` e tail calls.
   - Em todo o Fallout: New Vegas (**93.504 funções emitidas, 5 puladas**, 370.281 call/tail sites):
     - **−69,1% stores** e **−72,2% loads** em fronteiras de chamada no C gerado (`4,24M → 1,31M` stores; `4,26M → 1,19M` loads).
     - Seção ARM64 `__text` encolheu **−19,7% (−22,55 MB: `114,61 MB → 92,06 MB` em `-O1`)**.
     - `g_44e550`: **702 → 442 instruções ARM64 (−37,0%)**, acessos `[x19/x20]` ao regfile **308 → 88 (−71,4%)**, `ldrb` de flags **26 → 0**.
     - Benchmark Strip (Save 24, `-O1`, `1280×800`, 120 FPS, FG off): **92,29 → 96,51 Guest FPS (+4,6%)** e **10,56 → 9,93 ms CPU média (−6,0% / −0,63 ms/frame)** contra o `base_1` limpo (descartando `base_2` ruidoso; média bruta A/B/B/A: +11,0% FPS / −11,5% CPU).

---

## 2. Estado atual dos repositórios e releases

### `/Users/pedro/git/MacBeth` (`main == origin/main` @ `ba62249`, árvore limpa)
Commits publicados nesta continuação (mais recente primeiro):

| SHA | Descrição |
| --- | --- |
| `ba62249` | `translate: specialize per-call-site register/flag/x87 liveness` |
| `aa1ddb9` | `perf(recomp): fast-path rt_call high ranges and skip disabled sync TLS` |
| `578ac29` | `fix(installer): harden mtld3d and ReShade download fallback` |
| `b21a7b4` | `chore(release): bump mtld3d build and installer to mtld3d-v0.19.0-p5` |
| `c4c1453` | `docs: record performance, visible pacing matrix, and mtld3d suite handoff` |
| `de2d647` | `perf(fme,build): add FME plugin index cache and opt-in --hot-tus O2 promotion` |
| `56af785` | `perf(pacing): move CPU cap and Apple FG wait before drawable acquisition` |
| `b7d8aad` | `perf(scenefx): fuse AO/contact-shadow blur, add pipeline prewarm and adaptive quality` |
| `2d80d49` | `feat(bench): add opt-in frame timing trace, policy headers, and benchmark harnesses` |
| `8637955` | Merge dos PRs `#23–#26` (fixes de isolamento de testes/temp home/ReShade dylib) |

### `/Users/pedro/git/mtld3d` (`feat/macbeth-v0.19.0 == fork/feat/macbeth-v0.19.0` @ `16965138`)
| SHA | Descrição |
| --- | --- |
| `16965138` | `chore(suite): fix macOS tar/isolation tests and resolve clippy and rustdoc warnings` |
| `bc2f4759` | `feat(native): add present wait hook and split scene color requirements` |
| `5fc5f219` | `fix(depth): map scaled depth transfers and RESZ resolves by logical extent` |

- Diretório não rastreado `mtld3d/.agents/` permanece intocado (regras locais do usuário).
- Release publicada: **`mtld3d-v0.19.0-p5`** (commit `1696513800558645ac743afe8a650f839154b074`), já baixada localmente em `~/Library/Caches/MacBeth/mtld3d/mtld3d-v0.19.0-p5/libmtld3d-macos-arm64.dylib`.

### Espaço em disco e caches locais
- `/` possui **~13 GiB livres** (recuperado de 655 MiB após limpeza de `/tmp/macbeth-visible.aU926Qaq` e todos os diretórios `/tmp/macbeth-*`).
- **Atenção importante de cache**: o cache do usuário em `~/Library/Caches/MacBeth/translate-19406942e487/generated/` e `objects-fnv-19406942e487/` ainda guarda a tradução **anterior** à especialização de liveness (`ba62249`), porque todo o re-emit e benchmark foi feito em staging isolado (`/tmp/macbeth-emit-ab`, depois removido). Ao rodar `quick-install.sh`, o `EMIT_STAMP` (que faz hash de `emit.py` e `flaglive.py`) invalidará automaticamente e re-emitirá as TUs com a nova liveness.

---

## 3. Diagnóstico técnico consolidado (CPU na New Vegas Strip)

Artefatos persistentes sob `/Users/pedro/.codex/visualizations/2026/12/16/01a27fbd-5665-75e2-a09b-f03945e1fa06/`:
- Matriz visível 16/16: `pacing/matrix-2026-12-16/summary.md` e `validation-shots/`
- Perfil de CPU (11.087 amostras): `cpu-profile/cpu-profile-strip.md`, `cpu-profile-strip.json`, `strip-sample.txt`, `analyze_profile.py`
- O1 vs O2-top50 vs O3-top50: `opt-ab/report.md`, `report.json`, `top50-tus.json`
- Quick wins de runtime: `rt-quickwins/report.md`, `report.json`
- Especialização de liveness: `emit-liveness/report.md`, `report.json`, `codegen-audit.md`, `codegen-audit.json`, `emit.log`, `codegen/`

### Breakdown arquitetural da thread principal de gameplay (baseline pré-liveness, 10,58 ms/frame)

| Camada | Amostras ativas | % ativo | ms/frame eq. | Diagnóstico |
| --- | ---: | ---: | ---: | --- |
| Código recompilado guest / Gamebryo (`g_*`) | 9.938 | **90,43%** | **9,563** | Gargalo dominante absoluto |
| Runtime do recompilador (`rt_call`, dispatch, mem) | 351 | 3,19% | 0,338 | `rt_call` = 2,43% (267 amostras), dominado por cache misses L2 na tabela direta de ~50 MiB |
| macOS / Metal / pthread / sync | 298 | 2,71% | 0,287 | Inclui `_tlv_get_addr` (115 amostras totais: 56 eliminadas em `host_sync_boundary`, restante em `import_cpu`, `host_last_error`, `ApiLock::enter`) |
| `libmtld3d` síncrono na thread guest | 277 | 2,52% | 0,267 | Custo baixo; não é gargalo |
| Host shims (D3D9 / Win32 / FME / dinput) | 126 | 1,15% | 0,121 | `fme_macbeth_is_hostfn` reduzido de 37 → 5 amostras |
| Unicorn fallback | 0 | 0,00% | 0,000 | Zero fallbacks na Strip |

### O que a especialização de liveness (`ba62249`) mudou nas funções mais quentes

| Símbolo (rank CPU) | TU | Instruções ARM64 (base → new) | Acessos `[x19/x20]` ao regfile | Padrão dominante remanescente |
| --- | --- | ---: | ---: | --- |
| `g_43f8d0` (#1, 3,35%) | `tu_00087.c` | 1.622 → 1.602 (−1,2%) | 343 → 190 (−44,6%) | **55 `LDM` / 1 `STM`** (quase leaf; gargalo é memória TSO `LDAPR`, não chamadas) |
| `g_62c250` (#2, 2,95%) | `tu_000c5.c` | 508 → 349 (**−31,3%**) | 225 → 104 (**−53,8%**) | 5 chamadas diretas; grande ganho de liveness + x87 |
| `g_44e550` (#3, 2,87%) | `tu_00089.c` | 702 → 442 (**−37,0%**) | 308 → 88 (**−71,4%**) | 17 call sites; `ldrb` de flags caiu **26 → 0**, `strb` **74 → 9** |
| `g_a7f3f0` (#4, 2,45%) | `tu_0014f.c` | 1.344 → 1.322 (−1,6%) | 306 → 295 (−3,6%) | Corpo de computação/memória pesada + x87/float |
| `rt_call` (#5, 2,43%) | `rt_dispatch.c` | 97 → 97 | 4 → 4 | Tabela direta de 50 MiB (`uint32_t[13.1M]`) pressionando L2 + frame 48 B |
| `g_44b8d0` (#6, 1,81%) | `tu_00089.c` | 539 → 383 (**−28,9%**) | 213 → 142 (**−33,3%**) | 14 call sites; ótimo ganho |
| `g_c39270` (#8, 1,52%) | `tu_00187.c` | 1.781 → 1.014 (**−43,1%**) | 930 → 322 (**−65,4%**) | Enorme eliminação de spills/reloads |
| `g_96b050` (#15, 1,10%) | `tu_0012d.c` | 2.310 → 1.377 (**−40,4%**) | 1.278 → 579 (**−54,7%**) | Enorme eliminação de spills/reloads |
| `g_a5dd70` (#20 self / **#1 inclusive**) | `tu_0014b.c` | 893 → 826 (−7,5%) | 314 → 252 (−19,7%) | Travessia recursiva de cena com 3 `CALLIND` (`rt_call`) + x87 |

### Ressalvas em aberto da validação de `ba62249`
1. **Paridade visual em pixel ainda não confirmada por screenshot**: no último run, a permissão de Computer Use para captura de tela foi negada. Os 4 runs de `emit-liveness` confirmam carregamento do Save 24, 768–774 frames reais apresentados com tempos normais de Scene GPU (`5,31 ms`) e Present GPU (`4,15 ms`), zero erros e zero fallbacks Unicorn, mas **recomenda-se uma validação visual rápida (screenshot ou inspeção direta)** antes de combinar com outras otimizações de recompilador.
2. **Ruído em `base_2`**: no quarteto A/B/B/A de `emit-liveness`, `base_1` marcou 92,29 FPS (10,56 ms CPU), `new_1`/`new_2` marcaram 96,27 / 96,75 FPS (9,94 / 9,92 ms CPU — variância de 0,02 ms), enquanto `base_2` sofreu um *stall* pontual (81,60 FPS, 53 frames não exibidos) mesmo com térmico nominal. Sempre usar `base_1` (e os baselines anteriores de `opt-ab`: 91,34 FPS / 10,52 ms) como referência conservadora (+4,6% FPS / −6,0% CPU) em vez da média bruta inflada (+11,0%).
3. **`kNVSE.log` (40 B) no GameData original**: um piloto inicial antes do clone APFS gerou/atualizou `kNVSE.log` em `~/Applications/Fallout New Vegas.app/Contents/Resources/GameData/`. Os saves originais (`Save 24 ... .{fos,fme}`) não foram tocados.

---

## 4. Lições aprendidas e recomendações operacionais (Copilot CLI, macOS, M1 8 GB)

Estas armadilhas foram encontradas na prática e custaram tempo real; seguir estas regras evita retrabalho:

### A. Como operar o executor local `copilot` (`/opt/homebrew/bin/copilot`)
1. **Flags obrigatórias de permissão** (a forma `--allow-tool='read,write,shell'` da regra `.agents/rules/pi-deepseek-executor.md` falha na CLI atual):
   ```bash
   PATH="/opt/local/libexec/gnubin:/opt/local/bin:/opt/homebrew/bin:$PATH" /opt/homebrew/bin/copilot \
     --allow-tool read --allow-tool write --allow-tool shell \
     --allow-all-paths --add-dir /Users/pedro/git/mtld3d --add-dir /tmp --add-dir /Users/pedro/.codex \
     --deny-tool='shell(git push)' \
     --no-ask-user -s -p "<spec>"
   ```
2. **Prevenir recursão de `copilot` chamando `copilot`!**  
   Como `.agents/rules/pi-deepseek-executor.md` vive dentro do repo, o `copilot` leu a regra e invocou um segundo `/opt/homebrew/bin/copilot` filho (desperdiçando tempo e tokens). **Sempre abrir o prompt com:**  
   `IMPORTANT: Execute ALL commands directly yourself using your shell/read/write tools. Do NOT invoke /opt/homebrew/bin/copilot recursively!`
3. **Auditoria obrigatória linha-a-linha em código crítico de compilador/soundness**:  
   Mesmo quando o `copilot` escreve código que passa nos testes gerados por ele mesmo, a revisão manual do arquiteto encontrou **6 bugs reais** em `flaglive.py` e `emit.py` antes do re-emit de FNV:
   - `hook_block` havia ganhado `LOAD_REGS;` no tail quando o hook usava `c->reg`, o que sobrescrevia edições anteriores de `R_EAX` no mesmo hook (teria quebrado hooks reais do FME!).
   - `FXAM`/`FPREM`/`INT 0x29`/`CPUID` percorriam `insn["ops"]` antes do override especial (marcando `__security_check_cookie` como opaca e coletando `must_def` fantasma).
   - Comparação `opc != last` em vez de `op_idx != len(ops) - 1` para detectar `CALL` não final.
   - `exit_save[k]` omitido no `need_local` de `CALL` com fallthrough externo.
   - `ST_BITS[ST_OFFS[o]]` (`KeyError` se `--x87-abi` fosse ativado).
   - `int.bit_count()` incompatível com `/usr/bin/python3` (Python 3.9 do macOS), porque o `copilot` testou apenas no Python 3.14 do MacPorts/Homebrew.
   - **Regra de ouro**: sempre rodar testes de Python sob `/usr/bin/python3` explícito além do `python3` do PATH, e sempre auditar o diff completo de arquivos críticos (`emit.py`, `flaglive.py`, `rt.h`, `rt_dispatch.c`).

### B. Higiene de ambiente macOS / MacPorts / Disco / Save 24
1. **Ordem de `PATH` para `cargo`, `cp -c` e `stat -f`**:  
   `/opt/local/libexec/gnubin` sombreia `cp` (quebra APFS clone `cp -c`) e `stat` (quebra BSD `stat -f`), e o `cargo` do MacPorts quebra `cargo +toolchain` no `mtld3d`. Sempre usar `/bin/cp -cR` explicitamente e colocar `$HOME/.cargo/bin:/bin:/usr/bin` na frente quando rodar builds do `mtld3d`.
2. **Isolamento total de GameData (não apenas UserDir)**:  
   Plugins NVSE (`kNVSE.log` etc.) escrevem na raiz de `GameData`! Em qualquer benchmark ou teste de execução, fazer clone APFS (`/bin/cp -cR`, custo quase zero em disco!) tanto do `UserDir` quanto do `GameData` em `/tmp/macbeth-*`.
3. **Seleção do Save 24 via `FME_AUTORUN='@latest'`**:  
   Copiar `Save 24   Courier  New Vegas Strip  00 17 20.{fos,fme}` para `$STAGED_USER/My Games/FalloutNV/Saves/` (não `UserDocuments/...`) e dar `touch` no `.fos` clonado para que seu `mtime` seja mais recente que `autosave.fos`.
4. **Orçamento de disco e RAM no M1 8 GB (~13 GiB livres em `/`)**:
   - Ghidra headless (`/opt/local/share/java/ghidra-12.2/support/analyzeHeadless`) com `ApplyMetadataAndDump.java` + `symbols/fnv-steam` roda com `GHIDRA_HEADLESS_MAXMEM=4G` em ~4 min e gera `all.jsonl` (~1,18 GB). **Apagar `all.jsonl` e `ghidra-project` imediatamente após o `emit.py`** antes de compilar C.
   - Compilação `-O1` de 380 TUs: `--jobs 4` seguro (~666 MB peak RSS, ~6 min).
   - Compilação `-O2`/`-O3` de TUs grandes: **máximo `--jobs 2`** para manter 0 swaps nos 8 GB de RAM.
   - Sempre remover `/tmp/macbeth-*` ao fim de cada experimento.
5. **Confiabilidade estatística de benchmarks na Strip**:
   - A variação inter-runs no M1 visível pode gerar outliers isolados (~10% de queda como em `base_2` e `O2-r2`) mesmo com `pmset -g therm` nominal.
   - Para mudanças menores que ~4%, usar **3 pares A/B/B/A/A/B (6 runs)** com descarte documentado de outliers onde `unshown > 20` ou `display_fps` diverge fortemente de `guest_fps`, e reportar mediana + todos os runs individuais.

---

## 5. Plano priorizado para os próximos passos

Partindo do estado atual (`96,5 FPS` / `9,93 ms` CPU em `-O1` na Strip, com 22,55 MB a menos de `__text`), estes são os alvos de maior retorno ordenados por **ROI (ganho esperado × risco × esforço)**:

### Passo 0 — Verificação visual + atualização do cache local (rápido, 10 min)
- Rodar 1 execução visível rápida do build com `ba62249` no Save 24 e confirmar visualmente (via screenshot ou observação direta do usuário) ausência de qualquer artefato gráfico/física/x87 na Strip.
- Opcionalmente validar um segundo save (interior/combate pesado com física Havok + x87 intensivo) para garantir *soundness* prática da especialização de liveness em mais código de gameplay.

### Passo 1 — Empilhar `-O2`/`-O3` seletivo nas hot TUs sobre a nova liveness (ROI imediato, baixo risco)
- **Por quê**: `tools/build.py` já possui suporte a `--hot-tus` (`de2d647`), e a lista das top 50 TUs da Strip já existe em `opt-ab/top50-tus.json` (80,08% do tempo de CPU do guest!). Antes da liveness, `-O3-top50` deu `+2,85%` (`−0,28 ms`) em cima de código inflado por `SAVE_REGS`/`LOAD_REGS`. Agora, com **−70% de spills/reloads e −20% de `__text`**, o otimizador do Clang (`-O2` e `-O3`) consegue manter registradores vivos através de chamadas diretas em callee-saved (`x19..x28`), eliminar mais código morto de flags intra-bloco e fazer melhor scheduling/vectorization em loops como `g_43f8d0`, `g_a7f3f0` e `g_a5dd70`!
- **Ação**:
  1. Re-capturar um profile curto (`sample 10s`) no build com `ba62249` para atualizar o ranking das top 50 TUs pós-liveness.
  2. Medir A/B/C (`liveness -O1` vs `liveness + O2-top50` vs `liveness + O3-top50`, `--jobs 2`) na Strip (3 pares cada se margem for pequena).
  3. Se o ganho empilhado ultrapassar `+7% a +8%` total sobre a baseline original (chegando perto de **~100 FPS / ~9,5 ms CPU**), adicionar uma lista curada/default de hot TUs de FNV em `quick-install.sh` / `tools/build.py` (opt-out ou padrão seguro com `--jobs 2` em máquinas de 8 GB RAM).
- **Ganho esperado adicional**: +2,5% a +5% FPS (`−0,25 a −0,50 ms/frame`), com risco de correção praticamente zero.

### Passo 2 — Otimização do recompilador para funções *memory-bound* / `g_43f8d0` (#1, 3,35%) e flags intra-função (médio esforço, alto potencial)
Agora que a especialização de call-sites eliminou ~70% do tráfego de regfile em funções call-heavy (`g_44e550`, `g_62c250`, `g_c39270`, `g_96b050`), o novo gargalo #1 ficou ainda mais concentrado em **funções de laço / memória** (`g_43f8d0` com 55 `LDM`, `g_a7f3f0`, `g_a7fdd0`, `g_b9bbb0`):
1. **Eliminação de computação de flags mortas intra-bloco (`dead flag ops` em `emit.py`)**:
   - Mesmo sem spill em `CALL`, cada `ADD`/`SUB`/`AND`/`INC`/`TEST` x86 emite até **5 atribuições de flags** (`fCF=...; fPF=POPC(...)&1; fZF=...; fSF=...; fOF=SCARRYV(...);`)! `fPF` (`__builtin_popcountll`) e `fOF` (`SCARRYV`/`SBORROWV`) raramente são lidos, e sob `-O1` o Clang NÃO elimina muitos desses cálculos (especialmente através de `goto`/labels ou antes de exits!).
   - Como `flaglive.py` **já computa `need_local` exato em cada instrução**, qualquer escrita em `fCF/fPF/fAF/fZF/fSF/fDF/fOF` cuja bit NÃO esteja em `need_local_after[k]` (e não seja lida dentro da própria instrução) pode simplesmente ser **suprimida durante a emissão**!
   - **Atenção**: respeitar `intra_branch`, `hooks` e `op` com efeito colateral — só suprimir o `self.wr(out, ...)` quando `out` é flag morta e a expressão RHS é pura (sem `LOAD`/`STORE`/`DIV`/`CALL`).
   - **Ganho esperado**: redução massiva de instruções ALU + `cnt` (popcount) + tamanho de `__text` (estimado **+4% a +8% FPS** em `-O1` e build ainda mais rápido!).
2. **Alargamento seguro de acessos de pilha (`ESP`/`EBP` + `stack_u`) e investigação de `LDAPR` (TSO)**:
   - Hoje `is_stack_addr` em `emit.py` já pula `LDAPR`/`STLR` para `ESP` e `EBP` (quando `frame_ebp`), mas `g_43f8d0` tem 55 `LDM` — inspecionar quantos são leituras de memória global/objeto vs acessos de pilha com frame pointer não reconhecido (`SUB ESP` sem `PUSH EBP; MOV EBP, ESP`, ou ponteiros derivados com escala/offset).
   - Medir em experimento isolado (somente diagnóstico, nunca habilitar sem prova de segurança!) o custo real de `RT_TSO_RELAXED_LOADS` (`rt.h:309`) na Strip para quantificar exatamente quantos ms/frame de `g_43f8d0` vêm de `LDAPR` vs cálculo/cache miss.

### Passo 3 — Otimização de `rt_call` (~2,4–2,6% do CPU, ~0,26 ms/frame) e inline cache de chamadas virtuais (`CALLIND`)
- `rt_call` hoje faz lookup numa tabela direta de **50 MiB** (`uint32_t` por byte do `.text` de 13 MB), o que explode a cache L2 do M1 (12 MB compartilhados!) em travessias de cena virtuais como `g_a5dd70` (3 `CALLIND` por nó da cena!).
- **Duas frentes complementares**:
  1. **Compactar a tabela de dispatch** (ou 2 níveis: tabela de páginas de 4 KB → bloco compacto apenas para páginas com funções, ou índice por alinhamento/hash compacto L1/L2-friendly) + eliminar o frame de 48 B no caminho rápido (`rt_call` leaf tail-call puro `br x1` antes de qualquer push de callee-saved, isolando o slow path `rt_call_slow` em `noinline cold`!).
  2. **Polymorphic/Monomorphic Inline Cache (1-slot PIC) em `CALLIND` para hot TUs**: guardar `static uint32_t _ic_a; static GuestFn _ic_f;` no call-site de `CALLIND` — em Gamebryo/NiNode (`g_a5dd70`), chamadas virtuais de vtable batem no mesmo alvo >85% das vezes, evitando o lookup na tabela de 50 MiB e o overhead de `rt_call` inteiro!
- **Ganho esperado**: cortar ~50–70% de `rt_call` (**~0,15 a 0,20 ms/frame**, +1,5% a +2% FPS).

### Passo 4 — Limpeza de TLS remanescente (`_tlv_get_addr`, ~0,06 ms/frame) e `ApiLock` no `mtld3d`
- Menor prioridade que os Passos 1–3, mas bem mapeado no `opt-ab/report.md`:
  - `import_cpu` (`host.c`) e `host_last_error` (`shims_kernel32.c`): substituir por ponteiro em `CPU *c` (ou campo em `CPU`) onde a assinatura já recebe `CPU *c`, evitando chamadas `_tlv_get_addr` em `libdyld`.
  - `mtld3d`: `ApiLock::enter` chama `std::thread::current().id()` (TLS do Rust std) em toda chamada D3D9; `pthread_self()` ou fast-path de thread única pode reduzir a parcela de `libmtld3d` síncrono.

---

## 6. Critérios de aceitação para continuar

1. **Nunca alterar** `~/Applications/Fallout New Vegas.app` nem `~/Library/Application Support/FalloutNV` — clonar **ambos** `GameData` e `UserDir` via `/bin/cp -cR` para `/tmp/macbeth-*`.
2. Sempre validar com `tests/emit_liveness_test.py`, `tests/emit_perf_test.py`, `tests/emit_hooks_test.py` e `tests/emit_msvc_traps_test.py` sob `/usr/bin/python3` antes de qualquer re-emit completo.
3. Para mudanças no recompilador (`emit.py`/`flaglive.py`), exigir: (a) paridade `93.504 emitidas / 5 puladas / 151 hooks`, (b) auditoria `llvm-objdump` nos top símbolos, (c) benchmark A/B intercalado com térmico nominal e (d) confirmação visual sem regressão na Strip.
4. Manter espaço livre em `/` ≥ 8 GiB durante builds e remover `/tmp/macbeth-*` ao concluir.

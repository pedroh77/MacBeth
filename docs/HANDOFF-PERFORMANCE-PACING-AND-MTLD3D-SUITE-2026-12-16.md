# Handoff de performance, frame pacing e suíte mtld3d

Data da sessão: 16 de dezembro de 2026  
Máquina: Apple Silicon M1, macOS 27.3  
Repositórios: `MacBeth` e `mtld3d`

## Estado executivo

A sessão avançou em duas frentes:

1. Foram implementadas mudanças de performance e instrumentação no port MacBeth, incluindo caminhos rápidos de pós-processamento, efeitos de cena, Frame Generation e bridge de apresentação com mtld3d. Os benchmarks sintéticos e alguns testes de gameplay já estão registrados.
2. Foram iniciadas melhorias na suíte geral de mtld3d. Há correções úteis e gates passando, porém o alvo completo `make check` ainda falha. Uma regressão/expectativa de teste em `render_scale` também está sem resolução.

**Não foi feito commit nem push.** Ambos os repositórios continuam com alterações locais. A matriz solicitada de benchmarks em janela visível (60/120 FPS, Frame Generation desligado/ligado) não foi concluída. Não considerar o estado pronto para commit ou push até resolver os gates abaixo e registrar essa matriz.

## Repositório MacBeth

Checkout em `/Users/pedro/git/MacBeth`, HEAD `b68c121`. A árvore está suja com alterações de implementação, testes, benchmark e um patch de integração mtld3d. O resumo de arquivos pode ser visto com `git status --short`.

### Alterações principais

- Caminhos rápidos e reduções de trabalho em pós-processamento e efeitos de cena, com política de qualidade adaptativa.
- Ajustes na integração MetalFX/Apple Frame Generation e no caminho de apresentação.
- Política de frame pacing e instrumentação de CPU/GPU, uploads, espera de drawable e intervalos de Present.
- Bridge de hooks de cena/apresentação e adaptações na camada host/shims.
- Ferramentas de benchmark para trace, comparação A/B de cenas e execução com janela visível.
- Testes de política e fast paths.
- Novo patch `patches/mtld3d/macbeth-0.19/0005-present-and-scene-hooks.patch`, preparado para a base mtld3d `b89585dd15caf95b326605ca0cc3c1f37b9f63d0`.

Arquivos representativos incluem `macos/FNVPostProcess.m`, `macos/FNVSceneFX.m`, `macos/FNVAppleFG.m`, `macos/FNVFramePolicy.h`, `tools/bench/frame_trace.py`, `tools/bench/scene_ab.py` e `tools/bench/visible_pacing.py`.

### Diagnóstico de frame pacing

A investigação separou o custo de CPU/GPU do ritmo de apresentação. O P95 pior observado parece estar principalmente ligado à cadência do compositor/apresentação e às esperas por drawable/backpressure, e não a uma piora uniforme no tempo de CPU por frame. As métricas novas distinguem intervalos de Present, CPU da thread principal, tempo dentro de Present, espera por drawable, espera de in-flight e timestamps de GPU. Um timestamp de GPU ausente é representado como desconhecido, não como custo zero.

Os benchmarks anteriores incluem amostras de backend e cenas, mas há uma limitação na comparação headless: foi solicitada saída 1920×1200, enquanto o drawable efetivo medido foi 1688×1056. Não atribuir resultados dessa rodada a uma resolução efetiva de 1920×1200. O relatório e artefatos existentes estão em:

- [resultados.md](/Users/pedro/.codex/visualizations/2026/12/16/01a27fbd-5665-75e2-a09b-f03945e1fa06/implementation/resultados.md)
- [diretório de implementação e dados brutos](/Users/pedro/.codex/visualizations/2026/12/16/01a27fbd-5665-75e2-a09b-f03945e1fa06/implementation)
- [investigação de métricas e interpretação](/Users/pedro/git/MacBeth/docs/PERFORMANCE-INVESTIGATION.md)

### Benchmarks visíveis ainda pendentes

Foi preparada uma cópia isolada do app e dos dados do jogo em `/tmp/macbeth-visible.aU926Qaq`. A cópia temporária altera ativação/foco da janela para deixá-la visível sem capturar teclado/mouse. Essa mudança é apenas na cópia temporária, não no repositório. Os scripts e logs da investigação de janela estão em [pacing](/Users/pedro/.codex/visualizations/2026/12/16/01a27fbd-5665-75e2-a09b-f03945e1fa06/pacing).

Foram tentadas duas execuções exploratórias, ambas com Frame Generation em modo 5/MetalFX, uma mirando 60 FPS e outra 120 FPS. A primeira não carregou o save automático porque ele estava sob `UserDocuments/My Games/FalloutNV/Saves`, caminho que o shim FME não encontra ao resolver `@latest`. O caminho que a execução espera é `$FNV_USER_DIR/My Games/FalloutNV/Saves`. A segunda tentativa ocorreu após criar esse caminho, mas é necessário conferir o log e validar visualmente que a cena do save foi carregada antes de usar qualquer amostra. Os artefatos temporários incluem `run.sh`, `window.py` e logs em `pacing`, além do diretório temporário descrito no arquivo `tmpdir`.

A tela interna do M1 informa 60 Hz, e AppKit também reportou `maximumFramesPerSecond=60`. Portanto, uma execução configurada para 120 FPS nessa tela não valida 120 apresentações físicas por segundo. Ainda assim, pode ajudar a observar submissões, descartes e backpressure. Se disponível, usar monitor externo com taxa maior para validar 120 Hz; caso contrário, declarar explicitamente essa limitação.

Matriz a completar com a mesma cena/save, build, resolução, duração e condições térmicas:

| Limite configurado | Frame Generation | Estado |
| --- | --- | --- |
| 60 FPS | desligado | pendente |
| 60 FPS | ligado | exploratório; validar cena e repetir |
| 120 FPS | desligado | pendente |
| 120 FPS | ligado | exploratório; validar cena e repetir |

Para cada amostra, registrar build e backend, FPS configurado, FPS apresentado se mensurável, P50/P95/P99 e máximo do intervalo de apresentação, CPU/GPU, espera por drawable/in-flight, estado térmico e quaisquer quadros descartados. Aquecer o jogo antes da janela medida. Repetir as mesmas quatro condições na baseline e na versão alterada se o objetivo for comparação antes/depois. Captura de screenshot síncrona deve ficar fora da janela medida.

## Repositório mtld3d

Checkout em `/Users/pedro/git/mtld3d`, HEAD `b89585dd`. A árvore está suja. Existe um diretório não rastreado `.agents/` que já estava no workspace e deve ser tratado como conteúdo do usuário, não apagar nem incluir automaticamente.

### Melhorias da suíte já feitas

- Ajuste de isolamento na chamada de registro do Wine para tolerar truncamento de segundos no relógio usado pelo teste.
- O teste de lock segura o processo filho com pipe de stdin e recolhe o processo ao final, evitando deixar um `sleep` órfão.
- Arquivos tar do stage passam `COPYFILE_DISABLE=1` para evitar metadados AppleDouble nos pacotes do macOS.
- Correções pontuais de lint/documentação e Clippy em código comum, Metal e D3D9.
- `make test-e2e-discovery` passou: 4 testes.
- `make audit` passou: 725 arquivos.
- `make clippy-native-d3d` passou na última execução registrada.
- Suíte unitária passou em 2.685 testes de windows/core e 1.096 testes Unix, com 2 ignorados na suíte Unix.

O executável local de nextest está em `/Users/pedro/.codex/visualizations/2026/12/16/01a27fbd-5665-75e2-a09b-f03945e1fa06/pacing/tools/bin/cargo-nextest`. Para reutilizá-lo, acrescente esse diretório ao `PATH`. Os logs da sessão estão no diretório pacing acima, incluindo `unit.log`, `audit.log`, `host5.log`, `discover2.log`, `check-final.log` e `e2e.log`.

### Gates que ainda falham ou precisam ser confirmados

1. **`make check` falha em `test-isolation`.** A mudança do tar prefixou os comandos com `COPYFILE_DISABLE=1`, mas o teste em `scripts/test-isolation.py:565` extrai os nomes dos comandos com uma expressão que só reconhece `tar -cf` no início. A saída do dry-run mostra os três comandos corretos precedidos pela variável de ambiente, mas o teste captura uma lista vazia. Atualizar a expectativa/parser para aceitar o prefixo de ambiente, mantendo a verificação de que os três archives são completos e disjuntos, e repetir o alvo.
2. **`make test-e2e-native-d3d` tem um caso falhando.** A suíte reportou 1.301 pass, 1 fail e 15 ignored; o caso é `e2e::render_scale::a_scaled_target_over_an_unscaled_depth_surface_keeps_its_depth_on_the_scaled_grid`. A expectativa do teste foi alterada durante a investigação, mas continuou falhando. Não tratar a mudança atual em `windows/tests/tests/e2e/render_scale.rs` como correção validada. Reexaminar geometria, viewport, mapeamento entre render target escalado e depth surface, reproduzir com backend correto e corrigir a implementação ou expectativa com evidência.
3. **Revisar diffs de autofix do Clippy.** A árvore tem mudanças grandes em `unix/unix/src/metal/command/tests.rs` (522 linhas alteradas) e `unix/unix/src/metal/temporal.rs` (289 linhas alteradas), além de mudanças de API/refs em encoder/ops. Elas vieram de autofix usado durante o lint e precisam ser revisadas para remover ruído ou confirmar intenção. Preservar os fixes manuais úteis e evitar reverter alterações válidas sem examinar o diff.
4. Após esses pontos, executar `make check` completo e confirmar explicitamente os alvos de unit, e2e, discovery, audit e Clippy. Guardar logs finais com código de saída.

As saídas do `make check` no momento incluem fmt/Clippy e audit limpos antes da falha de isolamento. O alvo global não está verde. A falha e2e foi rodada separadamente; confirmar de novo após resolver render_scale.

## Plano recomendado para retomar

1. Verificar `git status` e revisar os diffs dos dois repositórios sem descartar alterações. Não tocar em `.agents/`.
2. Em mtld3d, corrigir o parser do teste de isolamento para reconhecer `COPYFILE_DISABLE=1 tar`, validar os três archives e rodar primeiro o teste isolado, depois `make check`.
3. Isolar o e2e de `render_scale`. Conferir configuração do viewport, target real, escala do depth plane, coordenadas dos draws e pixels esperados. Reverter somente a alteração de expectativa se ficar demonstrado que ela mascara o comportamento correto. Rodar o caso isolado, depois todos os e2e.
4. Revisar e reduzir alterações de autofix desproporcionais no código/testes Metal. Rodar formatter e Clippy nas configurações do projeto.
5. Retomar benchmarks do jogo com janela visível. Corrigir o layout do save em uma cópia isolada, verificar que o save de teste foi carregado e validar a imagem/cena antes de coletar. Fazer baseline/versão nova nas quatro condições da tabela, mantendo configuração e período equivalentes.
6. Documentar resultados agregados e limitações de 60 Hz para 120 FPS, confirmar ausência de regressão visual e só então considerar commit/push conforme instrução do usuário.

## Segurança dos dados e estado de publicação

As execuções de jogo foram preparadas em cópias temporárias do app, saves e dados. Não há indicação de alteração dos originais do jogo ou dos saves do usuário. Manter essa separação durante novas execuções.

Até o fim desta sessão, não houve commit nem push em nenhum dos dois repositórios. Os repositórios têm alterações locais e há gates pendentes; não há base para afirmar que o estado está pronto para publicar.

## Adendo — continuação da sessão (16/12/2026, interrompida por reinício do servidor)

Esta continuação avançou os gates do `mtld3d`, mas não concluiu a matriz visível de benchmarks. Nenhum commit ou push foi feito; `MacBeth` permanece em `b68c121` e `mtld3d` em `b89585dd`. O diretório não rastreado `mtld3d/.agents/` não foi tocado.

### Correção do `render_scale` e transferências de profundidade

- A falha de `render_scale::a_scaled_target_over_an_unscaled_depth_surface_keeps_its_depth_on_the_scaled_grid` foi atribuída à implementação, não à expectativa: as transferências entre depth planes/twins redimensionavam a textura inteira pelas dimensões físicas, ignorando os retângulos lógicos D3D9.
- Foi implementado mapeamento por coordenadas lógicas em toda a cadeia:
  - `DepthTransfer` (`windows/core/src/encoder_data.rs`), `DepthTransferRecord` (`windows/core/src/encoder_records.rs`, `record_controls.rs`) e call sites em D3D9 (`device.rs`, `device/temporal.rs`, `depth_plane.rs`, `device/depth_plane.rs`) e no encoder Unix (`encoder.rs`, `encoder/depth.rs`, `encoder/ops.rs`) agora carregam `source_logical_size` e `destination_logical_size`.
  - O encoder Unix empacota as extensões lógicas em `BlitCommand.dst_offset` e `byte_size` (largura no shift 32, altura no low 32; zero usa a extensão física do nível), documentado em `unix/shared/src/commands.rs`.
  - O kernel MSL em `unix/unix/src/metal/depth_transfer.rs` passou a receber 12 palavras e projeta o centro lógico de cada texel de destino para o texel de origem correspondente; texels de destino fora da extensão lógica da origem são ignorados. Quando o destino é maior que a origem lógica, o destino é extraído antes da transferência e o blit final preserva o que está fora do retângulo transferido.
  - A classificação Rule I em `windows/core/src/passes.rs` ganhou `depth_transfer_overwrites_whole_level`, que só considera overwrite total quando a extensão lógica do destino cabe na da origem; clears parciais continuam preservados.
  - Diagnósticos (`metal/command/diagnostics.rs` e testes) e fixtures foram atualizados para `sizes: [u32; 12]`.
- O teste e2e foi renomeado para `a_scaled_target_writes_back_depth_in_the_unscaled_surfaces_logical_coordinates` e valida o retângulo lógico 320×480 (profundidade near em x<320/y<480 e clear depth fora dele), em vez de apenas ajustar a expectativa antiga. Resultados: caso isolado `render_scale::a_scaled_target` 3/3 e filtro `render_scale` completo 48/48 (logs `render_scale_run2.log` e `render_scale_full.log` no diretório temporário abaixo).

### Testes adicionados/ajustados

- `windows/core/src/depth_plane/tests.rs`: extensões lógicas afirmadas nos transfers de span e novo teste `a_twin_keeps_its_own_logical_extent_apart_from_the_surface`; testes direcionados de `depth_plane::tests` passaram.
- `windows/core/src/encoder_packet/record_controls/tests.rs`: teste de `DepthTransferRecord` com extensões lógicas distintas (640×480 e 480×360); passou.
- `windows/core/src/passes/tests.rs`: novo teste `rule_i_keeps_a_clear_outside_a_depth_transfers_logical_extent`; os 12 testes filtrados `rule_i_` passaram.
- `unix/unix/src/metal/depth_transfer/tests.rs`: teste de decodificação/fallback de `unpack_logical_extent`; passou (literais hexadecimais e formato do doc comment ajustados para Clippy/audit).
- `windows/tests/tests/e2e/render_scale.rs`: expectativa e nome do teste atualizados conforme acima.

### Revisão dos diffs de Clippy/autofix

- `unix/unix/src/metal/command/tests.rs`: o diff de ~522 linhas foi revisado; é composto por formatação do rustfmt, divisão de blocos `unsafe` exigida pelos lints do workspace (`multiple_unsafe_ops_per_block`, `undocumented_unsafe_blocks`), conversões `usize::try_from` para ponteiros, e uso do helper `texture_2d` mantendo os `Retained` vivos no escopo no lugar de `into_raw` + `release_retain` manual. Não foram encontradas mudanças semânticas indevidas.
- `unix/unix/src/metal/temporal.rs`: revisado o wrapper `Cached<T>(*mut T)`, com `Drop` liberando o retain e `unsafe impl Send` apenas para `MTLTexture`, `MTLFXTemporalScaler` e `MTLFXSpatialScaler`, substituindo o `unsafe impl Send` amplo de `CachedTemporalState` para satisfazer `non_send_fields_in_send_ty`; demais mudanças são divisão de `unsafe`, `unwrap_or_else` e nomes/formatação.
- Outros ajustes de lint mantidos: `SceneCapture`/`const fn` em `passes.rs`, `mul_add` em `temporal.rs`, `const fn`/`must_use` em `depth_plane.rs`, correções de docs e `usize::try_from` em testes Metal. `make fmt` foi executado e o `fmt-check` passou nas execuções seguintes.

### Avisos de rustdoc corrigidos

A execução que chegou ao alvo `doc` revelou warnings de rustdoc (anteriores ou de integração, não causados pela transferência lógica):

- `windows/core/src/encoder_data.rs`: link `mtld3d_core::temporal::scene_hook_enabled` trocado por `crate::temporal::scene_hook_enabled`.
- `windows/core/src/temporal.rs`: links para constantes privadas `CAMERA_CUT_DISTANCE`/`CAMERA_CUT_MIN_DOT` trocados por code ticks.
- `unix/unix/src/metal/presenter.rs`: link para `CURRENT_PRESENT_TEMPORAL` (privado) trocado por code ticks.
- `unix/unix/src/metal/submission.rs`: removido alvo explícito redundante do link `[`MetalHandle`]`.

Após isso, `make doc` passou com exit 0 (`make-doc2.log`).

### Estado dos gates e logs

Diretório de logs desta continuação: `/private/var/folders/16/nx1q6yw93wj0qd5rpfvpc1jh0000gn/T/opencode/`. Para rodar os gates foram usados `PATH` com `.../pacing/tools/bin` (nextest), `LLVM_MINGW=/tmp/macbeth-visible.aU926Qaq/llvm` e `ARM64X_LLD=/tmp/macbeth-visible.aU926Qaq/llvm/bin/lld-link`; o `WINE_SDK` padrão do Makefile foi usado.

- `make-check-final.log`: falhou em `clippy-host` por dois `decimal_bitwise_operands` no novo teste de `depth_transfer/tests.rs` (corrigido com literais hex).
- `make-check-final2.log`: passou fmt/clippy/clippy-perf até `audit`, que acusou um doc comment de teste sem linha em branco (corrigido).
- `make-check-final3.log`: passou `fmt-check`, `clippy`, `clippy-perf`, `audit` (725 arquivos), `test-isolation` (96 testes, OK), `test-e2e-discovery` (4 testes, OK) e `test-unit-perf` (2.760 testes windows/core+types passados, 1.099 Unix passados, 2 ignorados); falhou somente em `doc-windows` pelos warnings de rustdoc acima.
- `make doc` após as correções de doc: exit 0.
- `make-check-final4.log`: iniciou a repetição final após as correções, mostrou `clippy`/`clippy-perf`/`audit` (725 arquivos) limpos, entrou em `test-isolation` e foi interrompida pelo reinício do servidor. O log termina truncado com erros `E` nessa suíte e **não há arquivo de exit**; essa execução não deve ser contada como verde.
- Portanto, falta uma execução final ininterrupta de `make check` para confirmar exit 0 de ponta a ponta. `make test-e2e-native-d3d` completo também não foi repetido após a correção de profundidade (apenas o filtro `render_scale` 48/48 passou).

### Benchmarks visíveis

A matriz de benchmarks em janela visível continua pendente: nenhuma nova amostra foi coletada nesta continuação e a cópia isolada `/tmp/macbeth-visible.aU926Qaq` não foi alterada. Permanecem necessários: validar carregamento do save/cena, coletar as quatro condições (60/120 FPS × FG off/on) em baseline e versão alterada, documentar a limitação de tela interna de 60 Hz para 120 FPS, e registrar P50/P95/P99/máximo, CPU/GPU, esperas, estado térmico e descartes. Nenhum dado original do jogo ou save foi modificado.

## Adendo final — conclusão dos gates mtld3d e da matriz visível (16/12/2026)

Todos os gates pendentes do `mtld3d`, os testes do `MacBeth`, a validação visual do save e a matriz completa de benchmarks em janela visível foram concluídos com êxito. **Nenhum commit ou push foi realizado**; `MacBeth` permanece sobre `b68c121` e `mtld3d` sobre `b89585dd` (com `mtld3d/.agents/` intocado). Os dados originais do jogo e saves do usuário não foram alterados.

### Gates finais do `mtld3d` (todos exit 0)

Logs e códigos de saída em `/private/var/folders/16/nx1q6yw93wj0qd5rpfvpc1jh0000gn/T/opencode/`:

- **Bug real exposto e corrigido na suíte e2e completa**: o primeiro disparo de `make test-e2e-native-d3d` revelou que `resolve_depth` (RESZ escalado) em `unix/unix/src/encoder/depth.rs` passava o tamanho físico escalado da origem como extensão lógica. Corrigido na origem para usar a extensão lógica do destino (`source_logical_size: destination_size`), sem alterar asserções ou formato de wire.
- **`make check`** (`make-check-complete.log` / `.exit: 0`): `fmt-check`, `clippy`, `clippy-perf`, `audit` (**725 arquivos**), `test-isolation` (**96/96**), `test-e2e-discovery` (**4/4**), unitários `windows/core` (**2.760 passados**) e `unix` (**1.099 passados, 2 ignorados**), e `doc` todos limpos.
- **`make clippy-native-d3d`** (`clippy-native-d3d-complete.log` / `.exit: 0`).
- **`make test-e2e-native-d3d`** (`make-e2e-complete.log` / `.exit: 0`): **1.302 passados, 0 falhas, 15 ignorados** (1.317 total).
- **`make native-d3d`** (`native-d3d-complete.log` / `.exit: 0`): gerou `/Users/pedro/git/mtld3d/windows/target/native/aarch64-apple-darwin/release/libd3d9.dylib` atualizado.

### Verificação do `MacBeth`

- Todos os testes automatizados passaram com exit `0` contra o `libd3d9.dylib` recém-verificado: `postprocess_fastpath`, `mtld3d_bridge`, `mtld3d_fastpath`, `performance_policy`, `input_tap_buffered`, `vfs_overlay`, `vfs_resolve`, `fme_shim`, `fme_compat_bridge`, `scenefx_gtao` e `scenefx_perf`.
- `mtld3d_bridge` também passou (exit `0`) contra o backend baseline `b89585dd` (`libmtld3d-head.dylib`, sem `_mtld3d_set_present_wait_hook`).
- `patches/mtld3d/macbeth-0.19/0005-present-and-scene-hooks.patch` aplica limpo (`git apply --check`, exit `0`) sobre `mtld3d` `b89585dd`.

### Validação visual e matriz de benchmarks em janela visível (16/16 válidos)

- **Builds isolados** sob `/tmp/macbeth-visible.aU926Qaq`:
  - `baseline` (`base-head/MacBethPerf.app`): export limpo de `MacBeth b68c121` + patch mínimo de trace `[mb-frame]` (caminhos não-FG, fase 0 e fase 1 do FG) + `window.py` + `mtld3d b89585dd` limpo (confirmado via `nm -gU` sem `_mtld3d_set_present_wait_hook`).
  - `modified` (`modified/MacBethPerf.app`): árvore local atual do `MacBeth` + `window.py` + `libd3d9.dylib` recém-verificado do `mtld3d`.
- **Validação visual (fora da janela medida)**: capturas em `/tmp/macbeth-visible.aU926Qaq/shots-base/visible-window.png` e `shots-modified/visible-window.png` confirmam carregamento do *Save 24 (New Vegas Strip — Door to Las Vegas Boulevard Station)* com HUD, GTAO, sombras de contato e bloom consistentes e sem regressão visual.
- **Configuração comum**: `1280×800` em janela visível (`FNV_WINDOWED=1`, sem `FNV_HEADLESS`, sem captura/gravação durante medição), `FNV_NOVSYNC=1`, `FNV_SCENE_GTAO=2`, `FNV_SCENE_CONTACT_SHADOWS=1`, `FNV_SCENE_BLOOM=1`, `FNV_APPLE_FG_ENGINE=metalfx`, `FME_AUTORUN='@latest'`, janela `visible_pacing.py` de 8 s após 3 s de aquecimento (`[scene0+3s, scene0+11s)`), **2 repetições intercaladas A/B/B/A por condição** (16 execuções finais, todas exit `0`, `Save 24` carregado e `thermal: nominal → nominal`).
- **Limitação explícita de hardware (60 Hz)**: o painel utilizado é o **Built-In Retina LCD de 60 Hz** (`maximumFramesPerSecond=60`). Portanto, as execuções configuradas para **120 FPS** não validam 120 apresentações físicas por segundo na tela; avaliam submissões, cadência, descartes e backpressure (para 120 Hz físicos com FG, é necessário monitor externo >60 Hz).

Resultados agregados (2 repetições por build/condição; tempos em ms como `P50/P95/P99/máx`; artefatos completos em [summary.json](/Users/pedro/.codex/visualizations/2026/12/16/01a27fbd-5665-75e2-a09b-f03945e1fa06/pacing/matrix-2026-12-16/summary.json) e [summary.md](/Users/pedro/.codex/visualizations/2026/12/16/01a27fbd-5665-75e2-a09b-f03945e1fa06/pacing/matrix-2026-12-16/summary.md)):

| Condição | Build | Guest / Display / Real FPS | Display ms (P50/P95/P99/máx) | CPU ms (P50/P95/P99/máx) | Scene GPU ms (P50/P95/P99/máx) | Acquire / Wait P50 (ms) | Subm / Unshown | Real / Sint | Late % | Térmico |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| 60 FPS, FG off | baseline | 60.00 / 59.91 / 59.91 | 16.67/26.22/27.54/33.33 | 11.10/11.84/12.37/15.31 | 7.59/10.41/10.68/11.27 | N/A / N/A | 480.0 / 0.5 | 479.5 / 0 | 5.75 | nominal→nominal |
| 60 FPS, FG off | modified | 60.01 / 59.93 / 59.93 | 16.67/23.45/26.65/47.80 | 11.03/11.68/12.26/14.44 | 8.31/10.67/11.63/12.41 | 0.03 / 16.51 | 480.0 / 0.0 | 480.0 / 0 | 1.77 | nominal→nominal |
| 60 FPS, FG on | baseline | 30.00 / 60.00 / 30.00 | 16.67/16.67/16.67/16.67 | 11.97/12.48/14.99/15.50 | 4.85/6.60/8.90/10.61 | N/A / N/A | 480.0 / 0.0 | 240.0 / 240 | 0.00 | nominal→nominal |
| 60 FPS, FG on | modified | 30.00 / 60.00 / 30.00 | 16.67/16.67/16.67/16.67 | 11.92/12.53/14.97/15.77 | 4.76/6.30/8.57/10.47 | 16.67 / 0.00 | 480.0 / 0.0 | 240.0 / 240 | 0.00 | nominal→nominal |
| 120 FPS*, FG off | baseline | 90.57 / 90.11 / 90.11 | 10.95/14.62/16.23/22.08 | 10.65/11.63/12.46/14.21 | 5.30/7.89/8.79/10.86 | N/A / N/A | 725.0 / 3.5 | 721.5 / 0 | 0.00 | nominal→nominal |
| 120 FPS*, FG off | modified | 92.72 / 92.58 / 92.58 | 10.78/14.31/15.88/21.70 | 10.47/11.11/11.53/13.93 | 5.22/7.47/8.30/9.66 | 0.02 / 0.00 | 742.0 / 1.0 | 741.0 / 0 | 0.00 | nominal→nominal |
| 120 FPS*, FG on | baseline | 30.00 / 60.00 / 30.00 | 16.67/16.67/16.67/16.67 | 11.94/12.42/14.94/15.53 | 4.93/6.30/9.38/10.67 | N/A / N/A | 480.0 / 0.0 | 240.0 / 240 | 0.00 | nominal→nominal |
| 120 FPS*, FG on | modified | 30.00 / 60.00 / 30.00 | 16.67/16.67/16.67/16.67 | 11.85/12.38/14.85/15.36 | 4.64/6.16/9.39/10.60 | 16.66 / 0.00 | 480.0 / 0.0 | 240.0 / 240 | 0.00 | nominal→nominal |

\* Executado em painel interno de 60 Hz; não valida 120 apresentações físicas/s. Em `120_fg5`, o backpressure de drawable da tela de 60 Hz (`acquire_ms` P50 ≈ 16.66 ms) trava naturalmente a cadência em 60/30 FPS com 0 descartes e 0% de atrasos.

### Estado para publicação

Todos os gates técnicos e a matriz visível estão verdes e documentados. Os dois repositórios seguem sem commit e sem push, aguardando revisão e instrução do usuário para eventual organização de commits e publicação.


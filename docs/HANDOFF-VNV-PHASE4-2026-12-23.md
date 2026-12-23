# Handoff — Viva New Vegas Fase 4 (2026-12-23)

## Estado dos repositórios

- **`MacBeth` (`main` → `origin/main`)**: base anterior `f86d159`, recebendo este handoff junto com `docs/VNV-AUDIT.md`, `tests/fme_vnv_test.c`, `tests/vnv_gameplay.py` e o ponteiro do submódulo `upstream/fme`.
- **`upstream/fme` (`macbeth` → `origin/macbeth`)**: publicado em **`d4dbf2b`** (`vnv phase4: add itr/JIP/JG/Stewie fixes, fix NVSE kind-1 arg precedence, add 10 Stewie tweaks`), a partir de `ece3c95`.
- **Regras de segurança:** nunca alterar `~/Applications/Fallout New Vegas.app`, `~/Library/Application Support/MacBeth/Mods/FalloutNV/` ou saves reais do usuário. Todos os builds e replays rodam exclusivamente em cópias descartáveis APFS em `build/vnv-review/`.

## O que foi concluído e verificado nesta sessão

### 1. Diagnóstico e correção do VATS no Extended (e `roundtrip`)
- **Causa raiz confirmada por A/B:** o build anterior (`ece3c95`, antes dos 54 hooks novos) também retornava `[(0, 0)]` em `build/vnv-review/extended`, descartando regressão dos hooks.
- Diagnóstico de posição/LOS mostrou que `coc GSProspectorSaloonInterior` no VNV Extended posicionava o jogador em `(270.5, -1238.1, 3949.8)` — **493 unidades acima do teto do saloon** (`z = 3456.9`), deixando os 3 settlers do `placeatme` no piso abaixo com `los = 0` em toda a varredura de 360°.
- **Correção em `tests/vnv_gameplay.py`:** `setup()`, `vats()` e `roundtrip()` agora posicionam o jogador no piso do saloon `(-195, -460, 3462)` (mesmo padrão de `render()`), e `roundtrip()` fecha eventuais `MessageMenu` atrasados antes de `save GPCombat`.

### 2. Correção de precedência no compilador NVSE (`FD000021`)
- **Bug real em `upstream/fme/fme_compile.c`:** dentro de `command()`, comandos NVSE `kind == 1` (`Ar_HasKey`, `ar_Size`, `sv_Length`, etc.) eram compilados com `operands = 0` (`minprec = 0`), fazendo expressões como `Ar_HasKey aEntry "notify" && aEntry["notify"] == 1` engolirem `&& aEntry["notify"] == 1` no 2º argumento de `Ar_HasKey`.
- **Correção:**
  - `eval` (`0x153a`) e `TestExpr` (`0x1542`) continuam lendo 1 expressão completa (`operands = 0`).
  - `ar_Map` (`0x1568`) lê pares `chave::valor` via `args_map()`.
  - Os demais comandos `kind == 1` dentro de expressões agora leem operandos (`minprec = 25`), e `args_expr()` / `args_map()` aceitam `-` unário após vírgula (`ar_List 1, -2`).
  - Adicionado `fme_compile_line_for_test()` e `test_vnv_expr_compile_precedence()` em `tests/fme_vnv_test.c`.
  - Guard `if (!fme_game_mapped) return 0;` em `form_by_name()` para segurança em testes unitários antes do mapeamento de memória do guest.
- **Resultado em jogo:** os 8 erros `FD000021: array element not found` (`MCMExtender/CheckRequirements.gek`) desapareceram completamente (`MCM Extender: Loaded 8 mod menus.`, 0 erros).
- **Observação:** os erros restantes `FE000059` (`ln_B42Optics.txt:277`) e `FE0000C7` (`ln_B42Recoil.txt:329`) são caminhos esperados de fallback/autogen dos próprios mods para armas sem mira/modificação (`000E3778`).

### 3. +10 tweaks ativos do Stewie Tweaks (`32 → 42` implementados na união Base/Extended)
Adicionados em `upstream/fme/fme_jip.c`, `upstream/fme/hooks.txt` (20 novos pontos) e `tests/fme_vnv_test.c`, com log separado `native stewie:`:

| Tweak | Hooks | Perfil |
| --- | --- | --- |
| `bRemoveDownloadsButton` | `0x7cca43` | Base & Extended |
| `bHiddenFragsFix` | `0x891488`, `0x89175e` | Base & Extended |
| `bSkipSkillMenuIfNoPointsToAssign` | `0x7850e2` | Base & Extended |
| `bNoMinCompanionMapDistance` | `0x79ecd2` | Extended |
| `bStrengthAffectsAllThrowables` | `0x9bce85` | Extended |
| `bReloadJamsAffectedByAgility` | `0x491c19`, `0x5f2d27`, `0x5f30ef` | Extended |
| `bAgilityScalesMovementSpeed` (`bPlayer`, `bNPCs`, `fAgilityMovementSpeedMult`) | `0x647f2e`, `0x647f76`, `0x885b8d` | Extended (`0.005`) |
| `bNPCsTakeLimbFallDamage` (incluindo flags 2D→3D de som) | `0x8a64a5`, `0x8a64ec`, `0x8a652d` | Extended |
| `bNoXPBarInCombat` (`iCombatXPDelayMS`) | `0x77c7c0` | Extended (`3000`) |
| `bNoDisarmCompanions` | `0x89bc72`, `0x89bfaa`, `0x8daee0`, `0x89195e` | Extended |

### 4. Emissão limpa completa e validação 8/8 em gameplay
- Emissão limpa gerada de `build/vnv-review/all.jsonl` para `build/vnv-review/generated`: **`336` hook sites emitidos**, `93510` funções emitidas, `452` objetos compilados em `build/vnv-review/final-build/Fallout New Vegas.app`.
- **Matriz 8/8 aprovada** (0 traps, 0 erros `FD000021`, Reverse-Z ativo):
  - **Base (22 plugins):** `combat` (`240 → 234`, `0 → 2` estojos), `clip` (`2` tiros, `2` estojos, relógio `5.5119 → 5.5165`), `vats` (`[(0, 0), (1059, 2), (1056, 2), (0, 0)]`), `roundtrip` (`GPCombat` restaurado).
  - **Extended (43 plugins):** `combat` (`240 → 234`, `0 → 1` estojo), `clip` (`2` tiros, `2` estojos, relógio `5.5153 → 5.5199`), `vats` (`[(0, 0), (1059, 2), (1056, 2), (0, 0)]`), `roundtrip` (`GPCombat` restaurado).
- **Flags confirmadas ao vivo:**
  - Base: `native stewie: removeDownloads=1, noMinCompanionDist=0, strengthAllThrowables=0, reloadJamsAgility=0, agilityMoveSpeed=0 (1/1, 0.020), hiddenFrags=1, npcLimbFallDamage=0, noXPBarInCombat=0 (delay=3000), noDisarmCompanions=0, skipSkillMenu=1`
  - Extended: `native stewie: removeDownloads=1, noMinCompanionDist=1, strengthAllThrowables=1, reloadJamsAgility=1, agilityMoveSpeed=1 (1/1, 0.005), hiddenFrags=1, npcLimbFallDamage=1, noXPBarInCombat=1 (delay=3000), noDisarmCompanions=1, skipSkillMenu=1`
- **Nota:** no perfil descartável `build/vnv-review/extended`, `hNVSE-5e27b83a` e `Third_Person_Aim_Fix_NVSE-ce0ef12f` estão com `"enabled": false` em `modlist.json` (`hNVSE=0`, `3pAim=-1`); os arquivos `.ini` estão presentes em `mods/` e funcionam normalmente no Base (`hNVSE=1`, `3pAim=100`).
- **Suíte completa passando:** `emit_hooks_test.py`, `fme_compat_bridge_test.py`, `tickfix_discover_test.py`, `heap_diagnostics_test.py`, `modlist_io_test.py` (`200/200`), `python3 tools/build.py host-check --game fnv` (`70` fontes arm64) e `git diff --check` em ambos os repositórios.

## Ambiente descartável pronto para retomada

- `build/vnv-review/` (gitignored): contém `all.jsonl`, `generated/` (336 hooks), `objects-clean/`, `final-build/Fallout New Vegas.app`, `base/`, `extended/`, `scripts/` e o runner `play`.
- Referências locais disponíveis: `../Stewie Tweaks 10.00 Source/code`, `../ShowOff-NVSE`, e PDBs/ASMs em `build/vnv-review/` (`itr-nvse.dll`, `jip_nvse.dll`, `johnnyguitar.dll`, `ShowOffNVSE.dll`).
- Para recompilar rapidamente após alterar código em `upstream/fme` (sem mudar `hooks.txt`):
  ```bash
  w="$PWD/build/vnv-review"
  a="$HOME/Applications/Fallout New Vegas.app"
  c="$HOME/Library/Caches/MacBeth"
  python3 -u tools/build.py game --game fnv \
    --generated "$w/generated" --exe "$w/root/FalloutNV.exe" \
    --codec-prefix "$c/codecs/prefix" --unicorn-prefix /opt/local \
    --cache "$w/objects-clean" --out "$w/final-build" \
    --app-name "Fallout New Vegas" \
    --mtld3d-dylib "$a/Contents/Frameworks/libmtld3d.dylib" \
    --reshade-dylib "$a/Contents/Frameworks/libmacbeth_reshade.dylib" \
    --jobs 4 --no-call-trace
  ```
- Se alterar `hooks.txt`, reexecutar `tools/translate/emit.py "$w/all.jsonl" "$w/generated"` (mesmos flags da Fase 4).

## Próximos passos (fechamento da Fase 4 → Fase 5)

1. **Restantes de gameplay/movimento do Stewie Tweaks** (42 de 104 Base / 176 Extended implementados): priorizar `bPartialReloads`, `bRunSlowerInWater`, `bSlowBreathRegen`, `bLightStepAffectsCompanions`, `bReloadingWithNoAmmoSwapsAmmoTypes`, `bVatsExitKey`, `bDelayPostCombatLevelUp` / `bDelayPostCombatReputationPopup`, `bNoDespawnVisibleStuckProjectiles`, `bPowerArmorPreventsScreenBlood` / `bArmorPreventsBloodDecals`. Demais chaves restantes são majoritariamente HUD/UI/console/QoL.
2. **Validações ao vivo ainda abertas da Fase 4:** NPC casings, dano escalado (`bPlayer*DamageIgnoresScale`), agachar durante saque/coldre (`bCrouchWhileEquippingWeapons`), filtro Shift no VATS (`bShiftIgnoresFriendlyVATS`), desarme de companheiros, morte no meio de rajada VATS (`bVATSStopBurstIfTargetDead`), HUD em killcam, movimento escalado por agilidade (`bAgilityScalesMovementSpeed`), Hardcore/áudio/portas móveis (itr/JIP/JG) e `ShowOff` Caravan (`bFixCaravanCurrencyRemoval` está sob `#if 0` no source de referência).
3. **Regressão TTW** nos hooks compartilhados de `upstream/fme`.
4. **Habilitar/verificar `hNVSE` e `Third_Person_Aim_Fix_NVSE`** no `modlist.json` do perfil Extended se desejado em futuras validações.
5. **Fase 5:** validação ponta a ponta com instalação limpa via gerenciador, MCM persistence, ISControl, Enhanced Movement, Bad Touch, CC rain, diálogo, quests e Caravan.

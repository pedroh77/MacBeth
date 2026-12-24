# Phase 5A handoff — Viva New Vegas rendering support (2026-12-23)

**Updated after live validation.** See the latest results in [VNV-AUDIT.md](VNV-AUDIT.md#phase-5a).
The normalized particle color build and the current replay artifacts are in
`build/vnv5-particles/review/`. The original `build/vnv-review/` tree disappeared.
Read the reproduction notes in the audit before using historical commands below.
The public installer already passes the secondary entry in the checked-in symbols.

## Repository / safety state

- `MacBeth` on `main` at `d97bde8`; `upstream/fme` submodule on `macbeth` at `8fbf486`.
- All work is uncommitted; no commits or pushes were made.
- Tracked modifications: `docs/VNV-AUDIT.md`, `tests/fme_vnv_test.c`, `tests/vnv_gameplay.py`,
  `tools/vnv_audit.py`, and inside `upstream/fme`: `fme_jip.c`, `hooks.txt`.
- Untracked: this handoff document.
- Do not touch the real app, real profiles or real saves. Disposable copies live under the
  gitignored `build/` tree. The disposable Extended profile was previously edited to enable the
  rendering mods; `run.sh` rewrites only each disposable profile's
  `.../overwrite/Config/MacBethVNV.ini`.

## What is implemented in the working tree

### 1. Shader configuration / gate (`upstream/fme/fme_jip.c`)

- Globals `fme_depth_resolve`, `fme_vp_terrain`, `fme_vp_particles`.
- `fme_early_render_config_init()` derives defaults from the staged loose pack and reads `[Fixes]`
  `DepthResolve`, `VanillaPlusTerrain`, `VanillaPlusParticles`. `ShaderLoader=0` forces all three off.
- `fme_vp_particles` requires `ShaderLoader`, loose `NOLIGHTTEXSOFT.pso` + `NOLIGHT000.vso`,
  native `DepthResolve`, and `VanillaPlusParticles != 0`. Base has no soft pack and stays off.
- `AllowUnsafeLooseShaders=0` remains required for normal rendering. CTAB checking records each
  unmet provider dependency independently (Depth Resolve / Vanilla Plus Terrain / Vanilla Plus
  Particles) and unlocks the corresponding loose shaders only when the provider is active.
- `native phase5: DepthResolve=%d, VanillaPlusTerrain=%d, VanillaPlusParticles=%d` is logged.

### 2. Depth Resolve and Vanilla Plus Terrain (previous part of Phase 5A)

- Native RESZ INTZ texture path, private 41-slot vtable copy for INTZ wrapper dimensions (fixes VATS
  `R6025`), depth parameter math for both projection conventions, water/alpha snapshot ordering.
- Terrain pass generation (`AddPass_Landscape` via the seven `BSShaderPPLightingProperty` vtable
  entries), runtime landscape pass clamp **0..6** with maximum native landscape pass **558**, separate
  LOD blend pass **560** falling back to the original `UpdateLights`, and native 24-pointlight
  `UpdateLights` with `PointlightColors` (`pix2`) and `PointlightPositions` (`pix2 || pix7`).
- The detailed implementation and earlier live evidence (375-hook terrain build, 8/8 gameplay
  regressions, lighting matrix, 24-light terrain probe log `build/vnv5-terrain/highlights-test/fnv.log`)
  are in `docs/VNV-AUDIT.md`. Those runs are historical relative to the final particle build.

### 3. Vanilla Plus Particles 1.0.3

- **Vertex declarations/packing/locking.** `0xE69790` / `0xE696A0` declarations add the extra
  TEXCOORD1 elements and cache declarations at renderer `+0x284`/`+0x280`; 44-byte/40-byte layouts;
  `0xE6AB40` / `0xE69EA0` point packing; `0xE6D3A0` strip topology and sentinel indices; the four
  stride immediate hooks (`0xE704DB`, `0xE70580`, `0xE708BA`, `0xE708FB`) and three lock hooks
  (`0xE7052D`, `0xE705D0`, `0xE709F3`) scale `40→44` / `36→40` consistently.
- **Soft shaders.** `BSShaderNoLighting::LoadShaders` paths create five `NiD3DPixelShader` wrappers
  for `NOLIGHTTEXSOFT.pso`, `NOLIGHTVCONLYSOFT.pso`, `NOLIGHTTEXVCSOFT.pso`,
  `NOLIGHTTEXVCPMASOFT.pso`, `NOLIGHTMATSOFT.pso`; replacement and failure release old wrappers.
  `LoadStagesAndPasses` adds 22 `NiD3DTextureStage` objects.
- **Setup / post / constants.** `SetupTextures` (`0xBC8D40`, pass types `66..87`) binds the Depth
  Resolve INTZ texture to the pass's last stage, sets nearest filtering and configures the stage.
  `PostRenderSetup` (`0xBC8D90`) restores the matching **base** pixel shader handle (from base shader
  object `+0x2c`), even without a soft wrapper. `UpdateConstants` (`0xBC9A50`) selects the matching
  soft shader for soft particle passes, uploads radius to vertex c41, `(softscale, 0, 1/w, 1/h)` to
  pixel c8, and DepthConstants to pixel c9 for Forward-Z `(far, near, near-far, near*far)` or
  Reverse-Z `(near, far, far-near, near*far)`; `VPSoftScale` extra data overrides the 0.25 default.
- **ABI corrections verified against generated code/live trace:** `NiD3DPass` fields are
  `m_uiCurrentStage +0x14`, `m_uiStageCount +0x18`, `m_kStages.pBase +0x24`, `MaxSize +0x28 (u16)`,
  `m_spPixelShader +0x44`; `BSShaderNoLighting` fields are `spPasses +0x6c`,
  `spPixelShaders +0x154`.
- **Trace.** `FME_VPP_TRACE=1` enables a bounded (256-line), deduplicated trace reporting `decl`,
  `pack points`, `pack strips`, `lock`, `shaders loaded=`, `stages passes=`, `setup pass=...`,
  and `update ... rev=0/1`. Temporary debug traces used while diagnosing SetupTextures were
  removed from `fme_vpp_setup_textures` before the final build.

### 4. Critical SetupTextures reachability fix (new in this session)

`BSShaderNoLighting::SetupTextures` at `0xBC8D40` was merged into the preceding function record
`0xBC8D30` in `build/vnv-review/all.jsonl`. The hook was emitted at label `L_bc8d40`, but `0xBC8D40`
was not a dispatch entry, so the game's vtable call fell through to the Unicorn fallback and the hook
never ran.

Fix: pass a filtered secondary-entry map to `emit.py`:

```json
{"12356912": [12356928]}
```

(`12356912 = 0xBC8D30`, `12356928 = 0xBC8D40`; file written to
`build/vnv5-particles/extra-entries.json`.) The emitter now emits `b_bc8d30`, wrapper `g_bc8d40`,
and table entry `g_bc8d40` (`rt_fn_count = 86063`). Do not pass the whole
`symbols/fnv/extra_entries.json` unless intentionally regenerating the ~7,448 other secondary
wrappers; that would restore Phase-4-style 93,510-function output and recompile many TUs.

Re-emission command used (log: `build/vnv5-particles/emit.log`):

```bash
python3 -u tools/translate/emit.py build/vnv-review/all.jsonl build/vnv5-particles/generated \
  --pe build/vnv-review/root/FalloutNV.exe \
  --hooks upstream/fme/hooks.txt \
  --hooks upstream/recomp/host/fme_shim/fnv_host_hooks.txt \
  --hook-gate host_fme_hooks_enabled \
  --extra build/vnv5-particles/extra-entries.json
```

Result: **394 hook sites**, **86,063 functions emitted**, 6 unchanged skips. Generated wrapper
present at `build/vnv5-particles/generated/tu_00179.c:251` and in `table.c`.

Rebuild command/result:

```bash
python3 -u tools/build.py game --game fnv \
  --generated "$PWD/build/vnv5-particles/generated" \
  --exe "$PWD/build/vnv-review/root/FalloutNV.exe" \
  --codec-prefix "$HOME/Library/Caches/MacBeth/codecs/prefix" \
  --unicorn-prefix /opt/local \
  --cache "$PWD/build/vnv-review/objects-clean" \
  --out "$PWD/build/vnv5-particles/app" \
  --app-name "Fallout New Vegas" \
  --mtld3d-dylib "$HOME/Applications/Fallout New Vegas.app/Contents/Frameworks/libmtld3d.dylib" \
  --reshade-dylib "$HOME/Applications/Fallout New Vegas.app/Contents/Frameworks/libmacbeth_reshade.dylib" \
  --jobs 4 --no-call-trace
```

Build log (`build/vnv5-particles/build.log`): `macOS objects: 450 reused, 2 compiled`,
FME patched 47 `ScriptCommands` references. App:
`build/vnv5-particles/app/Fallout New Vegas.app`. Binary debug strings confirm the temporary
`setup-enter` trace is gone.

## Deterministic / static validation already passed

Logs are under `build/vnv5-particles/`:

- `python3 tests/fme_compat_bridge_test.py` — rc 0, including the 15 Phase 5A deterministic suites
  (2 Depth Resolve, 4 Terrain, 9 Particles: declarations, packing, locking, strips, soft shader
  load/reload/release, 22-stage creation, SetupTextures, PostRenderSetup base restoration,
  UpdateConstants missing paths/depth math, trace bounds/dedup). Log `compat-test.log`.
- `python3 tests/emit_hooks_test.py` — rc 0. Log `emit-hooks-test.log`.
- `python3 tests/fme_shim_test.py` — rc 0. Log `fme-shim-test.log`.
- `python3 tests/tickfix_discover_test.py` — rc 0. Log `tickfix-test.log`.
- `python3 tests/heap_diagnostics_test.py` — rc 0. Log `heap-test.log`.
- `python3 tests/modlist_io_test.py` — 200 checks, 0 failures. Log `modlist-test.log`.
- `python3 tools/build.py host-check --game fnv` — 70 sources compiled. Log `host-check.log`.
- `uv run tools/vnv_audit.py --check-render` — **153/153 sources**, rc 0. Log `audit.log`:
  - Base: default 37/276, no-depth 35/276, no-terrain 4/276, particles-disabled 37/276,
    particles-requested-no-depth 35/276, reverse-z 276/276, diagnostic 276/276.
  - Extended: default 73/292, no-depth 41/292, no-terrain 40/292, particles-disabled 43/292,
    particles-requested-no-depth 41/292, reverse-z 292/292, diagnostic 292/292.
- `python3 -m py_compile tests/vnv_gameplay.py tools/vnv_audit.py` — OK.
- `git diff --check` and `git -C upstream/fme diff --check` — clean.

## Live verification update

The SetupTextures dispatch fix works. Both corrected Extended replays show 11 setup
signatures, five updates, two lock signatures and three packing paths.
Use `review/normalized/Fallout New Vegas.app`, not the older particle app. The
older build uses raw UBYTE4 color and produces a white Flamer burst.
Run `verify-render` with `--extended --require-particle-trace --recording <rec.mov>`,
plus `--reverse-z` when appropriate. Inspect `review/qualify.log` for the positive and
negative controls. The intentional failure is the older Reverse-Z recording.
All four `verify-depth` runs passed with the IMAD focus effect, immersion and recovery.
See the audit for limitations and the isolated Forward-Z scene traversal trap.

The disposable drivers in `review/` use `profiles/` and the corrected app. Give each
run a fresh output directory. The old generated files can be reused for C-only changes.
Restore the original translation inputs before re-emitting hooks. The audit and
`review/extras.log`, `matrix_highlights.log`, `base-check.log` and `matrix_gameplay.log`
are the current sources for replay status. Do not launch multiple games at once.

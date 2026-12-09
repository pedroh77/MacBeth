# Session Report — Issue #17 Fallback Pipeline Fix, Symbol Additions & Emitter SIMD Coverage (2026-12-09)

## 1. Overview
Investigating GitHub Issue #17 (Oblivion freezing on actor effects) uncovered a **translation-pipeline defect that made thousands of real engine functions run in the Unicorn
fallback interpreter instead of native code** on nearly every MacBeth build. Fixing it removed 5,000–14,000 stubs per title, which is both a correctness and a substantial
performance fix. The session also touched the symbol maps (two audit-driven additions), the installer's translation cache invalidation, and — after the fact — the emitter's
SIMD coverage.

This report records the whole chain: the original crash analysis, the pipeline root cause, per-build measurements, the symbol/tooling changes, and the emitter upgrade that
landed afterwards, plus an estimate of what remains in fallback per game.

---

## 2. Issue #17 triage

### Symptom
Oblivion reliably traps on actor effects (weapon/arrow impacts, NPC magic, and **Heal cast on itself**), always at:

```text
[host] TRAP (thread 1): no function at address at 0x766144 (EIP~0x7660a4, stack_return=…)
```

with a garbage/zero vtable in the diagnostics, no memory pressure and no GPU errors.

### What the addresses actually are
Using the exact retail binary (`Oblivion.exe`, Steam Steamless-unpacked, `f3a0ebe3…`, the hash of `symbols/oblivion-steam`):

- `0x766144` is **not a function entry**: it is `FLD dword ptr [ESP+0x7C]` inside `FUN_00765990` (`0x765990–0x766F1F`, one of the magic/effect callback routines reached from a
  function-pointer table in `.rdata`).
- `0x7660a4` is the return address of the `call 0x47D9B0` at `0x76609F`; the runtime stores the guest EIP only on `RET`, so this is "the last function that returned", not the
  call site.
- The symptom is therefore a **transfer of control into the middle of a real function**, followed by `rt_call → rt_fallback`.

### A symbol-map artifact next door
`functions.tsv` contains a "function" at `0x766146`, two bytes after the trap address. It is not code: `FixEntries.java` treats every aligned dword in `.rdata`/`.data` as a
candidate pointer, and because `Oblivion.exe` ships **no base relocations** (`data directory[5]` = rva 0 / size 0) the relocation filter is bypassed. The candidate was the ASCII
bytes `Fav\0` inside the `sKBWebFavorites` string (`.rdata:0xA61814`). It is emitted as a fallback stub and is harmless, but it is the kind of false positive that made the
dump look complete when it was not.

---

## 3. Root cause — secondary entry points were never dumped

`symbols/*/extra_entries.json` lists **secondary entry points** recovered by `FixEntries.java`: hand-written CRT blocks and table-reached callbacks that live *inside* an
existing Ghidra function. `emit.py` has supported them all along — it turns a valid extra entry into a dispatchable `g_<addr>` wrapper (`b_<parent>(c, ent)`).

But `ApplyMetadataAndDump.java` only walked **linear flow from each function entry**. An extra entry that the flow walk does not reach was absent from the P-code dump, so
`emit.py` could not emit it and fell back to:

```c
void g_769340(CPU *c){rt_fallback(c,0x769340u);}
```

Every call to such a function then crossed the native → Unicorn boundary: full GPR/EFLAGS/x87/XMM marshalling, a per-basic-block hook, a global mutex, and TCG emulation,
before copying the state back. On the Steam build of Oblivion this affected **5,436 functions**, including every magic/effect callback (`0x769340`, `0x7bd0a0`, `0x7dc8d0`,
`0x7de080`, `0x982bfa`, `0x64b150`, `0xa162f0`, …).

---

## 4. Fix — commit `b6fe8a8`

`ApplyMetadataAndDump.java` now reads `extra_entries.json` from the symbol directory and seeds each function's flow walk with its extra entries. Only addresses that are
**real instruction starts** are kept; a candidate that falls inside an existing instruction (the `0x766146` class above) is skipped so the surrounding block is not corrupted.
`quick-install.sh` continues to consume the same maps — no map regeneration was needed, and regenerating Oblivion Steam's map reproduced the committed one byte-for-byte.

Measured with the pre-existing emitter (all numbers: emitted functions and `rt_fallback` stubs in `stubs.c`):

| build | stubs before | stubs after | emitted before → after |
|---|---|---|---|
| Oblivion Steam | 5,436 | **14** | 46,409 → 51,831 |
| Oblivion GOG | 5,429 | **16** | 46,429 → 51,842 |
| Fallout 3 Steam | 14,410 | **22** (30 after `2bfee73`) | 88,805 → 103,193 (103,204 after `2bfee73`) |
| Fallout 3 GOG | 5 | **4** | 85,334 → 85,335 |
| FNV Steam | 5,198 | **5** | 88,311 → 93,504 |
| FNV GOG | 5,199 | **6** | 88,317 → 93,510 |
| Skyrim | 8 | **8** | 78,501 → 78,501 (byte-identical output) |

In-game validation: **Heal on self no longer traps** on both the Steam and GOG Oblivion builds. Skyrim is unaffected by the change; Fallout 3 GOG was already healthy.

---

## 5. Store coverage and issue follow-up

- The defect was **not Steam-specific**. The claim in an early issue comment that GOG "likely does not apply" was wrong (GOG 5,429 stubs vs Steam 5,436); it was corrected in
  place on GitHub.
- The Copilot-generated WIP PR (#18) contained no changes (0 files) and was closed with a note that work continues in #17.
- Audit of the remaining runtime logs with the current maps reports **no `MISSING in .text` addresses** for Oblivion GOG, FNV Steam, Fallout 3 Steam or Skyrim.

---

## 6. Symbol-map additions and audit tooling

### `tools/audit_fallbacks.py` (commit `46b5819`)
- Skyrim ships **one game build** but two Steamless unpackers (CLI and GUI) produce byte-different `TESV.exe` files; `symbols/skyrim/metadata.json` records both as `sha256`
  and `sha256_steamless_cli`. The tool only compared `sha256`, so `--update-symbols` refused the CLI build and the emit-report cache (`translate-d97eb0cc0cee`) was never found.
  Every `sha256*` key is now an accepted map hash, the emit-report lookup tries each one, and the error lists all accepted hashes.
- The symbol writer now preserves the file's address width (Skyrim uses unpadded hex), so adding one entry no longer rewrites an entire 78k-line map.

### Symbol additions
- **Skyrim `0x0084c0f0`** — a real four-instruction getter (`mov eax,[esp+4]; mov ecx,[eax+0x10]; push 1; call 0x84b910; ret`) logged 4× by the runtime fallback. Added via
  `--update-symbols` (Ghidra-validated): `functions` 78,497 → 78,498.
- **Fallout 3 Steam** (commit `2bfee73`) — 16 functions and 3 secondary entries from the fallback log, validated against `Fallout3.exe c3f97c22…` (prologues, hotpatch
  `mov edi,edi` stubs, `cmp` hot paths; SEH/mid-function blocks for the extras): `functions` 84,312 → 84,328, `extra_parents` 16,676 → 16,679.
  These 16 functions are **still emulated** because they use SIMD operations the emitter did not support at the time (see §7).

### `tools/ghidra/AddFallbackSymbols.java` (`bba3597`)
The Ghidra helper used by `--update-symbols` was only present locally; it is now tracked in the repository.

---

## 7. Emitter SIMD coverage (commit `a962ff2`, Google Gemini)

The leftovers above were dominated by SIMD instructions that the emitter rejected with `callother <op>`, sending whole functions to Unicorn. `a962ff2` adds:

| op | helper in `rt.h` |
|---|---|
| `sqrtps` | `SQRTPS` (per-lane `sqrtf`, NaN-preserving) |
| `pshufb` | `PSHUFB` (byte shuffle, high-bit → zero) |
| `pshuflw` | `PSHUFLW` (low four 16-bit lanes, upper 64 bits preserved) |
| `psllw` | `PSLLW` (16-bit lane shift, bits shifted out are dropped) |
| `packssdw` | `PACKSSDW` + `SAT16` (signed saturation to 16 bits) |

and treats `_avx2` call-others like `_avx512`: `rt_cpuid` advertises no AVX2/AVX-512, so the ISA-dispatched CRT branches are unreachable; they are emitted as a runtime
`TRAP_UNSUPPORTED` instead of rejecting the whole function to the fallback.

Verification: the helpers compile under the game flags and a smoke test produced the expected results (`PSLLW(0x1112…,2) = 0x4448…`, `PACKSSDW` saturating to `0x7fff`,
`PSHUFB`/`PSHUFLW` shuffling as specified).

---

## 8. Translation cache invalidation (commit `4fcf71c`)

The generated-C cache stamp covered only `emit.py`, `flaglive.py` and the FNV hook files. Adding functions to `symbols/*/functions.tsv` (or changing
`ApplyMetadataAndDump.java`) therefore silently reused C generated from the previous map — including with `--keep-ghidra`, where the P-code dump itself was stale.
The stamp now covers the P-code dump script and the selected symbol map, and a cached dump is reused only when it carries a matching `$JSONL.sym-stamp`.

---

## 9. Remaining fallback per game (estimate, 2026-12-09)

“Stubs” = entries that emit routes to `rt_fallback`. “Measured” was produced with the current pipeline; “estimate” extrapolates from the last available emit report plus the
`a962ff2` coverage and is marked accordingly (the corresponding executables were removed from disk after those builds).

| build | before fix | after `b6fe8a8` | after `a962ff2` | nature of what remains |
|---|---|---|---|---|
| Oblivion Steam | 5,436 | 14 | ~14 (estimate) | empty functions, entry-not-in-body, GS-segment probe |
| Oblivion GOG | 5,429 | 16 | **16 (measured)** | 7 empty + 3 entry-not-in-body + 1 GS segment + 5 entries with no dumped body |
| Fallout 3 Steam | 14,410 | 22 → 30 (`2bfee73`) | ~14 (estimate) | 10 empty + 2 entry-not-in-body + 2 unattributed; the 14 `pshufb`/`pshuflw` stubs and 2 AVX2 stubs are now emitted |
| Fallout 3 GOG | 5 | 4 | ≤4 (estimate) | empty / entry-not-in-body |
| FNV Steam | 5,198 | 5 | ~5 (estimate) | `callother in` ×2, `LocalDescriptorTableRegister`, `swi`, GS segment |
| FNV GOG | 5,199 | 6 | ~6 (estimate) | same class |
| Skyrim | 8 | 8 | ~2 (estimate) | 4 `sqrtps`, 1 `psllw`, 1 `packssdw` now translated; empty/unattributed leftovers |

Notes:
- The "empty function" class are data-derived false positives (a pointer into a string/table that Ghidra disassembled into an instruction-less function). They are
  unreachable in practice.
- "entry not in body" entries are points the dumped flow never reaches (mis-splits); they are likewise not called by real code paths.
- `GS segment` / `callother in` / `LDT` / `swi` are legacy or privileged instructions in CRT ISA probes, not game code.
- After `a962ff2`, no *reachable* engine function is known to remain in fallback on any of the seven builds; the residual counts above are dominated by unreachable entries.

---

## 10. Performance implications

The defect was live in every MacBeth build since the extra-entry metadata was introduced (the dump script never consumed it), and the fallback is expensive per call: full
register/FPU/XMM marshalling, a global mutex, a per-block hook and TCG emulation, plus stop/resume on every native call made from interpreted code. The observed logs confirm
real usage — Oblivion: 10 unique addresses/28 hits in a session; Fallout 3: 17; FNV (pre-fix log): 1,437 unique, 30,771 hits; Skyrim: 2.

Expected user-visible impact was **stutter and hitches, not a constant low frame rate**, concentrated where those blocks live: combat/effects/magic (Oblivion), CRT and
SIMD-heavy helpers (Fallout 3), and likely cell loads and menus. Worst by far was **Fallout 3 Steam (14,410 stubs)**; **Skyrim and Fallout 3 GOG were effectively
unaffected**. Users get the fix by reinstalling through the GUI installer (which pulls `main` on every install) or by `git pull` + rebuild.

---

## 11. Follow-ups

1. **Filter false-positive entry points** in `FixEntries.java` when the executable has no relocation table (e.g. require the candidate to be referenced from code, or to decode
   as a valid function prologue). This would drop the "empty function" class and the `0x766146`-style artifacts at the source.
2. `pshufb`/`pshuflw`/`psllw`/`packssdw`/`sqrtps` are covered; other `callother` SIMD ops may exist in less-common builds and should be handled the same way when seen in
   logs.
3. The issue #17 reporter has not yet confirmed Steam/GOG; both paths should now be fixed.
4. A short README/performance note about the interpreter-to-native change is worth writing for the next release.

---

## 12. Commits and files

| commit | summary |
|---|---|
| `b6fe8a8` | ghidra: dump valid secondary entry points instead of stubbing them |
| `46b5819` | audit: accept every `sha256*` in symbol metadata, add missing Skyrim fallback function (`tools/audit_fallbacks.py`, `symbols/skyrim/`) |
| `2bfee73` | symbols(fallout3-steam): 16 functions + 3 secondary entries from the fallback audit |
| `4fcf71c` | installer: regenerate translation when the symbol map or dump script changes |
| `bba3597` | ghidra: add `AddFallbackSymbols.java` to the repository |
| `a962ff2` | emit: support `sqrtps`, `pshufb`, `pshuflw`, `psllw`, `packssdw` and unreachable AVX2 traps (`tools/translate/emit.py`, `upstream/recomp/rt.h`) |

Issue activity: #17 updated with the root cause and both stores; PR #18 (empty Copilot WIP) closed.

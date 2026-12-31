"""Build-time relocation patcher for extending the game's ScriptCommands table
and fixing vanilla ScriptRunner::EvalExpression stack buffers.

Profiles are selected by mode and exact executable hash:

  mode='fose'    Fallout 3 GOG and Steam table references, command limits and load hooks
  mode='legacy'  the 40 ScriptCommands table relocations, 6 EvalExpression buffer
                 fixes, 1 LOD landscape specular fix, plus the three hand-written
                 hooks that needed host callbacks (kept for the pre-FME translation path)
  mode='fme'     the 40 table relocations, 6 EvalExpression buffer fixes, and 1 LOD
                 landscape specular fix; the hooks themselves come from
                 upstream/fme/hooks.txt via emit.py --hooks, so no host externs are needed
"""

_EX_BASE = b'((V)host_script_cmd_base)'
_EX_MAX = b'((V)host_script_cmd_max_opcode)'
_EX_CNT = b'((V)host_script_cmd_count)'


def _off(delta: int) -> bytes:
    return f'((V)(host_script_cmd_base+0x{delta:x}u))'.encode()


# Fallout: New Vegas 1.4.0.525 — every place that reads the vanilla ScriptCommands table
# (count 0x280, max opcode 0x1280, base 0x1190910). Keyed by label -> (old_literal, replacement,
# expected occurrence count) inside that label's instruction block.
_FNV_140525_CMDTABLE_RELOCS = {
    'L_593909:': (b'((V)0x1280ULL)', _EX_MAX, 3),
    'L_5b115b:': (b'((V)0x1280ULL)', _EX_MAX, 3),
    'L_5b1170:': (b'((V)0x1190910ULL)', _EX_BASE, 3),
    'L_5b19a0:': (b'((V)0x280ULL)', _EX_CNT, 3),
    'L_5b19af:': (b'((V)0x1190910ULL)', _EX_BASE, 1),
    'L_5b19cc:': (b'((V)0x1190914ULL)', _off(0x04), 1),
    'L_5b19f6:': (b'((V)0x1190918ULL)', _off(0x08), 1),
    'L_5bcbdd:': (b'((V)0x280ULL)', _EX_CNT, 3),
    'L_5bcc08:': (b'((V)0x119091cULL)', _off(0x0c), 1),
    'L_5bcc2b:': (b'((V)0x1190910ULL)', _EX_BASE, 1),
    'L_5bcc4e:': (b'((V)0x1190914ULL)', _off(0x04), 1),
    'L_5bcc6e:': (b'((V)0x119091cULL)', _off(0x0c), 1),
    'L_5bcc84:': (b'((V)0x119091cULL)', _off(0x0c), 1),
    'L_5bcca4:': (b'((V)0x1190914ULL)', _off(0x04), 1),
    'L_5bccb6:': (b'((V)0x1190914ULL)', _off(0x04), 1),
    'L_5bccd2:': (b'((V)0x119091cULL)', _off(0x0c), 1),
    'L_5bcce2:': (b'((V)0x1190914ULL)', _off(0x04), 1),
    'L_5bccf2:': (b'((V)0x1190910ULL)', _EX_BASE, 1),
    'L_5bcd11:': (b'((V)0x119091cULL)', _off(0x0c), 1),
    'L_5bcd21:': (b'((V)0x1190910ULL)', _EX_BASE, 1),
    'L_5bcd40:': (b'((V)0x1190914ULL)', _off(0x04), 1),
    'L_5bcd52:': (b'((V)0x1190914ULL)', _off(0x04), 1),
    'L_5bcd6e:': (b'((V)0x1190914ULL)', _off(0x04), 1),
    'L_5bcd7e:': (b'((V)0x1190910ULL)', _EX_BASE, 1),
    'L_5bcd9d:': (b'((V)0x1190910ULL)', _EX_BASE, 1),
    'L_681238:': (b'((V)0x1280ULL)', _EX_MAX, 3),
    'L_681255:': (b'((V)0x280ULL)', _EX_CNT, 3),
    'L_681274:': (b'((V)0x280ULL)', _EX_CNT, 3),
    'L_681709:': (b'((V)0x1190930ULL)', _off(0x20), 1),
    'L_68171f:': (b'((V)0x1190920ULL)', _off(0x10), 1),
    'L_681750:': (b'((V)0x1190930ULL)', _off(0x20), 1),
    'L_681ae9:': (b'((V)0x1190930ULL)', _off(0x20), 1),
    'L_681cdc:': (b'((V)0x1190910ULL)', _EX_BASE, 1),
    'L_6820fd:': (b'((V)0x1190924ULL)', _off(0x14), 1),
    'L_68228a:': (b'((V)0x1190922ULL)', _off(0x12), 1),
    'L_6822fd:': (b'((V)0x1190924ULL)', _off(0x14), 1),
    'L_682350:': (b'((V)0x1190924ULL)', _off(0x14), 1),
    'L_6823b0:': (b'((V)0x1190924ULL)', _off(0x14), 1),
    'L_87a906:': (b'((V)0x1190922ULL)', _off(0x12), 1),
    'L_87a946:': (b'((V)0x1190924ULL)', _off(0x14), 1),
}

# Vanilla ScriptRunner::EvalExpression (0x00593db0) allocates only 71 bytes for
# tokenBuf ([EBP-0x298..EBP-0x252]) immediately before skipPush ([EBP-0x251]) and
# 512 bytes for exprCopy ([EBP-0x250]). Precompiled NVSE `if eval` tokens >= 71 bytes
# overflow tokenBuf into skipPush and abort the script ('failed to evaluate expression').
# Expanding the frame from 0x34c to 0x2400 places exprCopy at [EBP-0x1400] (max 0xfff)
# and tokenBuf at [EBP-0x2400] (4096 B), leaving all original locals untouched.
# Epilogue at L_594b0c restores ESP from EBP, so stack cleanup stays exact.
_FNV_140525_EVAL_BUFFER_FIXES = {
    'L_593db3:': (b'((V)0x34cULL)', b'((V)0x2400ULL)', 3),
    'L_593e10:': (b'((V)0x200ULL)', b'((V)0xfffULL)', 3),
    'L_593e35:': (b'((V)0xfffffdb0ULL)', b'((V)0xffffec00ULL)', 1),
    'L_593e47:': (b'((V)0xfffffdb0ULL)', b'((V)0xffffec00ULL)', 1),
    'L_593e4f:': (b'((V)0xfffffdb0ULL)', b'((V)0xffffec00ULL)', 1),
    'L_593e58:': (b'((V)0xfffffd68ULL)', b'((V)0xffffdc00ULL)', 1),
}

# Vanilla BSShaderPPLightingProperty::CheckSpecular (0x00b68b10) skips specular
# setup for near-field multi-texture landscape (ulFlags[0] & 0x20000), but forgets
# to skip LOD landscape (ulFlags[1] & 0x2 at +0x24, SF2_LOD_LANDSCAPE).
# With DXT5 LOD normal maps (e.g. VNV Pre-Generated Terrain LOD), setting
# SF1_SPECULAR causes ShadowLightShader to pick an incompatible shader lacking
# LODLANDCLIP, rendering unclipped flat brown LOD terrain over loaded cells.
_FNV_140525_LOD_LANDSCAPE_FIXES = {
    'L_b68b19:': (
        b'if(t18100&1){RT_BRANCH(0xb68b19u);goto L_b68bea;}',
        b'if((t18100&1)||(LDM((uint32_t)((((V)ecx)+((V)0x24ULL))&MASKV(4)),1)&0x2u))'
        b'{if(LDM((uint32_t)((((V)ecx)+((V)0x24ULL))&MASKV(4)),1)&0x2u)'
        b'{if(eax&1u){STM((uint32_t)((((V)ecx)+((V)0x38ULL))&MASKV(4)),0u,4);'
        b'STM((uint32_t)((((V)ecx)+((V)0x20ULL))&MASKV(4)),eax&~1u,4);}}'
        b'RT_BRANCH(0xb68b19u);goto L_b68bea;}',
        1,
    ),
}

# Legacy (pre-FME) hooks: game-code entry points that need host callbacks, so they could not be
# expressed in the declarative hooks.txt dialect. Only applied in mode='legacy'.
_FNV_LEGACY_SCRIPT_EXT_HOOKS = {
    'L_5e1035:': (
        b'{RT_BRANCH(0x5e1035u);goto L_5e0f5c;}',
        b'{host_script_apply_goto_main(ebp);RT_BRANCH(0x5e1035u);goto L_5e0f5c;}',
        1,
    ),
    'L_5e134c:': (
        b'{RT_BRANCH(0x5e134cu);goto L_5e127b;}',
        b'{host_script_apply_goto(ebp);RT_BRANCH(0x5e134cu);goto L_5e127b;}',
        1,
    ),
    'L_848c72:': (
        b'X87CHK(0x848c72u,2);{X87_PRE;SAVE_REGS;g_848ca0(c);LOAD_REGS;X87_POST;}',
        b'X87CHK(0x848c72u,2);{X87_PRE;SAVE_REGS;g_848ca0(c);LOAD_REGS;X87_POST;}host_script_on_game_loaded();',
        1,
    ),
}

# Fallout 3 GOG 1.7.0.3. The bytecode evaluator checks the exclusive opcode
# limit, while lookups and condition setup compare against the last valid index.
# The startup assertion at 519ab0 verifies the original image sentinel (unchanged).
FO3_GOG_SHA256 = 'df9f0e1ec2c5413a9cef2db2dde6d926b99707d528049af4eb15538587d55f99'
_FO3_GOG_RELOCS = {
    # Reset per-script load notifications on save load and new game.
    'L_6d103a:': (b'((V)0xe0ea08ULL)', b'(fose_on_load(), ((V)0xe0ea08ULL))', 1),
    'L_680de7:': (b'g_c24b70(c);', b'g_c24b70(c);fose_on_load();', 1),
    'L_50d514:': (b'((V)0x1238ULL)', _EX_MAX, 3),
    'L_519ba7:': (b'((V)0xf5a43cULL)', b'((V)(host_script_cmd_base+40u*host_script_cmd_count+4u))', 3),
    'L_53edab:': (b'((V)0x58c0ULL)', b'((V)(40u*host_script_cmd_count))', 3),
    **{f'L_{pc:x}:': (b'((V)0x237ULL)', b'((V)(host_script_cmd_count-1u))', 3)
       for pc in (0x519b19, 0x51ad4b, 0x51d98f, 0x5ae7ea, 0x5ae7fd, 0x5ae809)},
}
# Group instruction sites by the field of the 40-byte CommandInfo they read.
for _field, _sites in {
    0x00: (0x519b28, 0x51ad59, 0x51d99a, 0x53ecc5, 0x53ed31, 0x53ed49, 0x53ed7d, 0x53ed94, 0x5aebaf),
    0x04: (0x519b79, 0x53ecdd, 0x53ed15, 0x53ed60),
    0x08: (0x519c12,),
    0x0c: (0x53ecad, 0x53ecf9),
    0x10: (0x5ae5bf,),
    0x12: (0x5aedb0, 0x5aedf1, 0x5aee3b, 0x5aef47, 0x5af0d9, 0x6f209b),
    0x14: (0x5aedff, 0x5aee47, 0x5af03a, 0x5af0eb, 0x6f20c5),
    0x20: (0x5ae5ae, 0x5aeac7),
}.items():
    for _pc in _sites:
        _FO3_GOG_RELOCS[f'L_{_pc:x}:'] = (
            f'((V)0x{0xf54b78 + _field:x}ULL)'.encode(), _off(_field) if _field else _EX_BASE, 1)

# Steam 1.7.0.4 needs its own translated sites and matching runtime profile.
FO3_STEAM_SHA256 = 'c3f97c2255fa041a851c17cf372d69aaadd8694e2dc4230ba556001bbfbd2f3e'
_FO3_STEAM_RELOCS = {
    # Reset per-script load notifications on save load and new game.
    'L_9be682:': (b'((V)0xfa22d8ULL)', b'(fose_on_load(), ((V)0xfa22d8ULL))', 1),
    # Steam emits this shared new-game tail inside both b_9671b0 and g_9671f0.
    'L_9672c5:': (b'g_57afd0(c);', b'g_57afd0(c);fose_on_load();', 1, 2),
    # Bounds/sentinel checks. L_78a06b ends the preceding table and is untouched.
    'L_5cb202:': (b'((V)0x1238ULL)', _EX_MAX, 1),
    'L_78a0a3:': (b'((V)0x1110c4cULL)', b'((V)(host_script_cmd_base+40u*host_script_cmd_count+4u))', 3),
    'L_797200:': (b'((V)0x58c0ULL)', b'((V)(40u*host_script_cmd_count))', 3),
    # Steam pre-folds ScriptCommands[opcode - 0x1000] to opcode * 40 + (base - 0x28000).
    'L_789bae:': (b'((V)0x10e3388ULL)', b'((V)(host_script_cmd_base-0x28000u))', 1),
    'L_78a16f:': (b'((V)0x10e3388ULL)', b'((V)(host_script_cmd_base-0x28000u))', 1),
    **{f'L_{pc:x}:': (b'((V)0x237ULL)', b'((V)(host_script_cmd_count-1u))', 3)
       for pc in (0x789ba0, 0x78a165, 0x78b6c9)},
}
# Group instruction sites by the field of the 40-byte CommandInfo they read.
for _field, _sites in {
    0x00: (0x6f7788, 0x78b6d7, 0x796fea, 0x797181, 0x797511, 0x797544, 0x79755c),
    0x04: (0x78a075, 0x79708a, 0x797156, 0x797529),
    0x08: (0x78a10c,),
    0x0c: (0x796f4d, 0x797134),
    0x10: (0x6f79d8,),
    0x12: (0x7733c0, 0x7733e6, 0x77344c, 0x7734c6, 0x773517, 0x773680, 0x9cae0f),
    0x14: (0x7733f2, 0x773458, 0x773527, 0x7735d6, 0x773690, 0x9cae2b),
    0x20: (0x6f7679, 0x6f79c9),
}.items():
    for _pc in _sites:
        _FO3_STEAM_RELOCS[f'L_{_pc:x}:'] = (
            f'((V)0x{0x110b388 + _field:x}ULL)'.encode(), _off(_field) if _field else _EX_BASE, 1)

_FOSE_PROFILES = {
    FO3_GOG_SHA256: ('FME_FO3_GOG', _FO3_GOG_RELOCS),
    FO3_STEAM_SHA256: ('FME_FO3_STEAM', _FO3_STEAM_RELOCS),
}


def fose_runtime_define(exe_sha256: str):
    """Keep the host address profile paired with the matching translation sites."""
    entry = _FOSE_PROFILES.get((exe_sha256 or '').lower())
    return entry[0] if entry else None


# Keyed by lowercase executable SHA-256 -> {label: (old_literal, replacement, expected_count)}.
# FNV 1.4.0.525 has the same code layout in the GOG and Steam (after Steamless) builds, so both
# share the relocation table; the fail-closed occurrence counts catch any profile/layout drift.
FNV_GOG_SHA256 = '89e7020487e80f20ddc92ea641c4433b2c6839a82f45a076e414d167d11dd0fe'
FNV_STEAM_UNPACKED_SHA256 = '19406942e48724d797300c4ea6be9ac69a32f670b8c35db09279a2258422739f'

_FME_PROFILE = {
    **_FNV_140525_CMDTABLE_RELOCS,
    **_FNV_140525_EVAL_BUFFER_FIXES,
    **_FNV_140525_LOD_LANDSCAPE_FIXES,
}
_LEGACY_PROFILE = dict(_FME_PROFILE, **_FNV_LEGACY_SCRIPT_EXT_HOOKS)
_PROFILES_BY_MODE = {
    'legacy': _LEGACY_PROFILE,
    'fme': _FME_PROFILE,
}

SCRIPT_EXT_PROFILES = {
    FNV_GOG_SHA256: _LEGACY_PROFILE,
    FNV_STEAM_UNPACKED_SHA256: _LEGACY_PROFILE,
}

_EXTERN_DECL = (
    b'#include "rt.h"\n'
    b'extern uint32_t host_script_cmd_base, host_script_cmd_max_opcode, host_script_cmd_count;\n'
    b'extern void host_script_apply_goto(uint32_t runner_ebp);\n'
    b'extern void host_script_apply_goto_main(uint32_t runner_ebp);\n'
    b'extern void host_script_on_game_loaded(void);\n'
)

# mode='fme': hooks.txt bodies call the host shim directly, so only the table globals are needed.
_EXTERN_DECL_FME = (
    b'#include "rt.h"\n'
    b'extern uint32_t host_script_cmd_base, host_script_cmd_max_opcode, host_script_cmd_count;\n'
)

_EXTERN_DECLS = {'legacy': _EXTERN_DECL, 'fme': _EXTERN_DECL_FME, 'fose': _EXTERN_DECL_FME + b'extern void fose_on_load(void);\n'}


def _profile(exe_sha256: str, mode: str = 'legacy'):
    if mode == 'fose':
        entry = _FOSE_PROFILES.get((exe_sha256 or '').lower())
        return entry[1] if entry else None
    if mode not in _EXTERN_DECLS:
        raise ValueError(f'Unknown ScriptCommands patch mode {mode!r}; expected one of {sorted(_EXTERN_DECLS)}')
    if not exe_sha256 or exe_sha256.lower() not in SCRIPT_EXT_PROFILES:
        return None
    return _PROFILES_BY_MODE[mode]


def is_supported(exe_sha256: str, mode: str = 'legacy') -> bool:
    return _profile(exe_sha256, mode) is not None


def expected_labels(exe_sha256: str, mode: str = 'legacy') -> set[str]:
    profile = _profile(exe_sha256, mode)
    return set(profile or ())


def patch_tu(content: bytes, exe_sha256: str, mode: str = 'legacy') -> tuple[bytes, set[str]]:
    """Redirect ScriptCommands table references in matching instruction blocks."""
    profile = _profile(exe_sha256, mode)
    if not profile:
        return content, set()

    # Quick pre-filter so untouched TUs avoid line splitting.
    if not any(spec[0] in content for spec in profile.values()):
        return content, set()

    lines = content.splitlines(keepends=True)
    matched: set[str] = set()
    counts: dict[str, int] = {}
    i = 0
    while i < len(lines):
        line = lines[i]
        if line.startswith(b'L_'):
            label = line.split(b':', 1)[0].decode('ascii', 'ignore') + ':'
            spec = profile.get(label)
            if spec is not None:
                old, new, expected_count = spec[:3]
                expected_occ = spec[3] if len(spec) > 3 else 1
                j = i + 1
                while j < len(lines) and not lines[j].startswith(b'L_') and not lines[j].startswith(b'}'):
                    j += 1
                block = b''.join(lines[i + 1:j])
                actual_count = block.count(old)
                if actual_count != expected_count:
                    raise ValueError(
                        f'ScriptCommands patch mismatch at {label}: expected {expected_count} of {old!r}, got {actual_count}'
                    )
                seen = counts.get(label, 0) + 1
                if seen > expected_occ:
                    raise ValueError(f'Duplicate ScriptCommands patch label {label}')
                counts[label] = seen
                patched_block = block.replace(old, new)
                lines[i + 1:j] = patched_block.splitlines(keepends=True)
                matched.add(label)
                i += 1 + len(patched_block.splitlines())
                continue
        i += 1

    if not matched:
        return content, matched
    for label, seen in counts.items():
        spec = profile[label]
        expected_occ = spec[3] if len(spec) > 3 else 1
        if seen != expected_occ:
            raise ValueError(
                f'ScriptCommands patch count mismatch at {label}: expected {expected_occ} occurrence(s), got {seen}'
            )

    out = b''.join(lines)
    if b'#include "rt.h"\n' not in out:
        raise ValueError('Missing #include "rt.h" in patched translation unit')
    out = out.replace(b'#include "rt.h"\n', _EXTERN_DECLS[mode], 1)
    return out, matched

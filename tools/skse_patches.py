"""Validated Skyrim Classic call sites. Never change the user's game image."""
import json
from pathlib import Path

_META = json.loads((Path(__file__).resolve().parents[1] / 'symbols/skyrim/metadata.json').read_text())
SUPPORTED = {_META['sha256'], _META['sha256_steamless_cli']}

# Hook after the translated call unless the action explicitly precedes it.
CALLS = {
    0x856cdd: (0x856650, 'smithing', False),
    0x84e1cd: (0x84cd40, 'construct', False),
    0x84e5e0: (0x84d560, 'alchemy', False),
    0x84fc93: (0x922ed0, 'alchemy_categories', True),
    0x8d83cb: (0x8f9720, 'papyrus', False),
    0x69c82f: (0x774f20, 'events', False),
    0xa5db78: (0xa5c270, 'flush', False),
    0x8433f9: (0x842140, 'inventory', False),
    0x874329: (0x873d70, 'magic', False),
    0x69d9a7: (0xa60fe0, 'translate', False),
    0x6816b2: (0x679200, 'save', True),
    0x682275: (0x67b720, 'load', True),
    0x8d69a7: (0x8d5df0, 'revert', False),
    0x8d6e16: (0x8d5df0, 'revert', False),
    0x8d6b79: (0x8d3db0, 'restore', False),
    0x8d657a: (0x8d4c40, 'delete', True),
}
# Operand kept in a translator local at the next instruction after CreateObject.
LOCALS = {
    0x85c618: ('MOV ECX,ESI', 'esi'),
    0x85c073: ('PUSH EBP', 'ebp'),
    0x85c346: ('PUSH ESI', 'esi'),
    0x84e4f2: ('MOV EAX,dword ptr [ESI + 0x8]', 'ebx'),
    0xa60d38: ('MOV EDX,dword ptr [EDX + 0x6c]', 'esi'),
}
MAP_WHEEL = 0x89a13c
CATEGORIES = 0x84b50c
EXPECTED = set(CALLS) | set(LOCALS) | {CATEGORIES, MAP_WHEEL}


def patch_tu(data):
    matched = set()
    for site in EXPECTED:
        label = f'L_{site:x}:'.encode()
        start = data.find(label)
        if start < 0:
            continue
        if data.count(label) != 1:
            raise ValueError(f'Duplicate Skyrim site {site:x}')
        end = data.index(b'\nL_', start)
        block = data[start:end]
        if site == MAP_WHEEL:
            instr = b'((V)0x1ULL)'
            replacement = b'((V)!(skse_active && skse_map_wheel))'
        elif site == CATEGORIES:
            instr = b'if(t17c00&1)'
            replacement = b'if((t17c00&1) && !(skse_active && skse_categories))'
        elif site in LOCALS:
            asm, reg = LOCALS[site]
            instr = f'/* {asm} */'.encode()
            replacement = instr + f'\n  if(skse_active)skse_hook(c,0x{site:x},{reg},esp);'.encode()
        else:
            target, _, before = CALLS[site]
            instr = f'g_{target:x}(c);'.encode()
            if site in (0x856cdd, 0x84e1cd, 0x84e5e0):
                # These cdecl SetData callees may clobber stack argument slots; save pre-call.
                pre = f'if(skse_active)skse_hook(c,0x{site:x},0,0);'.encode()
                post = f'if(skse_active)skse_hook(c,0x{site:x},1,0);'.encode()
                replacement = pre + instr + post
            else:
                hook = f'if(skse_active)skse_hook(c,0x{site:x},0,0);'.encode()
                replacement = hook + instr if before else instr + hook
        if block.count(instr) != 1:
            raise ValueError(f'Unexpected Skyrim instruction at {site:x}')
        data = data[:start] + block.replace(instr, replacement) + data[end:]
        matched.add(site)
    if matched:
        header = b'#include "rt.h"\n'
        if not data.startswith(header):
            raise ValueError('Unrecognized Skyrim translation unit header')
        data = (header + b'extern _Atomic int skse_categories, skse_map_wheel;\nextern int skse_active;\nextern void skse_hook(CPU*,uint32_t,uint32_t,uint32_t);\n'
                + data[len(header):])
    return data, matched

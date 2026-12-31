"""Whole-program liveness for the cached x86 register file."""
from collections import deque

GPR_MASK = 0xFF
FLAG_MASK = 0x7F << 8
ST_MASK = 0xFF << 15
ALL_MASK = (1 << 23) - 1

GPR_BITS = {4 * i: 1 << i for i in range(8)}
FLAG_BITS = {off: 1 << (8 + i) for i, off in enumerate(
    (512, 514, 516, 518, 519, 522, 523))}
ST_BITS = {4352 + 16 * i: 1 << (15 + i) for i in range(8)}

SUPPORTED_OPS = {
    "COPY", "LOAD", "STORE", "INT_ADD", "INT_SUB", "INT_MULT", "INT_AND", "INT_OR", "INT_XOR",
    "BOOL_AND", "BOOL_OR", "BOOL_XOR", "INT_EQUAL", "INT_NOTEQUAL", "INT_LESS", "INT_LESSEQUAL",
    "INT_SLESS", "INT_SLESSEQUAL", "INT_NEGATE", "INT_2COMP", "BOOL_NEGATE", "INT_ZEXT", "INT_SEXT",
    "INT_LEFT", "INT_RIGHT", "INT_SRIGHT", "INT_CARRY", "INT_SCARRY", "INT_SBORROW", "INT_DIV",
    "INT_REM", "INT_SDIV", "INT_SREM", "POPCOUNT", "SUBPIECE", "PIECE", "FLOAT_ADD", "FLOAT_SUB",
    "FLOAT_MULT", "FLOAT_DIV", "FLOAT_EQUAL", "FLOAT_NOTEQUAL", "FLOAT_LESS", "FLOAT_LESSEQUAL",
    "FLOAT_NAN", "FLOAT_NEG", "FLOAT_ABS", "FLOAT_SQRT", "INT2FLOAT", "FLOAT2FLOAT", "TRUNC",
    "ROUND", "FLOAT_CEIL", "FLOAT_FLOOR", "BRANCH", "CBRANCH", "BRANCHIND", "CALL", "CALLIND",
    "RETURN", "CALLOTHER",
}
SUPPORTED_USEROPS = {
    "LOCK", "UNLOCK", "rdtsc", "xinuse", "movmskps", "minps", "maxps", "divps", "rsqrtps",
    "rcpps", "rsqrtss", "sqrtps", "paddusw", "pshufb", "pshuflw", "pshufhw", "psllw", "packssdw",
    "fsin", "fcos", "fptan", "fpatan", "fscale", "log2", "f2xm1",
}


def _cache_bit(v, no_st):
    if not v or len(v) < 3 or v[0] != "register":
        return 0
    _, off, size = v[:3]
    if off < 32 and size > 0 and (off & 3) + size <= 4:
        return GPR_BITS[off & ~3]
    if off in FLAG_BITS and size == 1:
        return FLAG_BITS[off]
    if not no_st and size == 10 and off in ST_BITS:
        return ST_BITS[off]
    return 0


def _varnode_supported(v):
    if not v:
        return True
    if v[0] not in ("const", "register", "unique", "ram"):
        return False
    if v[0] != "register":
        return True
    _, off, size = v[:3]
    if size <= 0:
        return False
    if off < 32 and (off & 3) + size > 4:
        return False
    if off < 1024 and size <= 4 and off in FLAG_BITS and size != 1:
        return False
    return True


def _callother_supported(name, out, args):
    if name in ("LOCK", "UNLOCK"):
        return True
    if name in ("rdtsc", "xinuse"):
        return out is not None
    arity = {
        "movmskps": 1, "rsqrtps": 1, "rcpps": 1, "rsqrtss": 1, "sqrtps": 1,
        "minps": 2, "maxps": 2, "divps": 2, "paddusw": 2,
        "pshufb": 2, "psllw": 2, "packssdw": 2, "pshuflw": 3, "pshufhw": 3,
        "fsin": 1, "fcos": 1, "fptan": 1, "fpatan": 2, "fscale": 2, "log2": 1,
        "f2xm1": 1,
    }.get(name)
    if out is None or arity is None or len(args) < arity:
        return False
    if name in ("pshufb", "psllw", "packssdw") and out[2] not in (8, 16):
        return False
    return True


def summarize_regs(fn, userops=(), hook_addrs=(), no_st=False):
    """Return instruction use/def summaries, CFG edges, and emit supportability."""
    userops = userops or ()
    hooks = set(hook_addrs or ())
    insns = sorted(fn.get("insns", ()), key=lambda i: i["a"])
    addrs = {i["a"] for i in insns}
    indexes = {a: i for i, a in enumerate(sorted(addrs))}
    rows = []
    opaque = not insns or fn.get("entry") not in addrs
    if hooks or any("GS:" in i.get("m", "") for i in insns):
        opaque = True

    for insn in insns:
        ops = insn.get("ops", ())
        use = may_def = must_def = 0
        kind, target = "plain", None
        tails = []
        has_ret = has_div_trap = has_opaque_tail = False
        intra_branch = has_opaque_call = has_calli = has_avx_trap = False
        mnemonic = insn.get("m", "").upper()
        first = mnemonic.split()[0] if mnemonic else ""
        special_override = False
        if first == "CPUID":
            kind, use, may_def, must_def = "opaque_call", ALL_MASK, ALL_MASK, 0
            last = "COPY"
            special_override = True
        elif first == "FXAM":
            use = ST_BITS[4352] if not no_st else ST_MASK
            last = "COPY"
            special_override = True
        elif first in ("FPREM", "FPREM1"):
            use = (ST_BITS[4352] | ST_BITS[4368]) if not no_st else ST_MASK
            may_def = ST_BITS[4352] if not no_st else ST_MASK
            must_def = ST_BITS[4352] if not no_st else 0
            last = "COPY"
            special_override = True
        elif first == "INT3" or mnemonic == "INT 0X29":
            kind = "trap"
            last = "RETURN"
            special_override = True
        else:
            last = ops[-1][0] if ops else None

        if not special_override:
            for op_idx, (opc, out, inputs) in enumerate(ops):
                if opc not in SUPPORTED_OPS:
                    opaque = True
                if opc == "CALLOTHER":
                    try:
                        uop = userops[inputs[0][1]]
                    except (IndexError, TypeError):
                        uop = None
                    if not isinstance(uop, str):
                        opaque = True
                    elif "_avx512" in uop or "_avx2" in uop or uop == "pcmpistri":
                        has_avx_trap = True
                    elif uop not in SUPPORTED_USEROPS or not _callother_supported(uop, out, inputs[1:]):
                        opaque = True

                for v in inputs:
                    if not _varnode_supported(v):
                        opaque = True
                    bit = _cache_bit(v, no_st)
                    if bit:
                        use |= bit & ~must_def
                    elif no_st and v and v[0] == "register" and 4352 <= v[1] < 4480:
                        use |= ST_MASK
                        may_def |= ST_MASK

                if out:
                    if not _varnode_supported(out):
                        opaque = True
                    bit = _cache_bit(out, no_st)
                    may_def |= bit
                    if bit and out[0] == "register":
                        off, size = out[1], out[2]
                        full = ((off < 32 and off % 4 == 0 and size == 4)
                                or (off in FLAG_BITS and size == 1)
                                or (off in ST_BITS and size == 10))
                        if full:
                            must_def |= bit
                        elif off < 32:
                            use |= bit & ~must_def
                    elif no_st and out[0] == "register" and 4352 <= out[1] < 4480:
                        may_def |= ST_MASK
                        use |= ST_MASK

                if opc in ("INT_DIV", "INT_REM", "INT_SDIV", "INT_SREM"):
                    has_div_trap = True
                if opc in ("BRANCH", "CBRANCH") and inputs and inputs[0][0] == "const":
                    intra_branch = True
                if opc == "CALL":
                    target = inputs[0][1] if inputs else None
                    if op_idx != len(ops) - 1:
                        has_opaque_call = True
                    else:
                        kind = "call"
                elif opc == "CALLIND":
                    if op_idx != len(ops) - 1:
                        has_opaque_call = True
                    else:
                        has_calli = True
                elif opc == "RETURN":
                    kind, has_ret = "ret", True
                elif opc == "BRANCHIND":
                    has_opaque_tail = True

            if has_opaque_call:
                kind = "opaque_call"
            elif has_calli:
                kind = "calli"
            if has_avx_trap:
                kind = "trap"
            if intra_branch:
                must_def = 0

        succ = []
        if not special_override:
            for opc, _, inputs in ops:
                if opc in ("BRANCH", "CBRANCH") and inputs and inputs[0][0] == "ram":
                    target_addr = inputs[0][1]
                    if target_addr in indexes:
                        succ.append(indexes[target_addr])
                    else:
                        tails.append(target_addr)
                elif opc == "BRANCHIND":
                    succ.extend(indexes[t] for t in insn.get("targets", ()) if t in indexes)
        nxt = insn["a"] + insn.get("len", 0)
        if last not in ("BRANCH", "RETURN", "BRANCHIND") and nxt in indexes:
            succ.append(indexes[nxt])
        elif last not in ("BRANCH", "RETURN", "BRANCHIND") and nxt not in indexes:
            tails.append(nxt)

        if kind == "trap":
            succ, tails = [], []
        rows.append({
            "addr": insn["a"], "use": use, "may_def": may_def, "must_def": must_def,
            "kind": kind, "target": target, "succ": tuple(dict.fromkeys(succ)),
            "tails": tuple(dict.fromkeys(tails)), "has_ret": has_ret,
            "has_div_trap": has_div_trap, "has_opaque_tail": has_opaque_tail,
        })

    if opaque:
        for row in rows:
            row["use"] = ALL_MASK
            row["may_def"] = ALL_MASK
            row["must_def"] = 0
    return {
        "entry": fn.get("entry"), "rows": rows, "opaque": opaque, "no_st": no_st,
        "entries": tuple(sorted({fn.get("entry")} | hooks.intersection(addrs))),
    }


def analyze_program(functions, entries=None):
    """Compute conservative interprocedural summaries and per-instruction local plans."""
    entries = dict(entries or {})
    for entry in functions:
        entries.setdefault(entry, entry)
    owner_entries = {}
    for entry, owner in entries.items():
        owner_entries.setdefault(owner, []).append(entry)

    local_write = {}
    local_defs = {}
    may_write = {}
    for owner, summary in functions.items():
        effect = 0
        opaque_effect = summary["opaque"]
        for row in summary["rows"]:
            effect |= row["may_def"]
            if row["kind"] in ("calli", "opaque_call") or row["has_opaque_tail"]:
                opaque_effect = True
        local_defs[owner] = effect
        local_write[owner] = ALL_MASK if opaque_effect else effect
        may_write[owner] = local_write[owner]

    row_index = {owner: {row["addr"]: i for i, row in enumerate(s["rows"])}
                 for owner, s in functions.items()}

    def target_owner(target):
        owner = entries.get(target)
        if owner is None or owner not in functions or target not in row_index[owner]:
            return None
        return owner

    def target_live(target, live_in):
        owner = target_owner(target)
        if owner is None or functions[owner]["opaque"]:
            return ALL_MASK
        return live_in.get(target, ALL_MASK)

    def target_write(target):
        owner = target_owner(target)
        if owner is None or functions[owner]["opaque"]:
            return ALL_MASK
        return may_write.get(owner, ALL_MASK)

    reverse_calls = {owner: set() for owner in functions}
    for caller, summary in functions.items():
        for row in summary["rows"]:
            targets = ([row["target"]] if row["kind"] == "call" else []) + list(row["tails"])
            for target in targets:
                callee = target_owner(target)
                if callee in reverse_calls:
                    reverse_calls[callee].add(caller)
    work = deque(functions)
    queued = set(work)
    while work:
        owner = work.popleft()
        queued.discard(owner)
        effect = local_write[owner]
        for row in functions[owner]["rows"]:
            targets = ([row["target"]] if row["kind"] == "call" else []) + list(row["tails"])
            for target in targets:
                effect |= target_write(target)
        if effect != may_write[owner]:
            may_write[owner] = effect
            for caller in reverse_calls[owner]:
                if caller not in queued:
                    work.append(caller)
                    queued.add(caller)

    live_in = {entry: (ALL_MASK if functions.get(owner, {}).get("opaque") else 0)
               for entry, owner in entries.items()}
    live_rows = {owner: [0] * len(s["rows"]) for owner, s in functions.items()}
    preds = {}
    for owner, summary in functions.items():
        pred = [[] for _ in summary["rows"]]
        for k, row in enumerate(summary["rows"]):
            for j in row["succ"]:
                pred[j].append(k)
        preds[owner] = pred
    owner_work = deque(functions)
    owner_queued = set(owner_work)
    while owner_work:
        owner = owner_work.popleft()
        owner_queued.discard(owner)
        summary = functions[owner]
        rows, live = summary["rows"], live_rows[owner]
        if summary["opaque"]:
            new_entries = owner_entries.get(owner, ())
            changed_entry = False
            for entry in new_entries:
                if live_in.get(entry) != ALL_MASK:
                    live_in[entry] = ALL_MASK
                    changed_entry = True
            if changed_entry:
                for caller in reverse_calls.get(owner, ()):
                    if caller not in owner_queued:
                        owner_work.append(caller)
                        owner_queued.add(caller)
            continue
        local_queue = deque(range(len(rows)))
        local_queued = set(local_queue)
        while local_queue:
            k = local_queue.popleft()
            local_queued.discard(k)
            row = rows[k]
            out = 0
            for j in row["succ"]:
                out |= live[j]
            for target in row["tails"]:
                out |= target_live(target, live_in)
            kind = row["kind"]
            if kind in ("trap", "opaque_call", "calli") or row["has_opaque_tail"]:
                value = ALL_MASK
            elif kind == "ret":
                value = row["use"]
            else:
                if kind == "call":
                    out |= target_live(row["target"], live_in)
                value = row["use"] | (out & ~row["must_def"])
            if value != live[k]:
                live[k] = value
                for p in preds[owner][k]:
                    if p not in local_queued:
                        local_queue.append(p)
                        local_queued.add(p)
        changed_entry = False
        for entry in owner_entries.get(owner, ()):
            index = row_index[owner].get(entry)
            value = ALL_MASK if index is None else live[index]
            if live_in.get(entry) != value:
                live_in[entry] = value
                changed_entry = True
        if changed_entry:
            for caller in reverse_calls.get(owner, ()):
                if caller not in owner_queued:
                    owner_work.append(caller)
                    owner_queued.add(caller)

    result = {}
    for owner, summary in functions.items():
        rows = summary["rows"]
        n = len(rows)
        lfm_in = [0] * n
        lfm_after = [0] * n
        queue = deque(range(n))
        queued = set(queue)
        while queue:
            k = queue.popleft()
            queued.discard(k)
            row = rows[k]
            after = 0
            for j in row["succ"]:
                after |= lfm_in[j]
            kind = row["kind"]
            if row["tails"] or row["has_opaque_tail"] or kind in ("ret", "trap"):
                after |= ALL_MASK
            lfm_after[k] = after
            if kind == "call":
                before = row["use"] | target_live(row["target"], live_in) | (after & ~row["must_def"])
            elif kind in ("calli", "opaque_call"):
                before = ALL_MASK
            else:
                before = row["use"] | (after & ~row["must_def"])
            if before != lfm_in[k]:
                lfm_in[k] = before
                for p in preds[owner][k]:
                    if p not in queued:
                        queue.append(p)
                        queued.add(p)

        dirty_in = [0] * n
        entries_here = [row_index[owner][entry] for entry in owner_entries.get(owner, ())
                        if entry in row_index[owner]]
        queue = deque(entries_here)
        queued = set(queue)
        reached = set(entries_here)
        save_masks = [0] * n
        exit_save = [0] * n
        while queue:
            k = queue.popleft()
            queued.discard(k)
            row = rows[k]
            dirty = dirty_in[k] | row["may_def"]
            kind = row["kind"]
            if kind == "call":
                read = target_live(row["target"], live_in)
                write = target_write(row["target"])
                save = dirty & (read | (write & lfm_after[k]))
                save_masks[k] = save
                after = dirty & ~(save | write)
            elif kind in ("calli", "opaque_call"):
                save_masks[k] = dirty
                after = 0
            else:
                after = dirty
            if row["tails"] or row["has_opaque_tail"] or kind in ("ret", "trap"):
                exit_save[k] = after
            for j in row["succ"]:
                merged = dirty_in[j] | after
                if j not in reached or merged != dirty_in[j]:
                    dirty_in[j] = merged
                    reached.add(j)
                    if j not in queued:
                        queue.append(j)
                        queued.add(j)

        nl_in = [0] * n
        load_masks = [0] * n
        queue = deque(range(n))
        queued = set(queue)
        while queue:
            k = queue.popleft()
            queued.discard(k)
            row = rows[k]
            after = 0
            for j in row["succ"]:
                after |= nl_in[j]
            kind = row["kind"]
            if kind == "call":
                write = target_write(row["target"])
                after_with_exit = after | exit_save[k]
                load_masks[k] = after_with_exit & write
                before = (after_with_exit & ~load_masks[k]) | save_masks[k]
            elif kind in ("calli", "opaque_call"):
                after_with_exit = after | exit_save[k]
                load_masks[k] = after_with_exit
                before = save_masks[k]
            else:
                before = after | exit_save[k]
            if row["has_div_trap"]:
                before |= local_defs[owner]
            value = row["use"] | (before & ~row["must_def"])
            if value != nl_in[k]:
                nl_in[k] = value
                for p in preds[owner][k]:
                    if p not in queued:
                        queue.append(p)
                        queued.add(p)

        sites = {}
        for k, row in enumerate(rows):
            if (row["kind"] in ("call", "calli", "opaque_call") or row["tails"]
                    or row["has_opaque_tail"] or row["kind"] in ("ret", "trap")):
                sites[row["addr"]] = {
                    "save": save_masks[k] if row["kind"] in ("call", "calli", "opaque_call") else exit_save[k],
                    "tail_save": exit_save[k],
                    "load": load_masks[k],
                    "lfm_after": lfm_after[k],
                    "call": (row["kind"] in ("call", "calli", "opaque_call")
                             or bool(row["tails"]) or row["has_opaque_tail"]),
                }
        entries_for_owner = owner_entries.get(owner, ())
        entry_load = 0
        for entry in entries_for_owner:
            index = row_index[owner].get(entry)
            if index is not None:
                entry_load |= nl_in[index]
        result[owner] = {
            "opaque": summary["opaque"], "rows": rows, "may_write": may_write[owner],
            "entry_live_in": {entry: live_in.get(entry, ALL_MASK) for entry in entries_for_owner},
            "live_in": live_rows[owner], "live_for_mem": lfm_in, "may_dirty": dirty_in,
            "need_local": nl_in, "entry_load_mask": entry_load, "sites": sites,
            "local_write": local_defs[owner],
        }
    return result


summarize = summarize_regs
analyze = analyze_program

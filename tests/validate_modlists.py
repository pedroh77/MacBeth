#!/usr/bin/env python3
"""Validate community-curated modlists under modlists/.

Checks:
- modlists/index.json schema, required fields, unique IDs, valid gameDir/status
- Every referenced .macbethlist.json and README.md exists inside modlists/
- Every .macbethlist.json conforms to FNVModlistIO v1 (format="macbeth-modlist")
- No leaked local machine paths (/Users/, /home/, C:\\) in exported manifests
- No forbidden binary/asset files (.esp, .bsa, .zip, .dll, etc.) committed under modlists/

Run `python3 tests/validate_modlists.py` to validate the repository catalog, or
`python3 tests/validate_modlists.py --self-test` to exercise all validation rules.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MODLISTS_DIR = ROOT / "modlists"

VALID_GAME_DIRS = {
    "FalloutNV": "falloutnv",
    "Fallout3": "fallout3",
    "Skyrim": "skyrim",
    "Oblivion": "oblivion",
}
VALID_STATUSES = {"active", "archived"}
FORBIDDEN_EXTENSIONS = {
    ".esp", ".esm", ".esl", ".bsa", ".ba2",
    ".zip", ".7z", ".rar", ".tar", ".gz", ".xz",
    ".dll", ".exe", ".asi", ".dylib",
    ".dds", ".nif", ".pex", ".mpi", ".fomod", ".wabbajack",
}
LOCAL_PATH_RE = re.compile(r"(/Users/|/home/|[A-Za-z]:\\)", re.IGNORECASE)
SLUG_ID_RE = re.compile(r"^[a-z0-9]+/[a-z0-9][a-z0-9._-]*$")
SHA256_RE = re.compile(r"^[0-9a-f]{64}$")


def validate_directory(modlists_dir: Path) -> tuple[list[str], list[str], int]:
    errors: list[str] = []
    warnings: list[str] = []

    if not modlists_dir.is_dir():
        return [f"Missing directory: {modlists_dir}"], warnings, 0

    # 1. Forbid binary / mod asset files anywhere under modlists/
    for p in sorted(modlists_dir.rglob("*")):
        if p.is_file() and p.suffix.lower() in FORBIDDEN_EXTENSIONS:
            rel = p.relative_to(modlists_dir)
            errors.append(f"Forbidden binary/asset file in modlists/: {rel}")

    index_path = modlists_dir / "index.json"
    if not index_path.is_file():
        errors.append("Missing modlists/index.json")
        return errors, warnings, 0

    try:
        catalog = json.loads(index_path.read_text(encoding="utf-8"))
    except Exception as exc:
        errors.append(f"Invalid JSON in modlists/index.json: {exc}")
        return errors, warnings, 0

    if not isinstance(catalog, dict):
        errors.append("modlists/index.json root must be a JSON object")
        return errors, warnings, 0

    if catalog.get("format") != "macbeth-modlist-catalog":
        errors.append(
            f"index.json format must be 'macbeth-modlist-catalog' (got {catalog.get('format')!r})"
        )
    if catalog.get("version") != 1:
        errors.append(f"index.json version must be 1 (got {catalog.get('version')!r})")

    entries = catalog.get("modlists")
    if not isinstance(entries, list):
        errors.append("index.json 'modlists' must be a list")
        return errors, warnings, 0

    seen_ids: set[str] = set()
    referenced_lists: set[Path] = set()

    for idx, entry in enumerate(entries):
        tag = f"index.json[{idx}]"
        if not isinstance(entry, dict):
            errors.append(f"{tag}: entry must be an object")
            continue

        entry_id = entry.get("id", "")
        if not isinstance(entry_id, str) or not SLUG_ID_RE.match(entry_id):
            errors.append(f"{tag}: 'id' must match '<game>/<slug>' (got {entry_id!r})")
        elif entry_id in seen_ids:
            errors.append(f"{tag}: duplicate id {entry_id!r}")
        else:
            seen_ids.add(entry_id)

        game_dir = entry.get("gameDir", "")
        if game_dir not in VALID_GAME_DIRS:
            errors.append(
                f"{tag}: invalid gameDir {game_dir!r} (expected one of {sorted(VALID_GAME_DIRS)})"
            )
        else:
            expected_prefix = VALID_GAME_DIRS[game_dir] + "/"
            if isinstance(entry_id, str) and not entry_id.startswith(expected_prefix):
                errors.append(f"{tag}: id {entry_id!r} must start with {expected_prefix!r}")

        for req in ("title", "author", "version", "updatedAt", "summary", "listPath", "readmePath"):
            val = entry.get(req)
            if not isinstance(val, str) or not val.strip():
                errors.append(f"{tag}: missing or empty string field '{req}'")

        status = entry.get("status", "")
        if status not in VALID_STATUSES:
            errors.append(f"{tag}: status must be one of {sorted(VALID_STATUSES)} (got {status!r})")

        for list_field in ("tags", "prerequisites"):
            val = entry.get(list_field)
            if not isinstance(val, list) or not all(isinstance(x, str) and x.strip() for x in val):
                errors.append(f"{tag}: '{list_field}' must be a list of non-empty strings")

        support_url = entry.get("supportUrl")
        if support_url is not None and (
            not isinstance(support_url, str)
            or not (support_url.startswith("https://") or support_url.startswith("http://"))
        ):
            errors.append(f"{tag}: 'supportUrl' must be an http(s) URL")

        list_rel = entry.get("listPath", "")
        readme_rel = entry.get("readmePath", "")
        list_file = (modlists_dir / list_rel).resolve() if isinstance(list_rel, str) and list_rel else None
        readme_file = (modlists_dir / readme_rel).resolve() if isinstance(readme_rel, str) and readme_rel else None

        if readme_file is None or not readme_file.is_file() or modlists_dir.resolve() not in readme_file.parents:
            errors.append(f"{tag}: readmePath does not exist inside modlists/: {readme_rel!r}")

        if list_file is None or not list_file.is_file() or modlists_dir.resolve() not in list_file.parents:
            errors.append(f"{tag}: listPath does not exist inside modlists/: {list_rel!r}")
            continue

        referenced_lists.add(list_file)
        if not list_file.name.endswith(".macbethlist.json"):
            errors.append(f"{tag}: listPath must end with '.macbethlist.json' (got {list_rel!r})")

        # Validate the .macbethlist.json manifest itself
        try:
            doc = json.loads(list_file.read_text(encoding="utf-8"))
        except Exception as exc:
            errors.append(f"{list_rel}: invalid JSON: {exc}")
            continue

        if not isinstance(doc, dict):
            errors.append(f"{list_rel}: root must be an object")
            continue

        if doc.get("format") != "macbeth-modlist":
            errors.append(f"{list_rel}: format must be 'macbeth-modlist' (got {doc.get('format')!r})")
        if doc.get("version") != 1:
            errors.append(f"{list_rel}: version must be 1 (got {doc.get('version')!r})")
        if game_dir in VALID_GAME_DIRS and doc.get("gameDir") != game_dir:
            errors.append(
                f"{list_rel}: gameDir {doc.get('gameDir')!r} does not match index.json {game_dir!r}"
            )

        reshade = doc.get("reshadePreset", "")
        if isinstance(reshade, str) and LOCAL_PATH_RE.search(reshade):
            errors.append(f"{list_rel}: reshadePreset contains a local machine path ({reshade!r})")

        mods = doc.get("mods")
        plugins = doc.get("plugins")
        if not isinstance(mods, list):
            errors.append(f"{list_rel}: 'mods' must be a list")
            continue
        if not isinstance(plugins, list) or not all(isinstance(p, str) for p in plugins):
            errors.append(f"{list_rel}: 'plugins' must be a list of strings")

        declared_count = entry.get("modCount")
        if isinstance(declared_count, int) and declared_count != len(mods):
            errors.append(
                f"{tag}: modCount ({declared_count}) does not match {list_rel} ({len(mods)})"
            )

        no_nexus = 0
        x86_dlls = 0
        for midx, mod in enumerate(mods):
            if not isinstance(mod, dict):
                errors.append(f"{list_rel}: mods[{midx}] must be an object")
                continue
            for field in ("identifier", "name"):
                if not isinstance(mod.get(field), str) or not mod.get(field).strip():
                    errors.append(f"{list_rel}: mods[{midx}] missing '{field}'")
            for k, v in mod.items():
                if isinstance(v, str) and LOCAL_PATH_RE.search(v):
                    errors.append(
                        f"{list_rel}: mods[{midx}].{k} contains a local machine path ({v!r})"
                    )
            sha = mod.get("archiveSha256", "")
            if sha and (not isinstance(sha, str) or not SHA256_RE.match(sha)):
                errors.append(f"{list_rel}: mods[{midx}].archiveSha256 is not a 64-char lowercase hex SHA-256")
            if not isinstance(mod.get("nexusModId", 0), int) or mod.get("nexusModId", 0) <= 0:
                no_nexus += 1
            if mod.get("hasX86Dll") is True:
                x86_dlls += 1

        if no_nexus:
            warnings.append(f"{list_rel}: {no_nexus} mod(s) have no nexusModId (manual/non-Nexus step)")
        if x86_dlls:
            warnings.append(f"{list_rel}: {x86_dlls} mod(s) flagged hasX86Dll=true")

    # Check for orphan .macbethlist.json files not listed in index.json
    for p in sorted(modlists_dir.rglob("*.macbethlist.json")):
        if p.resolve() not in referenced_lists:
            errors.append(f"Unregistered modlist file not in index.json: {p.relative_to(modlists_dir)}")

    return errors, warnings, len(entries)


def run_self_test() -> int:
    with tempfile.TemporaryDirectory(prefix="macbeth_modlists_test_") as td:
        base = Path(td)

        # 1. Valid catalog + modlist passes
        (base / "falloutnv" / "sample").mkdir(parents=True)
        (base / "falloutnv" / "sample" / "README.md").write_text("# Sample\n", encoding="utf-8")
        (base / "falloutnv" / "sample" / "list.macbethlist.json").write_text(
            json.dumps({
                "format": "macbeth-modlist",
                "version": 1,
                "gameDir": "FalloutNV",
                "profileName": "TTW",
                "exportedAt": "2027-01-01T00:00:00Z",
                "archiveInvalidation": True,
                "mods": [
                    {
                        "identifier": "stewie",
                        "name": "Stewie Tweaks",
                        "enabled": True,
                        "archive": "Stewie.zip",
                        "archiveSha256": "a" * 64,
                        "nexusModId": 66347,
                        "nexusFileId": 1000123,
                    }
                ],
                "plugins": ["FalloutNV.esm"],
            }),
            encoding="utf-8",
        )
        (base / "index.json").write_text(
            json.dumps({
                "format": "macbeth-modlist-catalog",
                "version": 1,
                "modlists": [
                    {
                        "id": "falloutnv/sample",
                        "gameDir": "FalloutNV",
                        "title": "Sample TTW",
                        "author": "Tester",
                        "version": "1.0.0",
                        "updatedAt": "2027-01-01",
                        "status": "active",
                        "summary": "Sample list.",
                        "tags": ["TTW"],
                        "prerequisites": ["TTW"],
                        "modCount": 1,
                        "listPath": "falloutnv/sample/list.macbethlist.json",
                        "readmePath": "falloutnv/sample/README.md",
                    }
                ],
            }),
            encoding="utf-8",
        )
        errs, warns, count = validate_directory(base)
        assert not errs and not warns and count == 1, f"Expected clean pass: {errs=} {warns=}"

        # 2. Local path leak is caught
        bad_doc = json.loads((base / "falloutnv" / "sample" / "list.macbethlist.json").read_text())
        bad_doc["reshadePreset"] = "/Users/alice/Desktop/my.ini"
        (base / "falloutnv" / "sample" / "list.macbethlist.json").write_text(json.dumps(bad_doc))
        errs, _, _ = validate_directory(base)
        assert any("local machine path" in e for e in errs), f"Expected local path error: {errs}"

        # 3. Forbidden binary file is caught
        (base / "falloutnv" / "sample" / "patch.esp").write_bytes(b"TES4")
        errs, _, _ = validate_directory(base)
        assert any("Forbidden binary/asset file" in e for e in errs), f"Expected binary error: {errs}"

    print("PASS: validate_modlists self-test (3/3 cases)")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dir", type=Path, default=MODLISTS_DIR, help="Path to modlists/ directory")
    ap.add_argument("--self-test", action="store_true", help="Run validator self-tests")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    errors, warnings, count = validate_directory(args.dir)
    for w in warnings:
        print(f"WARN: {w}", file=sys.stderr)
    for e in errors:
        print(f"ERROR: {e}", file=sys.stderr)
    if errors:
        print(f"FAIL: {len(errors)} error(s) in {args.dir}", file=sys.stderr)
        return 1
    print(f"PASS: validated {args.dir} ({count} curated modlist(s), {len(warnings)} warning(s))")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

"""Regression test for the FME submodule sync decision in quick-install.sh."""
import json
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "quick-install.sh"

text = SCRIPT.read_text()
marker = "\tFME_NEEDS_SUBMODULE_SYNC=no"
assert text.count(marker) == 1, "expected one FME_NEEDS_SUBMODULE_SYNC initializer"
pos = text.index(marker)
start = text.rfind("\nif ", 0, pos) + 1
end = text.index("; then", start)
assert start >= 1 and end > start
condition = text[start + len("if "):end]

gog = json.loads((ROOT / "symbols/fallout3/metadata.json").read_text())["sha256"]
steam = json.loads((ROOT / "symbols/fallout3-steam/metadata.json").read_text())["sha256"]
unknown = "0" * 64

cases = (
    ("fallout3", "no", gog, "yes"),
    ("fallout3", "no", steam, "yes"),
    ("fallout3", "no", unknown, "no"),
    ("fnv", "no", unknown, "yes"),
    ("fnv", "yes", unknown, "no"),
    ("skyrim", "no", steam, "no"),
)

for game, legacy, sha, expected in cases:
    env = dict(os.environ)
    env.update(
        GAME_ID=game,
        LEGACY_SCRIPT_EXT=legacy,
        ACTUAL_SHA=sha,
        F3_GOG_EXE_SHA256=gog,
        F3_STEAM_EXE_SHA256=steam,
    )
    probe = f"if {condition}; then printf yes; else printf no; fi"
    result = subprocess.run(
        ["/bin/bash", "-c", probe],
        env=env,
        check=True,
        capture_output=True,
        text=True,
    )
    assert result.stdout == expected, (
        f"game={game} legacy={legacy} sha={sha}: "
        f"expected {expected}, got {result.stdout!r}"
    )

print("FOSE installer submodule decision passed")

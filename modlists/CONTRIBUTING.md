# Contributing a Community Modlist to MacBeth

Community-curated `.macbethlist.json` modlists live in this directory so MacBeth users can browse, import, and batch-download tested Apple Silicon setups directly from the Mod Manager.

## Rules & Scope

- **Manifests only — no mod binaries or assets.** Pull requests may only add text files (`.macbethlist.json` and `README.md`). Never commit `.esp`, `.esm`, `.bsa`, `.zip`, `.7z`, `.rar`, `.dll`, `.dds`, `.nif`, `.pex`, `.mpi`, or any third-party mod or game files.
- **Keep TTW and game files as prerequisites.** For Tale of Two Wastelands (TTW) lists, users must install TTW themselves via MacBeth's `.mpi` installer using their own legal copies of Fallout 3 and Fallout: New Vegas.
- **Host your own patches and configs separately.** Package only files you authored yourself (compatibility ESPs, INI tweaks like `nvse_stewie_tweaks.ini`, `Data/Config/` overrides, etc.) as a standard `Data/`-relative archive on Nexus Mods (recommended) or GitHub Releases. If you host it on Nexus Mods and install it via `nxm://` before exporting, it gets a Nexus mod/file ID and downloads automatically in MacBeth's batch queue alongside the rest of the list.
- **No personal machine paths.** Make sure fields like `reshadePreset` use a bare filename (or are omitted) rather than a `/Users/...` path.
- **Maintenance, archiving & adoption.** Lists are community-maintained rather than supported by MacBeth's core maintainers. If a list becomes outdated (for example, a Nexus file is removed or updated and breaks hashes) and is reported in an issue, it will simply be marked `"status": "archived"`. Anyone in the community is welcome to adopt an archived list by submitting an updated `.macbethlist.json` or Pull Request to return it to `"active"`.

## Directory Layout

Place each modlist under its lowercase game directory (`falloutnv`, `fallout3`, `skyrim`, or `oblivion`):

```text
modlists/
├── index.json
└── falloutnv/
    └── <your-list-slug>/
        ├── list.macbethlist.json
        └── README.md
```

### Required `README.md` Sections

Keep the README concise and practical:
1. **Overview & target hardware** (e.g., Vanilla+ TTW, tested on M1 MacBook Air).
2. **Prerequisites** (required DLCs, TTW, NVSE/FOSE/SKSE mode, etc.).
3. **Recommended launcher & INI settings** (Render Scale, Frame Generation, per-profile `FalloutCustom.ini` / `Skyrim.ini` tweaks, since `.macbethlist.json` v1 does not embed game INIs).
4. **Manual / non-Nexus steps** (if any mod in the list has no Nexus ID).
5. **Support & credits** (link to your Nexus page, GitHub repo, or issue tracker for list-specific questions).

## Registering in `modlists/index.json`

Add an entry to the `"modlists"` array in `modlists/index.json`:

```json
{
  "id": "falloutnv/vanilla-plus-ttw",
  "gameDir": "FalloutNV",
  "title": "Vanilla+ TTW for MacBeth",
  "author": "YourHandle",
  "version": "1.0.0",
  "updatedAt": "2027-01-01",
  "status": "active",
  "summary": "Lightweight Vanilla+ Tale of Two Wastelands setup tuned for Apple Silicon.",
  "tags": ["TTW", "Vanilla+", "Performance"],
  "prerequisites": ["TTW", "NVSE mode"],
  "modCount": 42,
  "listPath": "falloutnv/vanilla-plus-ttw/list.macbethlist.json",
  "readmePath": "falloutnv/vanilla-plus-ttw/README.md",
  "supportUrl": "https://www.nexusmods.com/newvegas/mods/12345"
}
```

Valid `gameDir` values: `"FalloutNV"`, `"Fallout3"`, `"Skyrim"`, `"Oblivion"`.
Valid `status` values: `"active"`, `"archived"`.

## Exporting & Validating Before Opening a PR

1. In MacBeth, open **Mods… → Profiles → Export Modlist (.macbethlist)…** from your tested profile.
2. Save it as `modlists/<game>/<slug>/list.macbethlist.json` and write `modlists/<game>/<slug>/README.md`.
3. Add your catalog entry to `modlists/index.json`.
4. Run the validator from the repository root:

```bash
python3 tests/validate_modlists.py
```

5. Open a Pull Request once validation passes cleanly.

### Don't use Git?

You don't need to open a Pull Request to contribute. Just export your `.macbethlist.json` from MacBeth and send it along with a short text file or message covering your prerequisites, INI/launcher settings, and credits (via GitHub Issue or DM), and we can validate and commit it for you under `modlists/`.

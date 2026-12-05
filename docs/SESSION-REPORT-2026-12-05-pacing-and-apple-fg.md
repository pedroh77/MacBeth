# Session Report — Fallout 3 Micro-Stutter (#13) & Apple Frame Gen Pacing / Synchronization Fix (2026-12-05)

## 1. Overview
This session resolved two distinct frame-pacing bugs spanning Fallout 3 (native, without Frame Generation) and Skyrim (Apple Frame Gen 2x/4x):

1. **Fallout 3 GOTY periodic micro-stutter without Frame Gen (GitHub Issue #13, commit `8aaaf10`)**: unconditional per-frame `scene_camera` capture and an unbounded `.data` memory scan running on the `Present()` thread even when camera-driven Frame Gen was disabled.
2. **Skyrim Apple Frame Gen permanent half-FPS lock and intermittent 1–10s drops**: a two-part pacing and synchronization issue in `FNVPostProcess.m`, `d3d9_metal.m`, and `FNVAppleFG.m` that first locked 2x Frame Gen into an infinite 1-frame-late drop spiral (`30 FPS`), and then allowed dense GPU-bound scenes to miss the ANE completion window by a few milliseconds.

---

## 2. Part 1 — Fallout 3 GOTY Micro-Stutter Without Frame Gen (#13)

### Symptom
Users reported periodic micro-stutters in Fallout 3 GOTY with Frame Generation turned off, particularly on 1.7.0.3 Steam/GOG builds where the hardcoded `BSSceneGraph` singleton address from 1.7.0.4 (`0x01318E64`) does not match.

### Root Cause
1. In `upstream/recomp/host/d3d9_mtld3d.c`, `M_Dev_Present`, `M_Dev_PresentEx`, `M_Swap_Present`, and `M_Dev_Clear` called `macbeth_scene_camera_capture_present()` and `macbeth_scene_camera_note_clear()` on every frame even when camera-driven Apple Frame Gen (`MetalFX Camera`) was inactive.
2. In `upstream/recomp/host/scene_camera.c`, when `KNOWN_SINGLETON_VA` failed to resolve a valid `NiCamera`, the fallback `.data` scanner re-ran every 30 frames indefinitely (`g_scan_cooldown = 30`), issuing thousands of `mach_vm_read_overwrite` syscalls per scan directly on the `Present()` path.
3. On Fallout 3 builds, the scene graph owner vtable can also match `.?AVSceneGraph@@` rather than only `.?AVBSSceneGraph@@`.

### Resolution (Commit `8aaaf10`)
- **`upstream/recomp/host/d3d9_mtld3d.c`**: Added an atomic `g_scene_camera_capture_needed` flag driven by `d3d9_mtld3d_set_scene_color_capture()`, gating `macbeth_scene_camera_capture_present()` and `macbeth_scene_camera_note_clear()` so zero camera-capture work runs when camera-driven Frame Gen is off.
- **`upstream/recomp/host/scene_camera.c`**:
  - Added `.?AVSceneGraph@@` (`OWNER_RTTI_NAME_ALT`) as a valid owner vtable on Fallout 3.
  - Filtered out `.text` and `.rdata` pointers before calling `extract_cam_from_owner()` during `.data` scans.
  - Bounded `.data` fallback discovery with exponential backoff (`g_scan_cooldown = 60u << g_scan_attempts`, capped at `MAX_DATA_SCAN_ATTEMPTS = 6`), cleanly disabling further scans if a build does not match.

---

## 3. Part 2 — Apple Frame Gen Permanent Half-FPS Lock (Skyrim)

### Symptom
In Skyrim (`1920x1200 -> 2560x1600`, MetalFX Spatial, MSAA 2x, 60 Hz VSync, 6 visual mods) with **Apple Frame Gen 2x (Performance)** enabled, gameplay held a locked **60 FPS** for ~30 seconds, then dropped to **30 FPS** and remained stuck at half frame rate permanently. (This was not seen with LSFG because LSFG encodes synchronously inside the present command buffer and always takes the 2-drawable path.)

### Diagnostic Capture (`FNV_APPLE_FG_DEBUG=1`)
Capturing `stderr` in `/Users/pedro/Library/Logs/Skyrim/skyrim.log` showed:
- **Frames 24–1313 (~30s gameplay)**: ANE `1280x720 2x` ran smoothly at `avg 8.7 ms`, never slowed down, and never fell back to MetalFX.
- **Frame 1314**: A single frame entered `fg_present_impl` slightly before `ANE submit 1313-1314` finished (`have == 0`).
- **Frames 1315–1405 (infinite 1-frame-late drop spiral)**:
```text
[apple-fg] generate 1313-1314 (ANE)
[apple-fg] ANE submit 1313-1314 count=1 out=1
[apple-fg] generate 1314-1315 (ANE)
[apple-fg] ANE submit 1314-1315 count=1 out=0
[apple-fg] drop image 1313-1314 (last capture 1315)
[apple-fg] generate 1315-1316 (ANE)
[apple-fg] ANE submit 1315-1316 count=1 out=1
[apple-fg] drop image 1314-1315 (last capture 1316)
...
[apple-fg] 91 intervals without an image; pausing for 10 s
```
- **Frames 1766–1769 (immediate re-entry after 10s pause)**: The post-pause warmup frame also returned `FNVAppleFGReal` and immediately fell back into the exact same drop loop.

### Root Cause #1 — Pacing Collapse on `FNVAppleFGReal`
1. When `fg.status == FNVAppleFGGenerated`, `macos/FNVPostProcess.m` presents **2 drawables** (4 in 4x mode) at `slot_dur` (`1 / (ref_hz + 2) ≈ 16.13 ms` at 60 Hz), establishing a **33.33 ms** real-frame interval (`30 real FPS -> 60 presented FPS`). GPU completion + ANE (`8.7 ms`) easily fits inside `33.33 ms`.
2. Whenever **any** single frame misses (a micro-hitch, a scene cut via `fg_cut_is_cut`, or post-pause warmup), `fg_present_impl` returns `FNVAppleFGReal`.
3. `macos/FNVPostProcess.m` (and legacy `upstream/recomp/host/d3d9_metal.m`) presented `FNVAppleFGReal` as **1 drawable** with `present_dur` (**16.17 ms = 1 VSync**).
4. Cutting the real-frame interval from `33.33 ms` to `16.67 ms` caused `GPU completion + 8.7 ms ANE` to exceed `16.67 ms` by a few milliseconds on every subsequent frame. Every generated image arrived 1 frame late, got discarded (`drop image`), returned `FNVAppleFGReal` (`16.17 ms`) again, and locked into a permanent drop spiral.
5. **Scope**: Affected all async Apple Frame Gen modes (`ANE 2x`, `ANE 4x`, `MetalFX Quality 2x`). Did not affect MetalFX Temporal upscaling on its own.

### Fix #1 — Preserve Base Cadence on `FNVAppleFGReal`
- **`macos/FNVPostProcess.m`**: In the `fg.status == FNVAppleFGReal && fg.realTex` branch, when `min_dur > 0.0`, pace the single real drawable at `base_slot * fg_mult` (e.g., `~32.26 ms` for 2x at 60 Hz, `~64.52 ms` for 4x), where `base_slot = min(slot_dur, present_dur)` avoids overshooting hardware VSync boundaries across 60/120 Hz refresh rates and FPS caps. `FNVAppleFGInactive` remains paced at `present_dur` so native FPS is uncapped when FG is truly paused or inactive.
- **`upstream/recomp/host/d3d9_metal.m`**: Applied the same `afterMinimumDuration` base-cadence pacing to `FNVAppleFGReal` when `layer.displaySyncEnabled` is enabled (legacy `--no-mtld3d` backend parity).

---

## 4. Part 3 — Intermittent 1–10s Drops Under Heavy GPU Load

### Post-Fix #1 Observation
With Fix #1 applied, the permanent 30 FPS lock was eliminated and Apple Frame Gen always recovered, but dense modded areas in Skyrim still triggered noticeable 1–10 second drops before recovering.

### Root Cause #2 — CPU Encode vs. GPU+ANE Completion Race
In `mtld3d`, `fg_present_impl(N+1)` runs on the presenter thread at **CPU encode time**, while `render_cb(N+1)` still has ~15–25 ms of GPU work queued ahead of `present_cb(N+1)`. Because `ANE(N-1, N)` only starts in `present_cb(N)`'s `addCompletedHandler` (after `render_cb(N)` finishes on GPU), whenever `GPU_time(N) + 8.5 ms` slightly exceeded `33.33 ms`, `ANE(N-1, N)` finished **1–8 ms after** `fg_present_impl(N+1)` checked `g_res_valid`. Without waiting, `fg_present_impl(N+1)` immediately took a miss; sustained dense scenes (> 90 consecutive misses, ~3s) then hit `g_miss_streak > 90` and triggered the 10-second pause.

### Fix #2 — Bounded Result Wait in `macos/FNVAppleFG.m`
- Added a lightweight `pthread_mutex_t` / `pthread_cond_t` synchronizer (`fg_wait_expect`, `fg_wait_notify`, `fg_wait_reset`, `fg_wait_for_seq` using `pthread_cond_timedwait_relative_np` for monotonic relative timeouts).
- At the start of `fg_present_impl`, when an engine is active and the expected pair (`prev_seq`) is still in flight, the presenter thread releases `g_lock` and waits up to `clamp(interval * 0.40, 4 ms, 14 ms)` (e.g., up to `13.3 ms` at 30 Hz base).
- `fg_wait_notify()` wakes the presenter immediately on ANE/MetalFX publish, scene cut, error, or reset (`fg_wait_reset()`). Because the GPU is still busy executing `render_cb(N+1)` during this window, absorbing the 1–13 ms overlap adds zero GPU overhead and prevents late-arrival drops.

---

## 5. Verification
Re-tested Skyrim (`1920x1200 -> 2560x1600`, MetalFX Spatial, MSAA 2x, 6 visual mods, Apple Frame Gen 2x Performance) on Apple Silicon M1 with `FNV_APPLE_FG_DEBUG=1` while walking and panning the camera rapidly:

- `drop image` occurrences: **0**
- `pausing for 10 s` occurrences: **0**
- `scene cut` / `ANE failed` / `no free` / MetalFX fallback occurrences: **0**
- Every captured pair (`ANE submit N-N+1`) completed and presented cleanly. Brief HUD dips to ~57 FPS during rapid camera stress reflect normal native GPU frame-time peaks rather than Frame Generation drops or desynchronization.

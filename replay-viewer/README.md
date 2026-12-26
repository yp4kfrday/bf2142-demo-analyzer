# BF2142 BattleRecorder — Web Replay Viewer

Standalone React + TypeScript + Vite + Three.js replay viewer for BattleRecorder match telemetry exported by `bf2142_internal.dll` / `bf2142_internal_shared.dll`.

## 1. Exporting a Match from BF2142

1. Load any BattleRecorder demo in Battlefield 2142 with the analyzer DLL active.
2. Start and stop recording using either:
   - **Hotkey:** press **`F12`** (rebindable in `F1 -> Controls`).
   - **Menu:** press **`F1` -> General -> `Start Match Export` / `Stop Match Export`**.
3. On Stop (or DLL unload via `End`), compact 10 Hz telemetry is written to `export_match.json` next to the DLL / `BF2142.exe`.

## 2. Extracting Minimap PNGs (Optional)

The viewer falls back to a clean tactical grid if no minimap image is present. To display actual BF2142 level minimaps automatically, extract them from your local game folder:

```bash
python tools/extract_minimaps.py "<path-to-BF2142>"
```

- Reads `Hud/Minimap/ingameMap.dds` from `<game_dir>/mods/bf2142/Levels/*/client.zip`.
- Outputs lowercase `<mapname>.png` files into `replay-viewer/public/maps/` (git-ignored).
- Works with Python 3 standard library out of the box (uses Pillow if installed, otherwise uses a built-in pure-Python DDS decoder).

## 3. Running Locally

```bash
cd replay-viewer
npm install
npm run dev
```

Open `http://localhost:5173/` and either:
- Click **`Load Demo Match`** to play the bundled sample (`public/demo_match.json`) in one click, or
- Drag-and-drop / select any `export_match.json` file.

To build for production:

```bash
npm run build
```

## 4. Camera Modes & Controls

- **`2D`** — High-DPI top-down Canvas renderer with 60 FPS tick interpolation, scroll zoom / drag pan, `Fit Action` / `Full Map`, directional view cones (narrowing & lengthening when ADS/scoped), pulsing UAV/Sonar rings, player hover tooltips, and optional Kill Heatmap.
- **`3D Table`** — Esports-style ~52° angled Three.js tactical board (`OrbitControls`: left-drag orbit, right-drag pan, scroll zoom, `Fit Action`), dark-tinted sharp minimap plane, short directional aim rays, vertical elevation pins, neon UAV/Sonar rings, and 1.5s glowing **Kill Laser** beams.
- **`3rd` / `1st` Person (Optional Extras)** — Accessible via the `Cam: Orbit | 3rd | 1st` toggle inside the 3D toolbar. `3rd` tracks behind the selected player; `1st` attaches to eye height (`y + 1.6`) with `(dx, dy, dz)` pitch/yaw, synced zoom FOV, and a subtle scope reticle when `zoom < 0.75`.
- **Playback & Events** — `Space` (Play/Pause), `Left`/`Right` arrows (step seek), `0.25x`–`4x` speed selector, timeline scrubber with `KILL`/`SNAP`/`LOCK` markers, and an Events sidebar (filterable by type and selected player; clicking any event seeks to `t - 0.5s` and highlights actor/target).

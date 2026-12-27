# BF2142 BattleRecorder — Web Replay Viewer

Client-side React + TypeScript + Vite + Three.js replay viewer for BattleRecorder match telemetry (`export_match.json`). Runs 100% in the browser with no backend required.

## Current Status (Real Parser vs. Sample Data)

- **Real Telemetry Parser:** `parseMatchReplayJson` parses and validates real v1 `export_match.json` telemetry exported directly from BF2142 BattleRecorder by `bf2142_internal.dll` / `bf2142_internal_shared.dll` (`cpp/analyzer/match_exporter.cpp`). Empty or malformed JSON files are rejected gracefully without crashing the UI.
- **Bundled Sample Match:** Clicking **`Load Sample Match`** loads `public/demo_match.json` — a real 10 Hz Fall of Berlin BattleRecorder recording whose player callsigns have been anonymized (`EU_Alpha_*` / `PAC_Bravo_*`) for public deployment.
- **Not In-Browser `.bf2demo` Parsing:** Raw binary `.bf2demo` files are not parsed in the browser; export them to `export_match.json` first using the BattleRecorder analyzer DLL.
- **Minimap PNGs:** Proprietary BF2142 map textures are not committed to the repository. Without a PNG in `public/maps/<mapname>.png`, the viewer renders a clean tactical grid fallback (or lets you upload a local PNG via `Upload PNG`).

## Local Development

```bash
cd replay-viewer
npm install
npm run dev
```

Open `http://localhost:5173/` and click **`Load Sample Match`** (or drag-and-drop any `export_match.json`).

Validation commands:

```bash
npm run typecheck   # tsc -b --noEmit
npm run build       # tsc -b && vite build
```

## Exporting Matches & Minimaps (Optional)

1. **Export telemetry from BF2142:** Load a BattleRecorder demo with the analyzer DLL active and toggle recording with **`F12`** (or `F1 -> General -> Start / Stop Match Export`). Stopping or unloading (`End`) writes `export_match.json`.
2. **Extract local minimap PNGs (optional):**
   ```bash
   python tools/extract_minimaps.py "<path-to-BF2142>"
   ```
   Extracts `Hud/Minimap/ingameMap.dds` from `<game_dir>/mods/bf2142/Levels/*/client.zip` into `replay-viewer/public/maps/<mapname>.png` (git-ignored). Uses Pillow if installed, or a built-in pure-Python DDS decoder with zero extra dependencies.

## Camera Modes & Controls

- **`2D`** — High-DPI top-down Canvas renderer with 60 FPS interpolation, zoom/pan, directional view cones (narrowing/lengthening when ADS/scoped), pulsing UAV/Sonar rings, hover tooltips, and Kill Heatmap.
- **`3D Table`** — Angled ~52° Three.js tactical board (`OrbitControls`: left-drag orbit, right-drag pan, scroll zoom, `Fit Action`), sharp dark-tinted map/grid plane, short aim rays, vertical elevation pins, neon UAV/Sonar rings, and 1.5s glowing **Kill Laser** beams.
- **`3rd` / `1st` Person (Extras)** — Switch via `Cam: Orbit | 3rd | 1st` inside the 3D toolbar. `1st` attaches to eye height (`y + 1.6`) with `(dx, dy, dz)` pitch/yaw, synced zoom FOV, and a scope reticle when `zoom < 0.75`.
- **Playback & Events** — `Space` (Play/Pause), `Left`/`Right` arrows (step seek), `0.25x`–`4x` speed selector, timeline event ticks, and a filterable Events sidebar (clicking any event seeks to `t - 0.5s` and highlights actor/target).

## Deployment

`vite.config.ts` defaults to `base: './'` (overridable via `VITE_BASE_PATH`), and all bundled assets resolve through `import.meta.env.BASE_URL` so both root-domain and subpath deployments work cleanly.

### Deploy to Vercel

1. Import this repository in Vercel.
2. Set **Root Directory** to `replay-viewer`.
3. Vercel automatically picks up `replay-viewer/vercel.json` (`npm run build`, output `dist`, SPA rewrite to `/index.html`).
4. Click **Deploy**.

### Deploy to GitHub Pages

- **Automated (recommended):** Enable **Settings -> Pages -> Source: GitHub Actions**. Pushing changes under `replay-viewer/` to `main` (or triggering **Actions -> Deploy Replay Viewer (GitHub Pages)** manually) runs `.github/workflows/deploy-replay-viewer.yml` and publishes `replay-viewer/dist`.
- **Manual build for subpath:**
  ```bash
  cd replay-viewer
  VITE_BASE_PATH="/<repo-name>/" npm run build
  ```
  Publish the resulting `replay-viewer/dist` directory to your `gh-pages` branch.

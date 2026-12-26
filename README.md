# BF2142 Demo Analyzer

An internal 32-bit DX9 overlay for reviewing **BattleRecorder** demos in **Battlefield 2142 v1.51**.

I built this because the default BattleRecorder spectator tools are pretty barebones if you're trying to review suspicious aim, track positioning, or just watch matches cleanly. It hooks DX9/ImGui directly inside the game process—no borderless window hacks, no external capture lag.

The shared build (`bf2142_internal_shared.dll`) is strictly locked to active BattleRecorder playback and hides itself in the main menu.

## What It Does

- **Native Minimap & Intel Radar** — extracts the level's actual `ingameMap.dds` texture, aligns it to world bounds, and supports `All`, `View` (rotating), and `Intel` modes. Displays enemy look cones, active Commander **UAVs** (`eu_drone` / `pac_drone`), deployed **Motion Sonars** (`Bp1_sonar_Projectile` / `bp1_grenade_radar_Projectile`), and an Intel Spot Feed showing who spotted whom.
- **Visibility ESP** — bone-based skeleton and 2D bounding boxes with native `ObjectManager::rayCast` LOS coloring (bright when visible, dim behind walls).
- **First-Person POV** — attaches the camera to any watched player with synced ADS/scope magnification (`CPlayer + 0xC0`), smooth input suppression (with `Q` speed-wheel passthrough), and playback speed control (`5%`–`1000%` via `TimeManager`).
- **Aim Telemetry & Kill Feed** — logs `[SNAP]`, `[LOCK]`, and `[KILL]` events with `[VISIBLE]` / `[BEHIND WALL]` tags to `aim_log.txt`, plus a rolling 5-second sparkline and server-wide kill feed.
- **Match Telemetry Export & Web Replay Viewer** — press `F12` (or `F1 -> General -> Start / Stop Match Export`) during a BattleRecorder demo to export compact 10 Hz JSON (`export_match.json`), then review it in the standalone React + TypeScript + Three.js viewer (`replay-viewer/`).
- **In-Game Settings & Keybinds** — every option and hotkey is configurable inside the `F1` menu and auto-saved to `demoanal.ini`.
<p align="center">
  <img src="https://github.com/user-attachments/assets/23e8653e-10c1-4257-9a30-b148cd63f65f" width="100%" alt="Tab scoreboard and playback bar" />
</p>

<table align="center">
  <tr>
    <td align="center" valign="middle">
      <img src="https://github.com/user-attachments/assets/04901c8a-56fd-477c-b612-b42c7e13f517" height="320" alt="F1 settings menu" />
    </td>
    <td align="center" valign="middle">
      <img src="https://github.com/user-attachments/assets/7bf9db9e-ddf7-4bf6-b8a3-8e9999134414" height="320" alt="Intel radar" />
    </td>
  </tr>
</table>




## Web Replay Viewer (`replay-viewer/`)

Review exported `export_match.json` files in `2D`, esports-style `3D Table` (angled orbit camera with kill lasers and elevation pins), or optional `3rd Person` / `1st Person` POV modes:

```bash
# Optional: extract BF2142 level minimaps into replay-viewer/public/maps/
python tools/extract_minimaps.py "<path-to-BF2142>"

# Start the replay viewer (includes a one-click bundled demo match)
cd replay-viewer && npm install && npm run dev
```

See [replay-viewer/README.md](replay-viewer/README.md) for full controls and details.

## Quick Start (Demo-Only Build)

1. Grab `dinput8.dll` and `bf2142_internal_shared.dll` from the latest Release.
2. Drop both files into your BF2142 folder (next to `BF2142.exe`). No injector needed.
3. Launch the game, open any BattleRecorder demo, and press `F1` to open Settings (or `Tab` for the player list and playback bar). Press `End` to safely unload.

> Heads up: remove `dinput8.dll` from your game folder before joining live online servers (or keep a separate BF2142 copy for demos).

## Build from Source (32-bit x86)

Requires CMake 3.20+, Ninja, and LLVM-MinGW (`i686-w64-mingw32`). MinHook v1.3.4 and Dear ImGui v1.91.8 are fetched automatically via `FetchContent`.

```bash
cmake -S cpp -B cpp/build -G Ninja \
  -DCMAKE_C_COMPILER=i686-w64-mingw32-clang \
  -DCMAKE_CXX_COMPILER=i686-w64-mingw32-clang++ \
  -DCMAKE_BUILD_TYPE=Release

cmake --build cpp/build -j 8
ctest --test-dir cpp/build --output-on-failure
```

Unit tests (`test_math3d`, `test_aim_analyzer`) run standalone without `BF2142.exe` or DX9.

## Docs & Contributing

- [OFFSETS.md](OFFSETS.md) — verified BF2142 v1.51 memory offsets and vtable slots.
- [CONTRIBUTING.md](CONTRIBUTING.md) — PR and fork guidelines.
- Licensed under MIT.

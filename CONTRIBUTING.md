# Contributing to BF2142 Demo Analyzer

Contributions, bug fixes, and pull requests are welcome. This project is strictly intended for **offline BattleRecorder demo review** in Battlefield 2142 v1.51.

## Fork & Pull Request Workflow

1. Fork the repository and create a branch from `main` (e.g. `fix/radar-uav-scale` or `feat/aim-tests`).
2. Keep changes focused and minimal; avoid mixing unrelated refactors with bug fixes.
3. Build all 32-bit x86 targets and verify that `ctest` passes:
   ```powershell
   cmake -S cpp -B cpp/build -G Ninja `
     -DCMAKE_C_COMPILER=i686-w64-mingw32-clang `
     -DCMAKE_CXX_COMPILER=i686-w64-mingw32-clang++ `
     -DCMAKE_BUILD_TYPE=Release

   cmake --build cpp/build -j 8
   ctest --test-dir cpp/build --output-on-failure
   ```
4. Open a pull request with a clear description of what changed and how it was tested.

## Areas Requiring Extra Care

- **Memory offsets & struct reads (`cpp/core/game_state.*`, `cpp/core/raycast.*`, `OFFSETS.md`):**
  - Because `bf2142_internal.dll` runs in-process inside 32-bit `BF2142.exe`, any bad pointer dereference will crash the game.
  - Always guard pointer dereferences with `safemem::SafeRead` / `IsReadableRange` / `IsExecutableAddr`, validate finite floats, and document verified v1.51 RVAs in `OFFSETS.md`.
- **DirectX 9 & Win32 / engine hooks (`cpp/analyzer/dllmain.cpp`):**
  - Preserve clean Alt-Tab / device-lost handling (`Reset`) and full teardown on `End` unload (`RestoreAllZoomedCameras`, `WndProc` restoration, `MH_DisableHook` / `MH_RemoveHook`, `FreeLibraryAndExitThread`).
- **`DEMO_ONLY_BUILD` (`bf2142_internal_shared.dll`):**
  - Keep all gameplay visuals, camera overrides, raycasts, and aim tracking strictly gated behind `DemoActive == true`.
  - Wrap diagnostic memory dumps, `F10`/`F2` probes, and raw offset logging in `#ifndef DEMO_ONLY_BUILD`.
- **Unit tests (`cpp/tests/`):**
  - Pure math and `AimAnalyzer` logic changes should include or update tests under `cpp/tests/` that run cleanly without `BF2142.exe` or DirectX 9.

## What Not to Commit

Never commit compiled binaries (`*.dll`, `*.exe`, `*.rar`, `*.zip`), build directories (`cpp/build/`, `cpp/third_party/`), runtime logs (`aim_log.txt`, `dump.txt`, `crash.log`), or proprietary BF2142 game files.

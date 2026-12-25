# BF2142 v1.51 — Memory Offsets, Structs & VTable Reference

Verified static RVAs, struct field offsets, vtable slots, and engine signatures for **Refractor 2** (**Battlefield 2142 v1.51, 32-bit x86**), used across `cpp/core/` (`game_state.h`, `game_state.cpp`, `raycast.h`, `raycast.cpp`) and `cpp/analyzer/`.

> **Memory safety:** The DLL runs inside `BF2142.exe`. All memory accesses go through `cpp/core/safe_mem.*` (`IsReadableRange` / `IsWritableRange` / `IsExecutableAddr` with a per-frame `VirtualQuery` cache and `SafeRead` / `SafeWrite` / `SafeVCall*`), and native raycast calls are guarded by a priority-1 **VEH** (`AddVectoredExceptionHandler` + `setjmp` / `longjmp` in `cpp/core/raycast.cpp`). All offsets apply strictly to **BF2142 v1.51 (x86)**.

---

## 1. Base Modules & Static Singletons

| Module | RVA | Absolute Address (default base) | Purpose | Source |
| :--- | :--- | :--- | :--- | :--- |
| `BF2142.exe` | `0x61B5D8` | `0x00A1B5D8` | `Game*` (root of `DemoRecorder`, level name, `IDemoControl`) | `game_state.h` |
| `BF2142.exe` | `0x518C34` | `0x00918C34` | `IID_IDemoControl` (`uint32_t`, passed to `Game->vt[0x0C]`) | `game_state.h` |
| `BF2142.exe` | `0x60F7A8` | `0x00A0F7A8` | `g_MainMenu*` (non-null when front-end / Swiff main menu is active; verified at `0x0040C168` / `0x0040C20B`) | `game_state.h` |
| `BF2142.exe` | `0x72D148` | `0x00B2D148` | `g_BF2Menu*` (`+0x4E` `isMenuActive`, `+0x270` menu state; verified at `0x0040C214` / `0x0040D3AC`) | `game_state.h` |
| `BF2142.exe` | `0x67D060` | `0x00A7D060` | `TimeManager*` / `SystemTimer*` (`+0x08` `int32` `simulationRatePercent`) | `game_state.h` |
| `BF2142.exe` | `0x67D068` | `0x00A7D068` | `ClassManager*` (`std::map` of engine managers) | `game_state.h` |
| `BF2142.exe` | `0x685228` | `0x00A85228` | `PlayerManager*` (`std::list<CPlayer*>`) | `game_state.h` |
| `BF2142.exe` | `0x685220` | `0x00A85220` | `ObjectManager*` (vtable `0x0099ABA8`, size `0x168`) | `raycast.cpp` |
| `BF2142.exe` | `0x683E58` | `0x00A83E58` | `Terrain*` (optional terrain check in RayCast) | `raycast.cpp` |
| `BF2142.exe` | `0x607EFC` | `0x00A07EFC` | RayCast debug flag pointer (checked before calling) | `raycast.cpp` |
| `BF2142.exe` | `0x7639D8` | `0x00B639D8` | `BoneNameTable` (`std::vector<std::string>::begin`, stride `0x1C`) | `game_state.h` |
| `BF2142.exe` | `0x7639DC` | `0x00B639DC` | `BoneNameTable` (`std::vector<std::string>::end`) | `game_state.h` |
| `BF2142.exe` | `0x667410` | `0x00A67410` | `UAVManager` singleton (`uint8 initGuard` at RVA `0x667444`) | `overlay_ui.cpp` |
| `RendDX9.dll` | `0x1F8E58` | `0x101F8E58` | `CRenderer*` (holds `ActiveCamera*` at `+0xF8`) | `game_state.h` |

### Manager Containers & `Game` VTable Helpers

- **`ClassManager` (`std::map`):** `+0x34` `_Myhead`, `+0x38` `_Mysize`; RB-tree node: `+0x00` `_Left`, `+0x04` `_Parent`/`_Root`, `+0x08` `_Right`, `+0x0C`/`+0x10` key, `+0x28` value pointer.
- **`PlayerManager` (`std::list`):** `+0x10` `_Myhead`, `+0x14` `uint32` count; node: `+0x00` `_Next`, `+0x08` `CPlayer*`.
- **`Game->vt[0xF4]()` (`0x0042EB70`):** returns `const std::string*` with the active level name (e.g. `Camp_Gibraltar`, used by `minimap_tex.cpp` to load `Hud/Minimap/ingameMap.dds` and `Heightdata.con`).

---

## 2. `CPlayer`, `PlayerScore` & `CViewMatrix`

### `CPlayer`

| Offset | Type | Field | Notes |
| :--- | :--- | :--- | :--- |
| `+0x60` / `+0x64` | `std::string` | Player nickname | MSVC x86 layout (28/24 bytes, SSO when `capacity < 16`) |
| `+0x80` | `ObjPtr<CSoldier>*` | Soldier wrapper | Dereference `*(ptr + 0x04)` -> `CSoldier*` |
| `+0x84` | `CViewMatrix*` | View matrix | `LookDir` and `EyePos` (may lag for non-followed players in demos) |
| `+0x88` | `ObjPtr<PCO>*` | Controlled object wrapper | Fallback to `getControlledObject()`: `*(ptr + 0x04)` -> `CObject*` |
| `+0xB8` | `int32` | Persistent player ID | Stable ID (`Target`, `ReplayCamera + 0x08`) |
| `+0xC0` | `float` | `zoomFactor` | `1.0` hipfire, `< 0.95` ADS/scoped (magnification `1.0f / zoomFactor`) |
| `+0xD5` | `uint8` | `isAlive` | `!= 0` when player is alive |
| `+0xD8` | `uint32` | `team` | `1` or `2` |
| `+0x100` | `PlayerScore*` | Score struct | See `PlayerScore` below |
| `+0x10C` | `uint8` | Fallback alive flag | Secondary alive indicator |

**`CPlayer` VTable Slots (`__thiscall`):**

| Byte Offset | Signature | Purpose |
| :--- | :--- | :--- |
| `+0x4C` | `CObject* __thiscall getControlledObject()` | Returns active PCO (soldier or vehicle; used for `InVehicle`) |
| `+0x74` | `bool __thiscall isAlive()` | Live player check |

### `PlayerScore` (`CPlayer + 0x100`)

| Offset | Type | Field |
| :--- | :--- | :--- |
| `+0x00` | `int32` | `score` |
| `+0x10` | `int32` | `deaths` |
| `+0x14` | `int32` | `kills` |

### `CViewMatrix` (`CPlayer + 0x84`)

| Offset | Type | Field | Description |
| :--- | :--- | :--- | :--- |
| `+0xE8` | `Vec3` (`float[3]`) | `LookDir` (Row 2) | Forward look vector |
| `+0xF8` | `Vec3` (`float[3]`) | `EyePos` (Row 3) | World-space eye position `(X, Y, Z)` |

---

## 3. `CObject`, `CSoldier` & `SkeletonComponent`

### Base `CObject`

| Offset | Type | Field | Notes |
| :--- | :--- | :--- | :--- |
| `+0x04` | `uintptr_t` | `ObjPtr` target | Dereferences `ObjPtr<T>*` wrappers |
| `+0x14` | `uint32` | `flags` | `0x20` = `kObjectFlagDead`; `0x100` = `kCollisionMaskSolid` (`HasCollision`) |
| `+0x17` | `uint8` | `rootFlags` | Bit `0x01` (`!= 0`) indicates root object (`isRootObject`) |
| `+0x1C` | `CObject*` | `cachedRoot` | Cached root parent |
| `+0x24` | `ObjectTemplate*` | `template` | Object template (used for UAV / sonar / vehicle identification) |
| `+0x34` | `CObject*` | `parent` | Parent object in hierarchy |
| `+0x88` / `+0x98` / `+0xA0` | `Mat4` | `m_transform` | `CSoldier` and `MultiPlayerFreeCamera` store transform at `+0xA0..+0xDF` (pos at `+0xD0`, torso center ~`1.00 m` above feet) |

**`CObject` VTable Slots (`__thiscall`):**

| Byte Offset | Signature | Purpose |
| :--- | :--- | :--- |
| `+0x78` | `const Mat4* __thiscall getTransformation()` | Primary world `Mat4` getter (DX9 row-major, translation in `m[3][0..2]`) |
| `+0x80` | `void __thiscall setTransformation(const Mat4*)` | Writes world matrix (used for `MultiPlayerFreeCamera` in POV) |

### Soldier Skeleton (`CSoldier + 0x2C8` -> `SkeletonComponent*`)

| Struct / Offset | Type | Field | Notes |
| :--- | :--- | :--- | :--- |
| `CSoldier + 0x2C8` | `SkeletonComponent*` | `skeletonComp` | Skeleton component pointer |
| `SkelComp + 0x08` | `BoneInfo*` | Bone descriptor array | Stride `0x24` (36 bytes) |
| `SkelComp + 0x10` | `Mat4*` | Local bone matrices | Stride `0x40` (multiplied by soldier `WorldMatrix`) |
| `SkelComp + 0x14` | `int32` | `boneCount` | Bone count (`80`) |
| `BoneInfo + 0x04` | `uint16` | `nameId` | Index into `BoneNameTable` (`BF2142.exe + 0x7639D8`, stride `0x1C`) |
| `BoneInfo + 0x06` | `int16` | `parentBoneIndex` | Parent bone index (`-1` = root) |

---

## 4. Cameras (`CRenderer`, `ActiveCamera`, `MultiPlayerFreeCamera`)

### `CRenderer` (`*(RendDX9.dll + 0x1F8E58)`)

- `+0xF8` — `ActiveCamera*` (`kRendererActiveCam`).
- VTable slots `+0x50` and `+0x58` (`uint8_t __thiscall (void* rend, void* cam)`) — hooked in `cpp/analyzer/dllmain.cpp` to sync ADS/scope FOV scaling in POV mode.

### `ActiveCamera` (`RendDX9.dll`)

| Offset | Type | Field | Description |
| :--- | :--- | :--- | :--- |
| `+0x10` | `int32` | `vpWidth` | Viewport width |
| `+0x14` | `int32` | `vpHeight` | Viewport height |
| `+0x18` | `int32` | `projMode` | `0` = 3D perspective, `1` = 2D orthographic (HUD/minimap) |
| `+0x1C` | `float` | `fov1C` | Auxiliary FOV/aspect parameter |
| `+0x24` | `float` | `fovRad24` | Vertical FOV in radians (default `1.17809725f` = `67.5°`) |
| `+0x34` | `float` | `aspect34` | Aspect ratio |
| `+0x40` | `Mat4` | `WorldMatrix` | Camera world matrix (camera position at `+0x70`) |
| `+0x80` | `Mat4` | `ViewMatrix` | Left-handed DX9 view matrix (row-major) |
| `+0x140` | `Mat4` | `ProjMatrix` | Projection matrix (primary `WorldToScreen` source) |

**`ActiveCamera` VTable Slots (`__thiscall`):**

| Byte Offset | Signature | Purpose |
| :--- | :--- | :--- |
| `+0x20` | `void __thiscall setFov(float fovRadians)` | Sets FOV (`RendDX9.dll` `0x10066B30`) |
| `+0x28` | `float __thiscall getDefaultFov()` | Returns default FOV (`1.1781f`, `0x10066C20`) |
| `+0x70` | `const Mat4* __thiscall getProjectionMatrix()` | Rebuilds and returns `ProjMatrix` (`+0x140`) |
| `+0x74` | `const Mat4* __thiscall getViewProjMatrix()` | Rebuilds and returns `ViewProjMatrix` (`+0x100`) |
| `+0x78` | `const void* __thiscall getFrustum()` | Updates frustum (hooked for POV zoom sync) |

### POV Camera Override (`GameReader::ApplyFirstPersonPOV`)

1. Pins `FollowedPlayerID` (`ReplayCamera + 0x08`) to `target.id` and switches `CameraMode` (`ReplayCamera + 0x10`) to `0` (`FreeCam`).
2. Writes the computed `worldMat` (offset forward by `EyePos + LookDir * forwardOffset`) to `ReplayCamera + 0x18`.
3. Calls `MultiPlayerFreeCamera->vt[0x80](&worldMat)` (`CObject::setTransformation`, with `freeCamMatAddr` fallback).
4. Syncs `ActiveCamera` (`+0x40` `WorldMatrix`, `+0x70` `Pos`, `+0x80` `ViewMatrix`) for immediate frame alignment.

---

## 5. `DemoRecorder`, `ReplayCamera`, Playback Speed & Menu State

Chain: `Game*` (`*(BF2142.exe + 0x61B5D8)`) -> `+0x140` (`DemoRecorder*`) -> `+0xF0` (`ReplayCamera*`).

| Struct / Offset | Type | Field | Values / Notes |
| :--- | :--- | :--- | :--- |
| `Game + 0x140` | `DemoRecorder*` | `demoRecorder` | BattleRecorder controller |
| `DemoRecorder + 0xCC` | `uint32` | `activeFlag` | `!= 0` when a demo is loaded |
| `DemoRecorder + 0xD5` | `uint8` | `stoppedFlag` | `== 0` while playing (`DemoActive = activeFlag != 0 && stoppedFlag == 0`) |
| `DemoRecorder + 0xF0` | `ReplayCamera*` | `replayCamera` | Replay camera controller |
| `ReplayCamera + 0x08` | `int32` | `followedPlayerID` | Followed player ID (`CPlayer + 0xB8`, `-1` = none) |
| `ReplayCamera + 0x0C` | `ObjPtr<MultiPlayerFreeCamera>*` | `freeCamWrap` | Dereference `-> +0x04` for `MultiPlayerFreeCamera*` |
| `ReplayCamera + 0x10` | `int32` | `cameraMode` | `0` = `FreeCam`, `1` = `FollowPlayer` |
| `ReplayCamera + 0x18` | `Mat4` | `storedFreeCamMatrix` | Stored free-camera transform |
| `IDemoControl->vt[+0x48]` | `void __thiscall ()` | `restartDemo()` | Obtained via `Game->vt[0x0C](*(uint32*)0x00918C34)` (verified at `0x004249DF`) |
| `IDemoControl->vt[+0x5C]` | `void __thiscall ()` | `toggleDemoPauseOrPlay()` | Pauses / resumes demo playback (verified at `0x00424BA5`) |

### Playback Speed (`TimeManager`)

| Struct / Offset | Type | Field | Values / Notes |
| :--- | :--- | :--- | :--- |
| `*(BF2142.exe + 0x67D060)` | `TimeManager*` | `g_TimeManager` | Global simulation timer (`0x00A7D060`, vtable `0x009897E4`) |
| `TimeManager + 0x08` | `int32` | `simulationRatePercent` | Percentage (`100` = `1.00x`, clamped `5..1000` in analyzer; verified via `Game::setSimulationRate` `0x004B3B90`, `Game::getSimulationRate` `0x004B3360`, and `TimeManager::update` `0x0065C150`) |

### Main Menu / In-Game Menu Detection

Matched directly to BF2142's main loop (`0x0040C20B..0x0040C228`):

| Struct / Offset | Type | Field | Values / Notes |
| :--- | :--- | :--- | :--- |
| `*(BF2142.exe + 0x60F7A8)` | `void*` | `g_MainMenu*` | Non-null whenever the front-end / Swiff main menu is open; cleared to `0` (`0x00403418`) in gameplay |
| `*(BF2142.exe + 0x72D148)` | `BF2Menu*` | `g_BF2Menu*` | In-game menu controller (`0x00B2D148`) |
| `BF2Menu + 0x4E` | `uint8` | `isMenuActive` | Returned by `BF2Menu::vt[+0x154]()` (`0x007524D0`); `!= 0` when menu overlay is active |
| `BF2Menu + 0x270` | `int32` | `menuState` | Returned by `BF2Menu::vt[+0x228]()` (`0x004C2DB0`) |

---

## 6. Native RayCast (`ObjectManager::rayCast`)

Used in `cpp/core/raycast.cpp` for LOS checks (`[VISIBLE]` / `[BEHIND WALL]` in `AimAnalyzer`, two-color Visibility ESP, and `Intel` radar LOS detection).

### `ObjectManager` (`*(BF2142.exe + 0x685220)`)

| Offset | Type | Purpose |
| :--- | :--- | :--- |
| `+0x08` | `QuadTree*` | Dynamic object tree (vehicles, movable entities) |
| `+0x10` | `QuadTree*` | Static world tree (buildings, walls, props; must be `!= nullptr` before calling) |
| `vt[+0x68]` | `FnObjectMgrRayCast` | Slot 26 (`0x00700B80`, `ret 0x30`, 12 stack arguments) |

### Signature (`__thiscall`)

```cpp
using FnObjectMgrRayCast = uint8_t(__thiscall*)(
    void* thisObjMgr,
    uintptr_t* outHitObj,
    math3d::Vec3* outHitPos,
    math3d::Vec3* outHitNormal,
    int32_t* outMaterial,
    const math3d::Vec3* startPos,
    const math3d::Vec3* rayDelta,      // displacement vector (end - start), NOT end point
    void* rayTestFilter,               // IRayTest-compatible filter pointer
    uint32_t testDynamicObjs,          // 1 if [objMgr + 0x08] is valid
    uint32_t lodFlag,                  // 0
    uint32_t testTerrain,              // 1 if [BF2142.exe + 0x683E58] is valid
    uint32_t testWater,                // 0
    uint32_t includeUnregistered       // 0 (avoids allocations inside vt[0x134])
);
```

### `IRayTest` Filter ABI (5-slot vtable, compatible with `CRayTest` `0x009993E0`)

| Slot | Signature (`__thiscall`) | Behavior in `cpp/core/raycast.cpp` |
| :--- | :--- | :--- |
| `[0]` | `uint8_t TestObject(RawRayFilter*, uintptr_t obj)` | Skips ignored objects (checking `obj`, `obj + 0x1C`, and parent chain `+0x17`/`+0x34`), then checks `(*(uint32*)(obj + 0x14) & mask) == mask` (`mask = 0x100`) |
| `[1]` | `uint32_t GetMask(RawRayFilter*)` | Returns `mask` (`0x100` = `kCollisionMaskSolid`) |
| `[2]` | `void SetMask(RawRayFilter*, uint32_t newMask)` | Updates `mask` |
| `[3]` | `uint8_t TestMat1(RawRayFilter*, int32_t mat)` | Returns `1` |
| `[4]` | `uint8_t TestMat2(RawRayFilter*, int32_t mat)` | Returns `1` |

---

## 7. Radar Entities: `UAVManager`, Commander UAVs & Deployed Motion Sonars

Used in `cpp/analyzer/overlay_ui.cpp` for `All` / `View` / `Intel` radar rings and `Intel` spot attribution (gated on `inActiveDemoMatch`).

### `UAVManager` Singleton

| Struct / Offset | Type | Field | Notes |
| :--- | :--- | :--- | :--- |
| `BF2142.exe + 0x667410` | `UAVManager` | Singleton root | `uint8 initGuard` at `BF2142.exe + 0x667444` (`!= 0`) |
| `UAVManager + 0x08` | `TeamUAVEntry*` | Team 1 entry | Active UAV list for Team 1 |
| `UAVManager + 0x0C` | `TeamUAVEntry*` | Team 2 entry | Active UAV list for Team 2 |
| `TeamUAVEntry + 0x08` | `ListNode*` | `_Myhead` (`std::list`) | Node: `+0x00` `_Next`, `+0x08` `CObject* uavObj` |
| `TeamUAVEntry + 0x0C` | `uint32` | `activeCount` | Active UAV count |
| `TeamUAVEntry + 0x10` | `int32` | `owningTeam` | Team ID (`1` or `2`) |
| `uavObj + 0x24` | `ObjectTemplate*` | `template` | `UAVVehicle` check: `*(uint32*)(tmpl + 0x29C) == 7` |
| `tmpl + 0x2A0` | `float` | `uavVehicleRadius` | Scan radius in meters (clamped `5.0..250.0`, fallback `50.0`) |

### `ObjectManager` BattleRecorder Entity Templates

During BattleRecorder playback, flying Commander UAVs and deployed Recon Motion Sonars appear as live `CObject` nodes inside `ObjectManager` (often with `obj.team == 0`) and are matched by exact case-insensitive `ObjectTemplate` name:

| Entity | Exact Template Names (case-insensitive) | Default Radius | Team Resolution |
| :--- | :--- | :--- | :--- |
| Commander UAV | `eu_drone`, `pac_drone` (excludes `EU_Drone_cyl` and held `unl_drone_*`) | `50.0 m` (or `tmpl + 0x2A0` if `> 1.0f`) | Inferred from `eu_` / `pac_` prefix using match faction mapping when `obj.team == 0` (fallback EU=`2`, PAC=`1`) |
| Deployed Motion Sonar | `bp1_sonar_projectile`, `bp1_grenade_radar_projectile` (excludes held kit items) | `25.0 m` | Inferred once from nearest alive player within `15.0 m` when `obj.team == 0` (fallback neutral) |

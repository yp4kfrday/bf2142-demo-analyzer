# BF2142 v1.51 — Карта адресов, смещений и vtable-слотов

Справочник проверенных статических RVA, смещений структур, vtable-слотов и сигнатур движка **Refractor 2** (**Battlefield 2142 v1.51, 32-bit x86**), используемых в `cpp/core/` (`game_state.h`, `game_state.cpp`, `raycast.h`, `raycast.cpp`) и `cpp/analyzer/`.

> **Безопасность чтения памяти:** DLL работает внутри процесса `BF2142.exe`. Все обращения к памяти выполняются через `cpp/core/safe_mem.*` (`IsReadableRange` / `IsWritableRange` / `IsExecutableAddr` с покадровым кэшем `VirtualQuery` и `SafeRead`/`SafeWrite`/`SafeVCall*`), а нативные вызовы рейкаста защищены priority-1 **VEH** (`AddVectoredExceptionHandler` + `setjmp`/`longjmp` в `cpp/core/raycast.cpp`). Все смещения привязаны строго к сборке **BF2142 v1.51 (x86)**.

---

## 1. Базовые модули и статические синглтоны

| Модуль | RVA | Абсолютный адрес (default base) | Назначение | Источник |
| :--- | :--- | :--- | :--- | :--- |
| `BF2142.exe` | `0x61B5D8` | `0x00A1B5D8` | `Game*` (корень `DemoRecorder`) | `game_state.h` |
| `BF2142.exe` | `0x67D068` | `0x00A7D068` | `ClassManager*` (`std::map` менеджеров) | `game_state.h` |
| `BF2142.exe` | `0x685228` | `0x00A85228` | `PlayerManager*` (`std::list<CPlayer*>`) | `game_state.h` |
| `BF2142.exe` | `0x685220` | `0x00A85220` | `ObjectManager*` (vtable `0x0099ABA8`, размер `0x168`) | `raycast.cpp` |
| `BF2142.exe` | `0x683E58` | `0x00A83E58` | `Terrain*` (опциональная проверка рельефа в RayCast) | `raycast.cpp` |
| `BF2142.exe` | `0x607EFC` | `0x00A07EFC` | Указатель на отладочный флаг рейкаста (проверяется до вызова) | `raycast.cpp` |
| `BF2142.exe` | `0x7639D8` | `0x00B639D8` | `BoneNameTable` (`std::vector<std::string>::begin`, stride `0x1C`) | `game_state.h` |
| `BF2142.exe` | `0x7639DC` | `0x00B639DC` | `BoneNameTable` (`std::vector<std::string>::end`) | `game_state.h` |
| `BF2142.exe` | `0x667410` | `0x00A67410` | `UAVManager` (синглтон; `uint8 initGuard` по RVA `0x667444`) | `overlay_ui.cpp` |
| `RendDX9.dll` | `0x1F8E58` | `0x101F8E58` | `CRenderer*` (содержит указатель на `ActiveCamera`) | `game_state.h` |

### Контейнеры менеджеров

- **`ClassManager` (`std::map`):** `+0x34` — `_Myhead`, `+0x38` — `_Mysize`; узел RB-дерева: `+0x00` `_Left`, `+0x04` `_Parent`/`_Root`, `+0x08` `_Right`, `+0x0C`/`+0x10` ключ, `+0x28` указатель на объект.
- **`PlayerManager` (`std::list`):** `+0x10` — `_Myhead`, `+0x14` — `uint32` количество игроков; узел списка: `+0x00` `_Next`, `+0x08` `CPlayer*`.

---

## 2. `CPlayer`, `PlayerScore` и `CViewMatrix`

### Структура `CPlayer`

| Смещение | Тип | Поле | Примечание |
| :--- | :--- | :--- | :--- |
| `+0x60` / `+0x64` | `std::string` | Никнейм игрока | MSVC x86 layout (28/24 байта, SSO при `capacity < 16`) |
| `+0x80` | `ObjPtr<CSoldier>*` | Обёртка солдата | Разыменование: `*(ptr + 0x04)` -> `CSoldier*` |
| `+0x84` | `CViewMatrix*` | Матрица взгляда | `LookDir` и `EyePos` (в демках для не-отслеживаемых может устаревать) |
| `+0x88` | `ObjPtr<PCO>*` | Обёртка управляемого объекта | Fallback к `getControlledObject()`: `*(ptr + 0x04)` -> `CObject*` |
| `+0xB8` | `int32` | Постоянный ID игрока | Стабильный идентификатор (`Target`, `ReplayCamera + 0x08`) |
| `+0xC0` | `float` | `zoomFactor` | `1.0` от бедра, `< 0.95` в ADS/оптике (кратность `1.0f / zoomFactor`) |
| `+0xD5` | `uint8` | `isAlive` | `!= 0`, когда игрок жив |
| `+0xD8` | `uint32` | `team` | `1` или `2` |
| `+0x100` | `PlayerScore*` | Статистика игрока | См. таблицу `PlayerScore` ниже |
| `+0x10C` | `uint8` | Резервный флаг `alive` | Дополнительный флаг состояния |

**VTable-слоты `CPlayer` (`__thiscall`):**

| Байтовое смещение | Сигнатура | Назначение |
| :--- | :--- | :--- |
| `+0x4C` | `CObject* __thiscall getControlledObject()` | Возвращает активный PCO (солдат или техника; используется для `InVehicle`) |
| `+0x74` | `bool __thiscall isAlive()` | Проверка живого состояния игрока |

### Структура `PlayerScore` (`CPlayer + 0x100`)

| Смещение | Тип | Поле |
| :--- | :--- | :--- |
| `+0x00` | `int32` | `score` (общий счёт) |
| `+0x10` | `int32` | `deaths` |
| `+0x14` | `int32` | `kills` |

### Структура `CViewMatrix` (`CPlayer + 0x84`)

| Смещение | Тип | Поле | Описание |
| :--- | :--- | :--- | :--- |
| `+0xE8` | `Vec3` (`float[3]`) | `LookDir` (Row 2) | Вектор направления взгляда (`Forward`) |
| `+0xF8` | `Vec3` (`float[3]`) | `EyePos` (Row 3) | Мировые 3D-координаты глаз `(X, Y, Z)` |

---

## 3. `CObject`, `CSoldier` и скелет (`SkeletonComponent`)

### Базовый `CObject`

| Смещение | Тип | Поле | Примечание |
| :--- | :--- | :--- | :--- |
| `+0x04` | `uintptr_t` | `ObjPtr` target | Разыменование обёрток `ObjPtr<T>*` |
| `+0x14` | `uint32` | `flags` | `0x20` = `kObjectFlagDead`; `0x100` = `kCollisionMaskSolid` (`HasCollision`) |
| `+0x17` | `uint8` | `rootFlags` | Бит `0x01` (`!= 0`) — объект является корневым (`isRootObject`) |
| `+0x1C` | `CObject*` | `cachedRoot` | Кэшированный корневой родитель |
| `+0x24` | `ObjectTemplate*` | `template` | Шаблон объекта (используется для `UAVVehicle`) |
| `+0x34` | `CObject*` | `parent` | Родительский объект в иерархии (до корня) |
| `+0x88` / `+0x98` / `+0xA0` | `Mat4` | `m_transform` | У `CSoldier` и `MultiPlayerFreeCamera` матрица на `+0xA0..+0xDF` (позиция на `+0xD0` — центр торса, ~`1.00 м` выше стоп) |

**VTable-слоты `CObject` (`__thiscall`):**

| Байтовое смещение | Сигнатура | Назначение |
| :--- | :--- | :--- |
| `+0x78` | `const Mat4* __thiscall getTransformation()` | Основной способ получить точную мировую матрицу `Mat4` (row-major DX9, позиция в `m[3][0..2]`) |
| `+0x80` | `void __thiscall setTransformation(const Mat4*)` | Запись мировой матрицы объекта (используется для `MultiPlayerFreeCamera` в POV) |

### Скелет солдата (`CSoldier + 0x2C8` -> `SkeletonComponent*`)

| Структура / Смещение | Тип | Поле | Примечание |
| :--- | :--- | :--- | :--- |
| `CSoldier + 0x2C8` | `SkeletonComponent*` | `skeletonComp` | Указатель на компонент скелета |
| `SkelComp + 0x08` | `BoneInfo*` | Массив дескрипторов костей | Stride `0x24` (36 байт) |
| `SkelComp + 0x10` | `Mat4*` | Локальные матрицы костей | Stride `0x40` (умножаются на `WorldMatrix` солдата) |
| `SkelComp + 0x14` | `int32` | `boneCount` | Количество костей (`80`) |
| `BoneInfo + 0x04` | `uint16` | `nameId` | Индекс строки в `BoneNameTable` (`BF2142.exe + 0x7639D8`, stride `0x1C`) |
| `BoneInfo + 0x06` | `int16` | `parentBoneIndex` | Индекс родительской кости (`-1` = корень) |

---

## 4. Камеры (`CRenderer`, `ActiveCamera`, `MultiPlayerFreeCamera`)

### `CRenderer` (`*(RendDX9.dll + 0x1F8E58)`)

- `+0xF8` — `ActiveCamera*` (`kRendererActiveCam`).
- VTable-слоты `+0x50` и `+0x58` (`uint8_t __thiscall (void* rend, void* cam)`) — перехватываются в `cpp/analyzer/dllmain.cpp` для синхронизации FOV при зуме в режиме POV.

### Структура `ActiveCamera` (`RendDX9.dll`)

| Смещение | Тип | Поле | Описание |
| :--- | :--- | :--- | :--- |
| `+0x10` | `int32` | `vpWidth` | Ширина вьюпорта |
| `+0x14` | `int32` | `vpHeight` | Высота вьюпорта |
| `+0x18` | `int32` | `projMode` | `0` = 3D перспектива, `1` = 2D ортографическая (HUD/миникарта) |
| `+0x1C` | `float` | `fov1C` | Вспомогательный параметр FOV/аспекта |
| `+0x24` | `float` | `fovRad24` | Вертикальный FOV в радианах (базовый `1.17809725f` = `67.5°`) |
| `+0x34` | `float` | `aspect34` | Отношение сторон |
| `+0x40` | `Mat4` | `WorldMatrix` | Мировая матрица камеры (позиция камеры на `+0x70`) |
| `+0x80` | `Mat4` | `ViewMatrix` | Видовая матрица (левосторонняя DirectX 9, row-major) |
| `+0x140` | `Mat4` | `ProjMatrix` | Матрица проекции (основной расчёт `WorldToScreen`) |

**VTable-слоты `ActiveCamera` (`__thiscall`):**

| Байтовое смещение | Сигнатура | Назначение |
| :--- | :--- | :--- |
| `+0x20` | `void __thiscall setFov(float fovRadians)` | Установка FOV (в `RendDX9.dll` по `0x10066B30`) |
| `+0x28` | `float __thiscall getDefaultFov()` | Возвращает базовый FOV (`1.1781f` по `0x10066C20`) |
| `+0x70` | `const Mat4* __thiscall getProjectionMatrix()` | Пересчитывает и возвращает `ProjMatrix` (`+0x140`) |
| `+0x74` | `const Mat4* __thiscall getViewProjMatrix()` | Пересчитывает и возвращает `ViewProjMatrix` (`+0x100`) |
| `+0x78` | `const void* __thiscall getFrustum()` | Обновляет frustum (используется хуком зума в `dllmain.cpp`) |

### Запись POV-камеры (`GameReader::ApplyFirstPersonPOV`)

1. Фиксирует `FollowedPlayerID` (`ReplayCamera + 0x08`) на `target.id` и переводит `CameraMode` (`ReplayCamera + 0x10`) в `0` (`FreeCam`).
2. Записывает рассчитанную `worldMat` (с выносом вперёд `EyePos + LookDir * forwardOffset`) в `ReplayCamera + 0x18`.
3. Вызывает `MultiPlayerFreeCamera->vt[0x80](&worldMat)` (`CObject::setTransformation`, fallback — запись в `freeCamMatAddr`).
4. Синхронизирует `ActiveCamera` (`+0x40` `WorldMatrix`, `+0x70` `Pos`, `+0x80` `ViewMatrix`) для текущего кадра.

---

## 5. `DemoRecorder` и `ReplayCamera`

Цепочка: `Game*` (`*(BF2142.exe + 0x61B5D8)`) → `+0x140` (`DemoRecorder*`) → `+0xF0` (`ReplayCamera*`).

| Структура / Смещение | Тип | Поле | Значения / Примечание |
| :--- | :--- | :--- | :--- |
| `Game + 0x140` | `DemoRecorder*` | `demoRecorder` | Контроллер BattleRecorder |
| `DemoRecorder + 0xCC` | `uint32` | `activeFlag` | `!= 0`, когда открыта демка |
| `DemoRecorder + 0xD5` | `uint8` | `stoppedFlag` | `== 0`, когда воспроизведение активно (`DemoActive = activeFlag != 0 && stoppedFlag == 0`) |
| `DemoRecorder + 0xF0` | `ReplayCamera*` | `replayCamera` | Контроллер камеры реплея |
| `ReplayCamera + 0x08` | `int32` | `followedPlayerID` | ID отслеживаемого игрока (`CPlayer + 0xB8`, `-1` = нет) |
| `ReplayCamera + 0x0C` | `ObjPtr<MultiPlayerFreeCamera>*` | `freeCamWrap` | Разыменование `-> +0x04` даёт `MultiPlayerFreeCamera*` |
| `ReplayCamera + 0x10` | `int32` | `cameraMode` | `0` = `FreeCam`, `1` = `FollowPlayer` |
| `ReplayCamera + 0x18` | `Mat4` | `storedFreeCamMatrix` | Сохранённая матрица свободной камеры |

---

## 6. Нативный RayCast (`ObjectManager::rayCast`)

Используется в `cpp/core/raycast.cpp` для проверок линии видимости (`[VISIBLE]` / `[BEHIND WALL]` в `AimAnalyzer` и двухцветного Visibility ESP).

### Поля `ObjectManager` (`*(BF2142.exe + 0x685220)`)

| Смещение | Тип | Назначение |
| :--- | :--- | :--- |
| `+0x08` | `QuadTree*` | Динамическое дерево (техника, подвижные объекты) |
| `+0x10` | `QuadTree*` | Статическое дерево (здания, стены, пропы; обязательна проверка `!= nullptr` до вызова) |
| `vt[+0x68]` | `FnObjectMgrRayCast` | Слот 26 (`0x00700B80`, `ret 0x30`, 12 стековых аргументов) |

### Сигнатура (`__thiscall`)

```cpp
using FnObjectMgrRayCast = uint8_t(__thiscall*)(
    void* thisObjMgr,
    uintptr_t* outHitObj,
    math3d::Vec3* outHitPos,
    math3d::Vec3* outHitNormal,
    int32_t* outMaterial,
    const math3d::Vec3* startPos,
    const math3d::Vec3* rayDelta,      // вектор смещения (end - start), НЕ конечная точка
    void* rayTestFilter,               // указатель на IRayTest-совместимый фильтр
    uint32_t testDynamicObjs,          // 1 если [objMgr + 0x08] валиден
    uint32_t lodFlag,                  // 0
    uint32_t testTerrain,              // 1 если [BF2142.exe + 0x683E58] валиден
    uint32_t testWater,                // 0
    uint32_t includeUnregistered       // 0 (избегает аллокаций внутри vt[0x134])
);
```

### ABI фильтра `IRayTest` (5-слотовый vtable, совместим с `CRayTest` `0x009993E0`)

| Слот | Сигнатура (`__thiscall`) | Поведение в `cpp/core/raycast.cpp` |
| :--- | :--- | :--- |
| `[0]` | `uint8_t TestObject(RawRayFilter*, uintptr_t obj)` | Исключает игнорируемые объекты (проверяя `obj`, `obj + 0x1C` и цепочку родителей `+0x17`/`+0x34`), затем проверяет `(*(uint32*)(obj + 0x14) & mask) == mask` (`mask = 0x100`) |
| `[1]` | `uint32_t GetMask(RawRayFilter*)` | Возвращает `mask` (`0x100` = `kCollisionMaskSolid`) |
| `[2]` | `void SetMask(RawRayFilter*, uint32_t newMask)` | Обновляет `mask` |
| `[3]` | `uint8_t TestMat1(RawRayFilter*, int32_t mat)` | Возвращает `1` |
| `[4]` | `uint8_t TestMat2(RawRayFilter*, int32_t mat)` | Возвращает `1` |

---

## 7. `UAVManager` и `UAVVehicle` (кольца UAV на радаре `F5`)

Используется в `cpp/analyzer/overlay_ui.cpp` (`ReadActiveUAVs`, работает в обеих сборках при `DemoActive == true`):

| Структура / Смещение | Тип | Поле | Примечание |
| :--- | :--- | :--- | :--- |
| `BF2142.exe + 0x667410` | `UAVManager` | Синглтон UAV | `uint8 initGuard` по `BF2142.exe + 0x667444` (`!= 0`) |
| `UAVManager + 0x08` | `TeamUAVEntry*` | Команда 1 | Запись активных UAV команды 1 |
| `UAVManager + 0x0C` | `TeamUAVEntry*` | Команда 2 | Запись активных UAV команды 2 |
| `TeamUAVEntry + 0x08` | `ListNode*` | `_Myhead` (`std::list`) | Узел: `+0x00` `_Next`, `+0x08` `CObject* uavObj` |
| `TeamUAVEntry + 0x0C` | `uint32` | `activeCount` | Количество активных UAV |
| `TeamUAVEntry + 0x10` | `int32` | `owningTeam` | Номер команды (`1` или `2`) |
| `uavObj + 0x24` | `ObjectTemplate*` | `template` | Шаблон объекта (`UAVVehicle`: `*(uint32*)(tmpl + 0x29C) == 7`) |
| `tmpl + 0x2A0` | `float` | `uavVehicleRadius` | Радиус сканирования UAV в метрах (кламп `5.0..250.0`, fallback `45.0`) |

> В `cpp/core/` дополнительные смещения радиальных радаров/сонаров не используются (экспериментальный диагностический зонд `AbilityComponentTemplate` `+0x1C`/`+0x21` находится исключительно под `#ifndef DEMO_ONLY_BUILD` в `cpp/analyzer/overlay_ui.cpp`).

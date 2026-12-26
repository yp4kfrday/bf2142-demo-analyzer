#pragma once

#include "aim_analyzer.h"
#include "game_state.h"
#include "math3d.h"
#include "minimap_tex.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace ui {

enum class BindAction : int {
    MenuToggle = 0,
    Scoreboard,
    PrevTarget,
    NextTarget,
    TelemetryToggle,
    EspCycle,
    RadarCycle,
    PovToggle,
    PovOffsetDec,
    PovOffsetInc,
    LaserCycle,
    LaserLenDec,
    LaserLenInc,
    ResetAimStats,
    HudToggle,
    ExportToggle,
    UnloadDll,
#ifndef DEMO_ONLY_BUILD
    DiagToggle,
    QuickDump,
#endif
    Count
};

constexpr size_t kBindActionCount = static_cast<size_t>(BindAction::Count);

struct IntelSpotEvent {
    std::string timestamp; // "[HH:MM:SS]"
    std::string source;    // "Target", teammate name, "UAV", "Sonar", or "Radar"
    std::string tag;       // "[LOS]", "[UAV]", "[SONAR]", or "[RADAR]"
    std::string enemyName;
    bool isUavOrRadar = false;
    std::chrono::steady_clock::time_point time{};
};

struct ActiveUavZone {
    uintptr_t obj = 0;
    math3d::Vec3 pos{};
    float radius = 50.0f;
    uint32_t team = 0; // 0 = neutral/unknown, 1 or 2 = team
    bool isRadialRadar = false;
    bool isSonar = false;
};

struct UIActionOutputs {
    int32_t pickedTargetID = -1;
    bool userSwitchedTarget = false;
    bool requestCloseScoreboard = false;
    bool requestTogglePOV = false;
    bool requestResetAnalyzer = false;
    bool requestDumpDiagnostics = false;
    bool requestToggleExport = false;
    bool requestSetSpeed = false;
    float desiredSpeed = 1.0f;
    bool requestRestartDemo = false;
    bool requestTogglePause = false;
    bool bottomBarActive = false;
};

struct OverlaySettings {
    bool showHUD = true;
    bool showMenu = false;      // Tabbed Settings & Keybind UI (F1)
    bool showKillFeed = true;
    bool scoreboardOpen = false;
#ifndef DEMO_ONLY_BUILD
    bool diagOpen = false;
#endif
    // Clean, immersive startup defaults
    int espMode = 3;            // 0: Skeleton, 1: Box, 2: Both, 3: Off (default Off)
    int radarMode = 2;          // 0: All, 1: View, 2: Intel (default), 3: Off
    int laserMode = 2;          // 0: Target Beam, 1: Target Dot, 2: Off (default Off)
    float laserLength = 40.0f;
    bool showTelemetry = false; // Toggleable aim-telemetry sparkline & summary
    bool exportRecording = false; // Match JSON telemetry exporter toggle

    size_t exportTickCount = 0;
    size_t exportEventCount = 0;
    float exportDurationSec = 0.0f;
    std::string lastExportStatus;

    bool povEnabled = false;
    bool povActive = false;
    float povForwardOffset = 0.40f;
    int32_t povRestoreCamMode = 1;

    // Appearance & layout
    float radarOpacity = 0.80f;
    float radarScale = 1.00f;
    float hudOpacity = 0.78f;
    bool radarHasCustomPos = false;
    float radarPosX = 0.0f;
    float radarPosY = 0.0f;
    float fovScale = 1.0f;

    // Rebindable virtual-key codes (Win32 VK_*)
    std::array<uint32_t, kBindActionCount> keybinds{};
    int rebindingAction = -1;   // >= 0 while capturing a keybind in Controls tab
    bool settingsDirty = false; // Triggers auto-save to demoanal.ini

    int32_t selectedTargetID = -1;
    uintptr_t selectedTargetAddr = 0;
    std::string selectedTargetName;
    bool hasSelectedTarget = false;

    int scoreboardCursorIdx = 0;
    std::vector<int32_t> flatOrder;

    std::string statusMsg;
    std::chrono::steady_clock::time_point statusUntil{};
    std::string lastDumpStatus;
    std::vector<IntelSpotEvent> intelFeed;

    OverlaySettings() {
        ResetDefaultKeybinds();
    }

    void ResetDefaultKeybinds();

    uint32_t KeyFor(BindAction act) const {
        const size_t idx = static_cast<size_t>(act);
        return (idx < kBindActionCount) ? keybinds[idx] : 0u;
    }

    void SetStatus(const std::string& msg, float seconds = 2.5f) {
        statusMsg = msg;
        statusUntil = std::chrono::steady_clock::now() +
                      std::chrono::milliseconds(static_cast<int>(seconds * 1000.0f));
    }
};

struct FrameSnapshot {
    float screenW = 1280.0f;
    float screenH = 720.0f;
    float mouseX = -1.0f;
    float mouseY = -1.0f;
    uintptr_t bf2142Base = 0;
    uintptr_t classMgr = 0;
    uintptr_t playerMgr = 0;
    uintptr_t renderer = 0;
    uintptr_t activeCam = 0;
    math3d::CameraData cam{};
    game::DemoState demoState{};
    game::PlayerListResult players{};
    const game::PlayerInfo* targetPlayer = nullptr;
    const game::PlayerInfo* closestEnemy = nullptr;
    float minAngle = 999.0f;
    float closestDist = 0.0f;
    IDirect3DTexture9* minimapTex = nullptr;
    MapWorldBounds minimapBounds{};
    std::string minimapLevelName;
    bool hasLoadedWorld = false;
    bool inActiveDemoMatch = false;
#ifndef DEMO_ONLY_BUILD
    std::vector<game::BoneDiagEntry> targetBoneDiag;
    uint32_t spottedEventHits = 0;
    uint32_t spottedLastTeam = 0;
    uint32_t spottedLastHudEventId = 0;
    uintptr_t hudMinimapPtr = 0;
    uint32_t hudMinimapTickCount = 0;
    game::SpeedWriteDiag lastSpeedWrite{};
#endif
};

// Safely truncates UTF-8 string by codepoint count.
std::string TruncateUTF8(const std::string& s, size_t maxChars);

// Human-readable name for Win32 VK_* code (used by Controls tab & INI).
std::string KeyNameFromVK(uint32_t vk);

// Persists settings, radar position, and custom keybinds to demoanal.ini next to the DLL.
bool LoadSettingsFromIni(OverlaySettings& cfg);
bool SaveSettingsToIni(const OverlaySettings& cfg);

// Queries live Commander UAVs, deployed Motion Sonars, and RadialRadar zones (cached at ~5 Hz).
void QueryActiveUAVs(
    uintptr_t bf2142Base,
    const game::PlayerListResult& players,
    std::vector<ActiveUavZone>& out);

void RenderAll(
    OverlaySettings& cfg,
    const FrameSnapshot& snap,
    const aim::AimAnalyzer& analyzer,
    UIActionOutputs& outActions);

#ifndef DEMO_ONLY_BUILD
// Formats the full F10 diagnostic snapshot and optionally appends/writes to dump.txt next to the DLL.
std::string BuildDiagnosticDumpText(const OverlaySettings& cfg, const FrameSnapshot& snap, bool extendedObjScan = false);
bool WriteDiagnosticDumpFile(const OverlaySettings& cfg, const FrameSnapshot& snap, std::string& outPath);
#endif

} // namespace ui

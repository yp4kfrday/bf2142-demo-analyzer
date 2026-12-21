#pragma once

#include "aim_analyzer.h"
#include "game_state.h"
#include "math3d.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace ui {

struct OverlaySettings {
    bool showHUD = true;
    bool showHelp = false;
    bool scoreboardOpen = false;
#ifndef DEMO_ONLY_BUILD
    bool diagOpen = false;
#endif
    int espMode = 3;       // 0: Skeleton, 1: Box, 2: Both, 3: Off (cycled via F4)

    bool povEnabled = false;
    bool povActive = false;
    float povForwardOffset = 0.40f;
    int32_t povRestoreCamMode = 1;

    int laserMode = 0;     // 0: Target Beam, 1: Target Dot, 2: Off
    float laserLength = 40.0f;
    int radarMode = 0;     // 0: Full Map, 1: Target View, 2: Off
    bool showTelemetry = false; // Toggleable aim-telemetry sparkline & summary (F3)
    bool radarHasCustomPos = false;
    float radarPosX = 0.0f;
    float radarPosY = 0.0f;
    float fovScale = 1.0f;

    int32_t selectedTargetID = -1;
    uintptr_t selectedTargetAddr = 0;
    std::string selectedTargetName;
    bool hasSelectedTarget = false;

    int scoreboardCursorIdx = 0;
    std::vector<int32_t> flatOrder;

    std::string statusMsg;
    std::chrono::steady_clock::time_point statusUntil{};
    std::string lastDumpStatus;

    void SetStatus(const std::string& msg, float seconds = 3.0f) {
        statusMsg = msg;
        statusUntil = std::chrono::steady_clock::now() +
                      std::chrono::milliseconds(static_cast<int>(seconds * 1000.0f));
    }
};

struct FrameSnapshot {
    float screenW = 1280.0f;
    float screenH = 720.0f;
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
#ifndef DEMO_ONLY_BUILD
    std::vector<game::BoneDiagEntry> targetBoneDiag;
    uint32_t spottedEventHits = 0;
    uint32_t spottedLastTeam = 0;
    uint32_t spottedLastHudEventId = 0;
    uintptr_t hudMinimapPtr = 0;
    uint32_t hudMinimapTickCount = 0;
#endif
};

// Safely truncates UTF-8 string by codepoint count.
std::string TruncateUTF8(const std::string& s, size_t maxChars);

void RenderAll(
    OverlaySettings& cfg,
    const FrameSnapshot& snap,
    const aim::AimAnalyzer& analyzer,
    int32_t& outPickedTargetID,
    bool& outUserSwitchedTarget,
    bool& outRequestCloseScoreboard);

#ifndef DEMO_ONLY_BUILD
// Formats the full F10 diagnostic snapshot and optionally appends/writes to dump.txt next to the DLL.
std::string BuildDiagnosticDumpText(const OverlaySettings& cfg, const FrameSnapshot& snap);
bool WriteDiagnosticDumpFile(const OverlaySettings& cfg, const FrameSnapshot& snap, std::string& outPath);
#endif

} // namespace ui

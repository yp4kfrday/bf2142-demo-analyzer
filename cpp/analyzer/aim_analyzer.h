#pragma once

#include "game_state.h"
#include "math3d.h"
#include "raycast.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace aim {

struct KillFeedEntry {
    std::chrono::steady_clock::time_point time{};
    int32_t killerID = -1;
    uint32_t killerTeam = 0;
    std::string killerName;
    std::string victimName;
    int32_t victimID = -1;
    uint32_t victimTeam = 0;
    float distance = 0.0f;
    float aimAngle = -1.0f;
    bool inferredFromAim = false;
    bool involvesTarget = false;
};

struct AimTick {
    std::chrono::steady_clock::time_point time{};
    math3d::Vec3 lookDir{};
    int32_t enemyID = -1;
    std::string enemyName;
    float enemyDist = 0.0f;
    float angle = 0.0f;
    math3d::Vec3 enemyPos{};
};

enum class TelemetryEventType : uint8_t {
    Snap = 0,
    Lock = 1,
    Kill = 2
};

struct TelemetrySample {
    std::chrono::steady_clock::time_point time{};
    float minAngle = 999.0f;
    bool hasEnemy = false;
    float lookSpeedDegS = 0.0f;
    bool isAds = false;
    bool isLocking = false;
};

struct TelemetryEvent {
    std::chrono::steady_clock::time_point time{};
    TelemetryEventType type = TelemetryEventType::Snap;
    float value = 0.0f;
};

struct AimEventRecord {
    TelemetryEventType type = TelemetryEventType::Snap;
    int32_t actorId = -1;
    int32_t targetId = -1;
    float x = 0.0f;
    float z = 0.0f;
    bool hasAngle = false;
    float angleDeg = 0.0f;
    raycast::VisResult vis = raycast::VisResult::Unknown;
    std::string label;
};

class AimAnalyzer {
public:
    using EventCallback = std::function<void(const AimEventRecord&)>;

    AimAnalyzer() = default;
    ~AimAnalyzer();

    void SetEventCallback(EventCallback cb) { eventCallback_ = std::move(cb); }

    bool OpenLog(const std::string& logPath);
    void FlushAndClose();

    static math3d::Vec3 EnemyTrackPos(const game::PlayerInfo& enemy);
    static math3d::Vec3 EnemyHeadPos(const game::PlayerInfo& enemy);
    static float ClosestAimPoint(const game::PlayerInfo& target, const game::PlayerInfo& enemy, math3d::Vec3& outPt);
    static const game::PlayerInfo* FindClosestEnemy(
        const game::PlayerInfo* targetPlayer,
        const std::vector<game::PlayerInfo>& alivePlayers,
        math3d::Vec3& outAimPt,
        float& outMinAngle,
        float& outClosestDist);

    void PauseOnDeath(int32_t targetID, const std::string& targetName);
    void Reset(int32_t targetID, const std::string& targetName, const char* reason);
    void SetLosContext(uintptr_t bf2142Base, bool allowLos);
    void ProcessFrame(const game::PlayerInfo* targetPlayer, const game::PlayerInfo* closestEnemy, float minAngle, float closestDist, bool recordTelemetry = true);
    void TrackKills(
        const game::PlayerInfo* targetPlayer,
        const std::vector<game::PlayerInfo>& allPlayers,
        const game::PlayerInfo* closestEnemy,
        float minAngle,
        float closestDist);

    int SnapCount() const { return snapCount_; }
    int LockCount() const { return lockCount_; }
    int TrackedKillCount() const { return trackedKillCount_; }
    float MaxSnapAngle() const { return maxSnapAngle_; }
    float AdsSharePct() const {
        return (trackedAliveSec_ > 0.05f) ? (trackedAdsSec_ * 100.0f / trackedAliveSec_) : 0.0f;
    }
    float LastLookSpeedDegS() const { return lastLookSpeedDegS_; }
    bool IsLocking() const { return isLocking_; }
    float CurrentLockDuration() const { return currentLockDuration_; }
    bool WaitingRespawn() const { return waitingRespawn_; }
    const std::vector<KillFeedEntry>& KillFeed() const { return killFeed_; }
    const std::vector<TelemetrySample>& TelemetrySamples() const { return telemetrySamples_; }
    const std::vector<TelemetryEvent>& TelemetryEvents() const { return telemetryEvents_; }

private:
    struct PlayerKillState {
        bool isAlive = false;
        int32_t kills = 0;
        int32_t deaths = 0;
        uint32_t team = 0;
        std::string name;
        math3d::Vec3 lastPos{};
        bool hasLastPos = false;
        math3d::Vec3 lastLookDir{};
        bool hasLastLookDir = false;
        uintptr_t soldierPtr = 0;
        uintptr_t controlledPtr = 0;
    };

    struct RecentPlayerDeath {
        std::chrono::steady_clock::time_point time{};
        int32_t victimID = -1;
        uint32_t victimTeam = 0;
        std::string victimName;
        bool matched = false;
        math3d::Vec3 victimPos{};
        bool hasVictimPos = false;
        uintptr_t victimSoldierPtr = 0;
        uintptr_t victimControlledPtr = 0;
    };

    struct PendingKill {
        std::chrono::steady_clock::time_point time{};
        int32_t killerID = -1;
        uint32_t killerTeam = 0;
        std::string killerName;
        bool isTargetKiller = false;
        int32_t hintVictimID = -1;
        float hintAngle = 999.0f;
        math3d::Vec3 killerEye{};
        bool hasKillerEye = false;
        math3d::Vec3 killerLookDir{};
        bool hasKillerLookDir = false;
        uintptr_t killerSoldierPtr = 0;
        uintptr_t killerControlledPtr = 0;
    };

    struct RecentAimedEnemy {
        std::chrono::steady_clock::time_point time{};
        int32_t enemyID = -1;
        uint32_t enemyTeam = 0;
        std::string enemyName;
        float distance = 0.0f;
        float angle = 999.0f;
        math3d::Vec3 enemyPos{};
        bool hasEnemyPos = false;
        uintptr_t enemySoldierPtr = 0;
        uintptr_t enemyControlledPtr = 0;
    };

    void ClearKillTracking(bool clearGlobalAndFeed);
    raycast::VisResult CheckTargetEnemyLos(
        const math3d::Vec3& startEye,
        const math3d::Vec3& endPt,
        uintptr_t targetSoldier,
        uintptr_t targetControlled,
        uintptr_t enemySoldier,
        uintptr_t enemyControlled) const;
    void RecordKill(
        std::chrono::steady_clock::time_point now,
        int32_t killerID,
        uint32_t killerTeam,
        const std::string& killerName,
        const std::string& victimName,
        int32_t victimID,
        uint32_t victimTeam,
        float distance,
        float aimAngle,
        bool inferredFromAim,
        bool isTargetKiller,
        bool involvesTarget,
        raycast::VisResult vis,
        const math3d::Vec3& eventPos,
        bool hasEventPos);
    void WriteLog(const char* fmt, ...);
    void ClearLockState();
    void CheckSnap(std::chrono::steady_clock::time_point now, const game::PlayerInfo& target, const game::PlayerInfo* enemy);
    void StartLock(std::chrono::steady_clock::time_point now, const game::PlayerInfo& target, const game::PlayerInfo& enemy, float angle, float dist);
    void UpdateLock(std::chrono::steady_clock::time_point now, bool isNewTick, float tickDt, const game::PlayerInfo& target, const game::PlayerInfo* enemy, float angle, float dist);
    void FinalizeLock(std::chrono::steady_clock::time_point now, const std::string& targetName);

    FILE* logFile_ = nullptr;
    std::vector<AimTick> ticks_;

    math3d::Vec3 prevTargetLook_{};
    math3d::Vec3 prevTargetPos_{};
    math3d::Vec3 prevEnemyPos_{};
    int32_t prevEnemyID_ = -1;
    std::chrono::steady_clock::time_point lastTickTime_{};
    bool hasLastTickTime_ = false;
    bool hasPrevSample_ = false;

    int32_t currentTargetID_ = -1;
    std::string currentTargetName_;
    bool waitingRespawn_ = false;

    int snapCount_ = 0;
    int lockCount_ = 0;
    float maxSnapAngle_ = 0.0f;
    std::chrono::steady_clock::time_point lastSnapTime_{};
    bool hasLastSnapTime_ = false;
    int32_t lastSnapEnemyID_ = -1;

    bool isLocking_ = false;
    int32_t lockEnemyID_ = -1;
    std::string lockEnemyName_;
    float lockEnemyDist_ = 0.0f;
    math3d::Vec3 lockStartPos_{};
    math3d::Vec3 lockPrevEnemyPos_{};
    math3d::Vec3 lockStartTargetPos_{};
    math3d::Vec3 lockPrevTargetLook_{};
    float lockMaxMoved_ = 0.0f;
    float lockEnemyPath_ = 0.0f;
    float lockTargetMoved_ = 0.0f;
    float lockTargetAimMoved_ = 0.0f;
    float lockActiveDuration_ = 0.0f;
    int lockActiveTicks_ = 0;
    std::vector<float> lockAngles_;
    int lockMissFrames_ = 0;
    float currentLockDuration_ = 0.0f;
    float currentZoomFactor_ = 1.0f;
    float lockMinZoomFactor_ = 1.0f;
    math3d::Vec3 lockLastTargetEye_{};
    math3d::Vec3 lockLastEnemyPt_{};
    uintptr_t lockTargetSoldierPtr_ = 0;
    uintptr_t lockTargetControlledPtr_ = 0;
    uintptr_t lockEnemySoldierPtr_ = 0;
    uintptr_t lockEnemyControlledPtr_ = 0;

    uintptr_t losBf2142Base_ = 0;
    bool losAllowed_ = false;

    bool hasSeededGlobalKills_ = false;
    int32_t killTrackTargetID_ = -1;
    std::unordered_map<int32_t, PlayerKillState> prevPlayerStates_;
    std::vector<RecentPlayerDeath> recentDeaths_;
    std::vector<RecentAimedEnemy> recentAimed_;
    std::vector<PendingKill> pendingKills_;
    std::vector<KillFeedEntry> killFeed_;

    // Rolling 5s telemetry sparkline & per-player summary counters
    std::vector<TelemetrySample> telemetrySamples_;
    std::vector<TelemetryEvent> telemetryEvents_;
    std::chrono::steady_clock::time_point lastTelemetrySampleTime_{};
    bool hasLastTelemetrySample_ = false;
    std::chrono::steady_clock::time_point lastAliveFrameTime_{};
    bool hasLastAliveFrame_ = false;
    int trackedKillCount_ = 0;
    float trackedAliveSec_ = 0.0f;
    float trackedAdsSec_ = 0.0f;
    float lastLookSpeedDegS_ = 0.0f;
    bool telemetryEnabled_ = true;
    EventCallback eventCallback_;
};

} // namespace aim

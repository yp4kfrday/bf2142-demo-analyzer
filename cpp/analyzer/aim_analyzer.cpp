#include "aim_analyzer.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <ctime>

namespace aim {

namespace {

void FormatWallClock(char* buf, size_t bufSize, bool fullDate) {
    std::time_t t = std::time(nullptr);
    std::tm tmBuf{};
    localtime_s(&tmBuf, &t);
    std::strftime(buf, bufSize, fullDate ? "%Y-%m-%d %H:%M:%S" : "%H:%M:%S", &tmBuf);
}

void FormatZoomLogTag(float zoomFactor, char* buf, size_t bufSize) {
    if (zoomFactor >= 0.05f && zoomFactor < 0.95f) {
        const float mag = 1.0f / zoomFactor;
        std::snprintf(buf, bufSize, " [%s %.1fx]", (mag >= 3.0f) ? "SCOPE" : "ADS", mag);
    } else if (bufSize > 0) {
        buf[0] = '\0';
    }
}

const char* FormatLosLogTag(raycast::VisResult vis) {
    switch (vis) {
        case raycast::VisResult::Visible:  return " [VISIBLE]";
        case raycast::VisResult::Occluded: return " [BEHIND WALL]";
        case raycast::VisResult::Unknown:
        default:                           return "";
    }
}

} // namespace

AimAnalyzer::~AimAnalyzer() {
    FlushAndClose();
}

bool AimAnalyzer::OpenLog(const std::string& logPath) {
    FlushAndClose();
    logFile_ = std::fopen(logPath.c_str(), "a");
    if (!logFile_) {
        return false;
    }
    char ts[32] = {};
    FormatWallClock(ts, sizeof(ts), true);
    std::fprintf(logFile_, "\n[%s] === BF2142 Internal Demo Analyzer Started ===\n", ts);
    std::fflush(logFile_);
    return true;
}

void AimAnalyzer::FlushAndClose() {
    if (logFile_) {
        if (isLocking_ && !currentTargetName_.empty()) {
            FinalizeLock(std::chrono::steady_clock::now(), currentTargetName_);
        }
        std::fflush(logFile_);
        std::fclose(logFile_);
        logFile_ = nullptr;
    }
}

void AimAnalyzer::WriteLog(const char* fmt, ...) {
    if (!logFile_) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    std::vfprintf(logFile_, fmt, args);
    va_end(args);
    std::fflush(logFile_);
}

math3d::Vec3 AimAnalyzer::EnemyTrackPos(const game::PlayerInfo& enemy) {
    if (enemy.hasWorldPos) {
        return enemy.worldPos;
    }
    return enemy.eyePos;
}

math3d::Vec3 AimAnalyzer::EnemyHeadPos(const game::PlayerInfo& enemy) {
    if (enemy.hasWorldPos) {
        if (enemy.hasPose && math3d::Vec3Dist(enemy.eyePos, enemy.headPos) < 1.5f) {
            return enemy.eyePos;
        }
        return enemy.headPos;
    }
    return enemy.eyePos;
}

float AimAnalyzer::ClosestAimPoint(const game::PlayerInfo& target, const game::PlayerInfo& enemy, math3d::Vec3& outPt) {
    const math3d::Vec3 headPos = EnemyHeadPos(enemy);
    const math3d::Vec3 toHead{
        headPos.x - target.eyePos.x,
        headPos.y - target.eyePos.y,
        headPos.z - target.eyePos.z
    };
    outPt = headPos;
    float bestAng = math3d::AngleBetweenDeg(target.lookDir, toHead);

    if (!enemy.inVehicle && (enemy.hasWorldPos || enemy.hasPose)) {
        float bodyY = headPos.y - 0.55f;
        if (enemy.hasWorldPos) {
            bodyY = enemy.feetPos.y + (headPos.y - enemy.feetPos.y) * 0.62f;
        }
        const math3d::Vec3 bodyPos{headPos.x, bodyY, headPos.z};
        const math3d::Vec3 toBody{
            bodyPos.x - target.eyePos.x,
            bodyPos.y - target.eyePos.y,
            bodyPos.z - target.eyePos.z
        };
        const float angBody = math3d::AngleBetweenDeg(target.lookDir, toBody);
        if (angBody < bestAng) {
            bestAng = angBody;
            outPt = bodyPos;
        }
    }
    return bestAng;
}

const game::PlayerInfo* AimAnalyzer::FindClosestEnemy(
    const game::PlayerInfo* targetPlayer,
    const std::vector<game::PlayerInfo>& alivePlayers,
    math3d::Vec3& outAimPt,
    float& outMinAngle,
    float& outClosestDist) {
    outMinAngle = 999.0f;
    outClosestDist = 0.0f;
    outAimPt = {};
    if (!targetPlayer || !targetPlayer->isAlive || !targetPlayer->hasPose) {
        return nullptr;
    }

    const game::PlayerInfo* closest = nullptr;
    for (const auto& p : alivePlayers) {
        if (!p.isAlive || p.id == targetPlayer->id) {
            continue;
        }
        if (targetPlayer->team != 0 && p.team == targetPlayer->team) {
            continue;
        }
        if (!p.hasWorldPos && !p.hasPose) {
            continue;
        }

        math3d::Vec3 aimPt{};
        const float ang = ClosestAimPoint(*targetPlayer, p, aimPt);
        if (ang < outMinAngle) {
            outMinAngle = ang;
            outAimPt = aimPt;
            closest = &p;
            outClosestDist = math3d::Vec3Dist(EnemyTrackPos(p), targetPlayer->eyePos);
        }
    }
    return closest;
}

void AimAnalyzer::ClearLockState() {
    isLocking_ = false;
    lockAngles_.clear();
    lockMissFrames_ = 0;
    lockActiveDuration_ = 0.0f;
    lockActiveTicks_ = 0;
    lockMaxMoved_ = 0.0f;
    lockEnemyPath_ = 0.0f;
    lockTargetMoved_ = 0.0f;
    lockTargetAimMoved_ = 0.0f;
    currentLockDuration_ = 0.0f;
    lockMinZoomFactor_ = 1.0f;
}

void AimAnalyzer::SetLosContext(uintptr_t bf2142Base, bool allowLos) {
    losBf2142Base_ = bf2142Base;
    losAllowed_ = allowLos;
}

raycast::VisResult AimAnalyzer::CheckTargetEnemyLos(
    const math3d::Vec3& startEye,
    const math3d::Vec3& endPt,
    uintptr_t targetSoldier,
    uintptr_t targetControlled,
    uintptr_t enemySoldier,
    uintptr_t enemyControlled) const {
    if (!losAllowed_ || losBf2142Base_ == 0 || raycast::IsDisabledByFault()) {
        return raycast::VisResult::Unknown;
    }
    raycast::EngineContext ctx{};
    if (!raycast::ResolveContext(losBf2142Base_, ctx)) {
        return raycast::VisResult::Unknown;
    }
    raycast::RayFilter filter{};
    filter.mask = raycast::kCollisionMaskSolid;
    filter.ignoreA0 = targetSoldier;
    filter.ignoreA1 = targetControlled;
    filter.ignoreB0 = enemySoldier;
    filter.ignoreB1 = enemyControlled;
    return raycast::CheckLineOfSight(ctx, startEye, endPt, filter);
}

void AimAnalyzer::PauseOnDeath(int32_t targetID, const std::string& targetName) {
    FinalizeLock(std::chrono::steady_clock::now(), targetName);
    ticks_.clear();
    hasPrevSample_ = false;
    prevEnemyID_ = -1;
    hasLastTickTime_ = false;
    hasLastAliveFrame_ = false;
    lastLookSpeedDegS_ = 0.0f;

    if (!waitingRespawn_ && targetID >= 0) {
        waitingRespawn_ = true;
        char ts[16] = {};
        FormatWallClock(ts, sizeof(ts), false);
        WriteLog("[%s] [WAITING RESPAWN] [%d] %s\n", ts, targetID, targetName.c_str());
    }
}

void AimAnalyzer::Reset(int32_t targetID, const std::string& targetName, const char* reason) {
    const std::string& prevName = currentTargetName_.empty() ? targetName : currentTargetName_;
    FinalizeLock(std::chrono::steady_clock::now(), prevName);

    ticks_.clear();
    hasPrevSample_ = false;
    prevTargetLook_ = {};
    prevTargetPos_ = {};
    prevEnemyPos_ = {};
    prevEnemyID_ = -1;
    hasLastTickTime_ = false;

    currentTargetID_ = targetID;
    currentTargetName_ = targetName;
    waitingRespawn_ = false;

    snapCount_ = 0;
    lockCount_ = 0;
    maxSnapAngle_ = 0.0f;
    hasLastSnapTime_ = false;
    lastSnapEnemyID_ = -1;

    ClearLockState();
    ClearKillTracking(false);

    telemetrySamples_.clear();
    telemetryEvents_.clear();
    hasLastTelemetrySample_ = false;
    hasLastAliveFrame_ = false;
    trackedKillCount_ = 0;
    trackedAliveSec_ = 0.0f;
    trackedAdsSec_ = 0.0f;
    lastLookSpeedDegS_ = 0.0f;

    char ts[16] = {};
    FormatWallClock(ts, sizeof(ts), false);
    WriteLog("[%s] --- %s: [%d] %s ---\n",
             ts, (reason && reason[0]) ? reason : "RESET",
             targetID, targetName.c_str());
}

void AimAnalyzer::ProcessFrame(const game::PlayerInfo* targetPlayer, const game::PlayerInfo* closestEnemy, float minAngle, float closestDist, bool recordTelemetry) {
    telemetryEnabled_ = recordTelemetry;
    if (!recordTelemetry) {
        if (!telemetrySamples_.empty()) telemetrySamples_.clear();
        if (!telemetryEvents_.empty()) telemetryEvents_.clear();
        hasLastTelemetrySample_ = false;
        hasLastAliveFrame_ = false;
        lastLookSpeedDegS_ = 0.0f;
    }

    if (!targetPlayer || !targetPlayer->isAlive || !targetPlayer->hasPose) {
        if (targetPlayer) {
            PauseOnDeath(targetPlayer->id, targetPlayer->name);
        } else if (currentTargetID_ >= 0) {
            PauseOnDeath(currentTargetID_, currentTargetName_);
        }
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (waitingRespawn_) {
        waitingRespawn_ = false;
        char ts[16] = {};
        FormatWallClock(ts, sizeof(ts), false);
        WriteLog("[%s] [RESPAWNED] [%d] %s\n", ts, targetPlayer->id, targetPlayer->name.c_str());
    }
    currentTargetID_ = targetPlayer->id;
    currentTargetName_ = targetPlayer->name;
    currentZoomFactor_ = targetPlayer->zoomFactor;

    math3d::Vec3 enemyPos{};
    bool enemyChanged = false;
    if (closestEnemy) {
        enemyPos = EnemyTrackPos(*closestEnemy);
        enemyChanged = (closestEnemy->id != prevEnemyID_) ||
                       (math3d::Vec3Dist(prevEnemyPos_, enemyPos) > 0.005f);
    }

    const float lookDelta = hasPrevSample_ ? math3d::AngleBetweenDeg(prevTargetLook_, targetPlayer->lookDir) : 0.0f;
    const float posDelta = hasPrevSample_ ? math3d::Vec3Dist(prevTargetPos_, targetPlayer->eyePos) : 0.0f;
    const bool isNewTick = !hasPrevSample_ || lookDelta > 0.005f || posDelta > 0.005f || enemyChanged;

    float tickDt = 0.0f;
    if (isNewTick) {
        if (hasLastTickTime_) {
            tickDt = std::chrono::duration<float>(now - lastTickTime_).count();
            if (tickDt > 0.15f) tickDt = 0.15f;
            if (tickDt < 0.0f) tickDt = 0.0f;
        }
        lastTickTime_ = now;
        hasLastTickTime_ = true;
        prevTargetLook_ = targetPlayer->lookDir;
        prevTargetPos_ = targetPlayer->eyePos;
        hasPrevSample_ = true;
        if (closestEnemy) {
            prevEnemyPos_ = enemyPos;
            prevEnemyID_ = closestEnemy->id;
        } else {
            prevEnemyID_ = -1;
        }
    }

    if (isNewTick && closestEnemy && closestDist >= 1.5f && closestDist <= 220.0f) {
        AimTick tick{};
        tick.time = now;
        tick.lookDir = targetPlayer->lookDir;
        tick.enemyID = closestEnemy->id;
        tick.enemyName = closestEnemy->name;
        tick.enemyDist = closestDist;
        tick.angle = minAngle;
        tick.enemyPos = enemyPos;
        ticks_.push_back(std::move(tick));
        if (ticks_.size() > 40) {
            ticks_.erase(ticks_.begin(), ticks_.begin() + (ticks_.size() - 40));
        }
        CheckSnap(now, *targetPlayer, closestEnemy);
    }

    UpdateLock(now, isNewTick, tickDt, *targetPlayer, closestEnemy, minAngle, closestDist);

    if (recordTelemetry) {
        const bool isAds = (targetPlayer->zoomFactor >= 0.05f && targetPlayer->zoomFactor < 0.95f);
        if (hasLastAliveFrame_) {
            float frameDt = std::chrono::duration<float>(now - lastAliveFrameTime_).count();
            if (frameDt > 0.0f && frameDt <= 0.25f) {
                trackedAliveSec_ += frameDt;
                if (isAds) {
                    trackedAdsSec_ += frameDt;
                }
            }
        }
        lastAliveFrameTime_ = now;
        hasLastAliveFrame_ = true;

        if (isNewTick && tickDt > 0.002f) {
            lastLookSpeedDegS_ = std::min(720.0f, lookDelta / tickDt);
        } else if (!isNewTick && hasLastTickTime_) {
            const float sinceTick = std::chrono::duration<float>(now - lastTickTime_).count();
            if (sinceTick > 0.12f) {
                lastLookSpeedDegS_ = 0.0f;
            }
        }

        const bool dueForSample = !hasLastTelemetrySample_ ||
                                  std::chrono::duration<float>(now - lastTelemetrySampleTime_).count() >= 0.033f;
        if (isNewTick || dueForSample) {
            TelemetrySample s{};
            s.time = now;
            s.hasEnemy = (closestEnemy != nullptr && closestDist >= 0.5f && closestDist <= 250.0f && minAngle < 180.0f);
            s.minAngle = s.hasEnemy ? minAngle : 999.0f;
            s.lookSpeedDegS = lastLookSpeedDegS_;
            s.isAds = isAds;
            s.isLocking = isLocking_;
            telemetrySamples_.push_back(s);
            lastTelemetrySampleTime_ = now;
            hasLastTelemetrySample_ = true;
        }

        telemetrySamples_.erase(
            std::remove_if(telemetrySamples_.begin(), telemetrySamples_.end(), [&](const TelemetrySample& s) {
                return std::chrono::duration<float>(now - s.time).count() > 5.5f;
            }),
            telemetrySamples_.end());
        if (telemetrySamples_.size() > 240) {
            telemetrySamples_.erase(telemetrySamples_.begin(), telemetrySamples_.begin() + (telemetrySamples_.size() - 240));
        }

        telemetryEvents_.erase(
            std::remove_if(telemetryEvents_.begin(), telemetryEvents_.end(), [&](const TelemetryEvent& e) {
                return std::chrono::duration<float>(now - e.time).count() > 5.5f;
            }),
            telemetryEvents_.end());
    }
}

void AimAnalyzer::CheckSnap(std::chrono::steady_clock::time_point now, const game::PlayerInfo& target, const game::PlayerInfo* enemy) {
    const int n = static_cast<int>(ticks_.size());
    if (n < 2) {
        return;
    }
    const AimTick& curTick = ticks_[n - 1];
    if (curTick.angle > 1.5f || curTick.enemyDist < 2.0f || curTick.enemyDist > 200.0f) {
        return;
    }

    int bestIdx = -1;
    float maxDelta = 0.0f;
    float bestSpeed = 0.0f;
    const int minLookback = (n - 12 > 0) ? (n - 12) : 0;

    for (int i = n - 2; i >= minLookback; --i) {
        const AimTick& prev = ticks_[i];
        if (prev.enemyID != curTick.enemyID) {
            continue;
        }
        const float dtSec = std::chrono::duration<float>(curTick.time - prev.time).count();
        if (dtSec <= 0.0f || dtSec > 0.55f) {
            continue;
        }
        if (prev.angle < 3.0f) {
            continue;
        }
        const float delta = prev.angle - curTick.angle;
        if (delta < 2.5f) {
            continue;
        }
        const float effDt = (dtSec < 0.01f) ? 0.01f : dtSec;
        const float angVel = delta / effDt;
        if (angVel < 15.0f) {
            continue;
        }
        if (delta > maxDelta) {
            maxDelta = delta;
            bestSpeed = angVel;
            bestIdx = i;
        }
    }

    if (bestIdx >= 0) {
        if (hasLastSnapTime_ && curTick.enemyID == lastSnapEnemyID_ &&
            std::chrono::duration<float>(now - lastSnapTime_).count() < 0.5f) {
            return;
        }

        const AimTick& prevTick = ticks_[bestIdx];
        const int ticksCount = (n - 1) - bestIdx;

        ++snapCount_;
        if (maxDelta > maxSnapAngle_) {
            maxSnapAngle_ = maxDelta;
        }
        lastSnapTime_ = now;
        hasLastSnapTime_ = true;
        lastSnapEnemyID_ = curTick.enemyID;
        if (telemetryEnabled_) {
            telemetryEvents_.push_back({now, TelemetryEventType::Snap, maxDelta});
        }

        raycast::VisResult vis = raycast::VisResult::Unknown;
        if (enemy && target.hasPose) {
            const math3d::Vec3 endPt = EnemyHeadPos(*enemy);
            vis = CheckTargetEnemyLos(target.eyePos, endPt,
                                      target.soldierPtr, target.controlledPtr,
                                      enemy->soldierPtr, enemy->controlledPtr);
        }

        char ts[16] = {};
        FormatWallClock(ts, sizeof(ts), false);
        char zoomTag[32] = {};
        FormatZoomLogTag(currentZoomFactor_, zoomTag, sizeof(zoomTag));
        const char* losTag = FormatLosLogTag(vis);
        const int distInt = static_cast<int>(std::lround(curTick.enemyDist));
        WriteLog("[%s] [SNAP] %s -> %s: %.2f deg -> %.2f deg (delta +%.2f deg in %d ticks, %.0f deg/s, dist %dm)%s%s\n",
                 ts, target.name.c_str(), curTick.enemyName.c_str(),
                 prevTick.angle, curTick.angle, maxDelta, ticksCount, bestSpeed, distInt, zoomTag, losTag);

        if (eventCallback_) {
            AimEventRecord ev{};
            ev.type = TelemetryEventType::Snap;
            ev.actorId = target.id;
            ev.targetId = curTick.enemyID;
            const math3d::Vec3 actorPos = target.hasWorldPos ? target.worldPos : target.eyePos;
            ev.x = actorPos.x;
            ev.z = actorPos.z;
            ev.hasAngle = true;
            ev.angleDeg = maxDelta;
            ev.vis = vis;
            char lbl[192] = {};
            std::snprintf(lbl, sizeof(lbl), "%s -> %s: %.1f->%.1f deg (%dm)",
                          target.name.c_str(), curTick.enemyName.c_str(),
                          prevTick.angle, curTick.angle, distInt);
            ev.label = lbl;
            eventCallback_(ev);
        }
    }
}

void AimAnalyzer::StartLock(std::chrono::steady_clock::time_point /*now*/, const game::PlayerInfo& target, const game::PlayerInfo& enemy, float angle, float dist) {
    const math3d::Vec3 ePos = EnemyTrackPos(enemy);
    isLocking_ = true;
    lockEnemyID_ = enemy.id;
    lockEnemyName_ = enemy.name;
    lockEnemyDist_ = dist;
    lockStartPos_ = ePos;
    lockPrevEnemyPos_ = ePos;
    lockStartTargetPos_ = target.eyePos;
    lockPrevTargetLook_ = target.lookDir;
    lockMaxMoved_ = 0.0f;
    lockEnemyPath_ = 0.0f;
    lockTargetMoved_ = 0.0f;
    lockTargetAimMoved_ = 0.0f;
    lockActiveDuration_ = 0.0f;
    lockActiveTicks_ = 1;
    lockAngles_.assign(1, angle);
    lockMissFrames_ = 0;
    currentLockDuration_ = 0.0f;
    lockMinZoomFactor_ = target.zoomFactor;
    lockLastTargetEye_ = target.eyePos;
    lockLastEnemyPt_ = EnemyHeadPos(enemy);
    lockTargetSoldierPtr_ = target.soldierPtr;
    lockTargetControlledPtr_ = target.controlledPtr;
    lockEnemySoldierPtr_ = enemy.soldierPtr;
    lockEnemyControlledPtr_ = enemy.controlledPtr;
}

void AimAnalyzer::UpdateLock(std::chrono::steady_clock::time_point now, bool isNewTick, float tickDt, const game::PlayerInfo& target, const game::PlayerInfo* enemy, float angle, float dist) {
    if (!enemy || !enemy->isAlive || angle > 1.8f || dist < 1.5f || dist > 250.0f) {
        if (isLocking_) {
            ++lockMissFrames_;
            if (lockMissFrames_ > 3 || !enemy || !enemy->isAlive) {
                FinalizeLock(now, target.name);
            }
        }
        return;
    }

    lockMissFrames_ = 0;
    if (!isLocking_) {
        if (isNewTick) {
            StartLock(now, target, *enemy, angle, dist);
        }
        return;
    }

    if (enemy->id != lockEnemyID_) {
        FinalizeLock(now, target.name);
        if (isNewTick) {
            StartLock(now, target, *enemy, angle, dist);
        }
        return;
    }

    if (!isNewTick) {
        return;
    }

    const math3d::Vec3 ePos = EnemyTrackPos(*enemy);
    lockEnemyDist_ = dist;
    ++lockActiveTicks_;
    lockActiveDuration_ += tickDt;
    currentLockDuration_ = lockActiveDuration_;

    if (angle <= 1.5f) {
        lockAngles_.push_back(angle);
    }

    const float stepEnemy = math3d::Vec3Dist(lockPrevEnemyPos_, ePos);
    if (stepEnemy > 0.01f && stepEnemy < 15.0f) {
        lockEnemyPath_ += stepEnemy;
    }
    lockPrevEnemyPos_ = ePos;

    const float moved = math3d::Vec3Dist(lockStartPos_, ePos);
    if (moved > lockMaxMoved_ && moved < 100.0f) {
        lockMaxMoved_ = moved;
    }

    const float tMoved = math3d::Vec3Dist(lockStartTargetPos_, target.eyePos);
    if (tMoved > lockTargetMoved_ && tMoved < 100.0f) {
        lockTargetMoved_ = tMoved;
    }

    if (target.zoomFactor < lockMinZoomFactor_) {
        lockMinZoomFactor_ = target.zoomFactor;
    }
    const float aimStep = math3d::AngleBetweenDeg(lockPrevTargetLook_, target.lookDir);
    if (aimStep > 0.01f && aimStep < 30.0f) {
        lockTargetAimMoved_ += aimStep;
    }
    lockPrevTargetLook_ = target.lookDir;
    lockLastTargetEye_ = target.eyePos;
    lockLastEnemyPt_ = EnemyHeadPos(*enemy);
    lockTargetSoldierPtr_ = target.soldierPtr;
    lockTargetControlledPtr_ = target.controlledPtr;
    lockEnemySoldierPtr_ = enemy->soldierPtr;
    lockEnemyControlledPtr_ = enemy->controlledPtr;
}

void AimAnalyzer::FinalizeLock(std::chrono::steady_clock::time_point /*now*/, const std::string& targetName) {
    if (!isLocking_) {
        return;
    }
    const float duration = lockActiveDuration_;
    if (duration >= 0.40f && lockActiveTicks_ >= 5 && lockAngles_.size() >= 4 &&
        lockEnemyDist_ >= 1.5f && lockEnemyDist_ <= 250.0f) {
        float sum = 0.0f;
        for (float ang : lockAngles_) {
            sum += ang;
        }
        const float avgAngle = sum / static_cast<float>(lockAngles_.size());

        const bool enemyMoving = (lockMaxMoved_ >= 0.45f) || (lockEnemyPath_ >= 0.75f);
        const bool aimTracking = (lockTargetAimMoved_ >= 0.8f);
        const bool targetStrafeLock = (lockTargetMoved_ >= 1.0f && lockTargetAimMoved_ >= 1.0f && avgAngle <= 1.2f);

        if ((enemyMoving && aimTracking) || targetStrafeLock) {
            ++lockCount_;
            if (telemetryEnabled_) {
                telemetryEvents_.push_back({std::chrono::steady_clock::now(), TelemetryEventType::Lock, avgAngle});
            }
            const raycast::VisResult vis = CheckTargetEnemyLos(
                lockLastTargetEye_, lockLastEnemyPt_,
                lockTargetSoldierPtr_, lockTargetControlledPtr_,
                lockEnemySoldierPtr_, lockEnemyControlledPtr_);
            char ts[16] = {};
            FormatWallClock(ts, sizeof(ts), false);
            char zoomTag[32] = {};
            FormatZoomLogTag(lockMinZoomFactor_, zoomTag, sizeof(zoomTag));
            const char* losTag = FormatLosLogTag(vis);
            WriteLog("[%s] [LOCK] %s -> %s: avg %.2f deg for %.2fs (enemy moved %.1fm, aim rot %.1f deg, dist %.0fm)%s%s\n",
                     ts, targetName.c_str(), lockEnemyName_.c_str(),
                     avgAngle, duration, lockMaxMoved_, lockTargetAimMoved_, lockEnemyDist_, zoomTag, losTag);

            if (eventCallback_) {
                AimEventRecord ev{};
                ev.type = TelemetryEventType::Lock;
                ev.actorId = currentTargetID_;
                ev.targetId = lockEnemyID_;
                ev.x = lockLastTargetEye_.x;
                ev.z = lockLastTargetEye_.z;
                ev.hasAngle = true;
                ev.angleDeg = avgAngle;
                ev.vis = vis;
                char lbl[192] = {};
                std::snprintf(lbl, sizeof(lbl), "%s -> %s: avg %.2f deg for %.2fs (%.0fm)",
                              targetName.c_str(), lockEnemyName_.c_str(),
                              avgAngle, duration, lockEnemyDist_);
                ev.label = lbl;
                eventCallback_(ev);
            }
        }
    }
    ClearLockState();
}

void AimAnalyzer::ClearKillTracking(bool clearGlobalAndFeed) {
    recentAimed_.clear();
    if (clearGlobalAndFeed) {
        hasSeededGlobalKills_ = false;
        killTrackTargetID_ = -1;
        prevPlayerStates_.clear();
        recentDeaths_.clear();
        pendingKills_.clear();
        killFeed_.clear();
    }
}

void AimAnalyzer::RecordKill(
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
    bool hasEventPos) {
    KillFeedEntry entry{};
    entry.time = now;
    entry.killerID = killerID;
    entry.killerTeam = killerTeam;
    entry.killerName = killerName;
    entry.victimName = victimName;
    entry.victimID = victimID;
    entry.victimTeam = victimTeam;
    entry.distance = distance;
    entry.aimAngle = aimAngle;
    entry.inferredFromAim = inferredFromAim;
    entry.involvesTarget = involvesTarget;
    killFeed_.push_back(entry);
    if (killFeed_.size() > 8) {
        killFeed_.erase(killFeed_.begin());
    }

    if (eventCallback_) {
        AimEventRecord ev{};
        ev.type = TelemetryEventType::Kill;
        ev.actorId = killerID;
        ev.targetId = victimID;
        if (hasEventPos && math3d::IsValidVec3(eventPos)) {
            ev.x = eventPos.x;
            ev.z = eventPos.z;
        }
        if (aimAngle >= 0.0f && aimAngle < 180.0f) {
            ev.hasAngle = true;
            ev.angleDeg = aimAngle;
        }
        ev.vis = vis;
        char lbl[192] = {};
        if (distance > 0.5f) {
            std::snprintf(lbl, sizeof(lbl), "%s -> %s (%s%.0fm)",
                          killerName.c_str(), victimName.c_str(),
                          inferredFromAim ? "~" : "", distance);
        } else {
            std::snprintf(lbl, sizeof(lbl), "%s -> %s",
                          killerName.c_str(), victimName.c_str());
        }
        ev.label = lbl;
        eventCallback_(ev);
    }

    // Keep aim_log.txt, telemetry kill markers, and TrackedKillCount focused on the watched target
    if (!isTargetKiller) {
        return;
    }

    ++trackedKillCount_;
    if (telemetryEnabled_) {
        telemetryEvents_.push_back({now, TelemetryEventType::Kill, distance});
    }

    char ts[16] = {};
    FormatWallClock(ts, sizeof(ts), false);
    char zoomTag[32] = {};
    FormatZoomLogTag(currentZoomFactor_, zoomTag, sizeof(zoomTag));
    const char* losTag = FormatLosLogTag(vis);
    const char* approx = inferredFromAim ? "~" : "";
    if (distance > 0.5f && aimAngle >= 0.0f && aimAngle < 90.0f) {
        WriteLog("[%s] [KILL] %s -> %s (%s%.0fm, %s %.1f deg)%s%s\n",
                 ts, killerName.c_str(), victimName.c_str(),
                 approx, distance, inferredFromAim ? "aimed" : "ang", aimAngle, zoomTag, losTag);
    } else if (distance > 0.5f) {
        WriteLog("[%s] [KILL] %s -> %s (%s%.0fm)%s%s\n",
                 ts, killerName.c_str(), victimName.c_str(), approx, distance, zoomTag, losTag);
    } else {
        WriteLog("[%s] [KILL] %s -> %s%s%s\n",
                 ts, killerName.c_str(), victimName.c_str(), zoomTag, losTag);
    }
}

void AimAnalyzer::TrackKills(
    const game::PlayerInfo* targetPlayer,
    const std::vector<game::PlayerInfo>& allPlayers,
    const game::PlayerInfo* closestEnemy,
    float minAngle,
    float closestDist) {
    const auto now = std::chrono::steady_clock::now();

    // Prune expired visible kill-feed entries (> 10.5s; UI displays for 10.0s with 2.0s fade-out)
    killFeed_.erase(
        std::remove_if(killFeed_.begin(), killFeed_.end(), [&](const KillFeedEntry& e) {
            return std::chrono::duration<float>(now - e.time).count() > 10.5f;
        }),
        killFeed_.end());

    if (allPlayers.empty()) {
        return;
    }

    const int32_t watchedID = targetPlayer ? targetPlayer->id : -1;
    if (targetPlayer) {
        currentZoomFactor_ = targetPlayer->zoomFactor;
    }
    if (watchedID != killTrackTargetID_) {
        recentAimed_.clear();
        killTrackTargetID_ = watchedID;
    }

    auto makeStateSnap = [](const game::PlayerInfo& p) {
        PlayerKillState st{};
        st.isAlive = p.isAlive;
        st.kills = p.kills;
        st.deaths = p.deaths;
        st.team = p.team;
        st.name = p.name.empty() ? ("ID " + std::to_string(p.id)) : p.name;
        if (p.isAlive && (p.hasWorldPos || p.hasPose)) {
            st.lastPos = EnemyHeadPos(p);
            st.hasLastPos = true;
            st.soldierPtr = p.soldierPtr;
            st.controlledPtr = p.controlledPtr;
        }
        if (p.hasPose && math3d::IsValidVec3(p.lookDir)) {
            st.lastLookDir = p.lookDir;
            st.hasLastLookDir = true;
        } else if (p.hasBodyForward && math3d::IsValidVec3(p.bodyForward)) {
            st.lastLookDir = p.bodyForward;
            st.hasLastLookDir = true;
        }
        return st;
    };

    // First-frame seed: record baseline without emitting false kills
    if (!hasSeededGlobalKills_) {
        prevPlayerStates_.clear();
        for (const auto& p : allPlayers) {
            prevPlayerStates_[p.id] = makeStateSnap(p);
        }
        hasSeededGlobalKills_ = true;
        return;
    }

    // Detect demo restart / rewind across all players (large negative jump < -3, > 5 in 1 frame,
    // or >= 3 players simultaneously dropping kills).
    int negDropPlayers = 0;
    bool massJump = false;
    for (const auto& p : allPlayers) {
        auto it = prevPlayerStates_.find(p.id);
        if (it == prevPlayerStates_.end()) continue;
        const int32_t kDelta = p.kills - it->second.kills;
        if (kDelta < -3 || kDelta > 5) {
            massJump = true;
            break;
        }
        if (kDelta < 0) {
            ++negDropPlayers;
        }
    }
    if (massJump || negDropPlayers >= 3) {
        ClearKillTracking(true);
        killTrackTargetID_ = watchedID;
        for (const auto& p : allPlayers) {
            prevPlayerStates_[p.id] = makeStateSnap(p);
        }
        hasSeededGlobalKills_ = true;
        return;
    }

    // 0. Maintain rolling 2.5s history of watched target's closely-aimed enemies (minAngle <= 6.0 deg)
    recentAimed_.erase(
        std::remove_if(recentAimed_.begin(), recentAimed_.end(), [&](const RecentAimedEnemy& ra) {
            return std::chrono::duration<float>(now - ra.time).count() > 2.5f;
        }),
        recentAimed_.end());

    if (targetPlayer && closestEnemy && minAngle <= 6.0f && closestDist >= 0.5f && closestDist <= 250.0f) {
        const std::string eName = closestEnemy->name.empty()
                                      ? ("ID " + std::to_string(closestEnemy->id))
                                      : closestEnemy->name;
        bool updated = false;
        const math3d::Vec3 aimEnemyPos = EnemyHeadPos(*closestEnemy);
        for (auto& ra : recentAimed_) {
            if (ra.enemyID == closestEnemy->id) {
                ra.time = now;
                ra.enemyTeam = closestEnemy->team;
                ra.enemyName = eName;
                ra.distance = closestDist;
                ra.angle = std::min(ra.angle, minAngle);
                ra.enemyPos = aimEnemyPos;
                ra.hasEnemyPos = math3d::IsValidVec3(aimEnemyPos);
                ra.enemySoldierPtr = closestEnemy->soldierPtr;
                ra.enemyControlledPtr = closestEnemy->controlledPtr;
                updated = true;
                break;
            }
        }
        if (!updated) {
            RecentAimedEnemy ra{};
            ra.time = now;
            ra.enemyID = closestEnemy->id;
            ra.enemyTeam = closestEnemy->team;
            ra.enemyName = eName;
            ra.distance = closestDist;
            ra.angle = minAngle;
            ra.enemyPos = aimEnemyPos;
            ra.hasEnemyPos = math3d::IsValidVec3(aimEnemyPos);
            ra.enemySoldierPtr = closestEnemy->soldierPtr;
            ra.enemyControlledPtr = closestEnemy->controlledPtr;
            recentAimed_.push_back(ra);
        }
    }

    // 1. Track deaths AND kill increments across ALL players on the server
    std::unordered_map<int32_t, bool> seenThisFrame;
    seenThisFrame.reserve(allPlayers.size());
    for (const auto& p : allPlayers) {
        seenThisFrame[p.id] = true;
        auto it = prevPlayerStates_.find(p.id);
        if (it == prevPlayerStates_.end()) {
            prevPlayerStates_[p.id] = makeStateSnap(p);
            continue;
        }

        PlayerKillState& prev = it->second;
        const std::string pName = p.name.empty()
                                      ? (prev.name.empty() ? ("ID " + std::to_string(p.id)) : prev.name)
                                      : p.name;

        // 1a. Death detection (isAlive true -> false or deaths increment)
        const bool aliveDrop = (prev.isAlive && !p.isAlive);
        const bool deathsInc = (p.deaths > prev.deaths && (p.deaths - prev.deaths) <= 2);
        if (aliveDrop || deathsInc) {
            bool alreadyRecorded = false;
            for (const auto& rd : recentDeaths_) {
                if (rd.victimID == p.id && std::chrono::duration<float>(now - rd.time).count() < 1.2f) {
                    alreadyRecorded = true;
                    break;
                }
            }
            if (!alreadyRecorded) {
                RecentPlayerDeath rd{};
                rd.time = now;
                rd.victimID = p.id;
                rd.victimTeam = p.team;
                rd.victimName = pName;
                if (p.hasWorldPos || p.hasPose) {
                    rd.victimPos = EnemyHeadPos(p);
                    rd.hasVictimPos = true;
                } else if (prev.hasLastPos) {
                    rd.victimPos = prev.lastPos;
                    rd.hasVictimPos = true;
                }
                rd.victimSoldierPtr = (p.soldierPtr != 0) ? p.soldierPtr : prev.soldierPtr;
                rd.victimControlledPtr = (p.controlledPtr != 0) ? p.controlledPtr : prev.controlledPtr;
                recentDeaths_.push_back(std::move(rd));
            }
        }

        // 1b. Kill increment detection for ANY player
        const int32_t kDelta = p.kills - prev.kills;
        if (kDelta > 0 && kDelta <= 5) {
            const bool isTargetKiller = (watchedID >= 0 && p.id == watchedID);
            math3d::Vec3 kOrigin{};
            bool hasKOrigin = false;
            if (p.hasPose) {
                kOrigin = p.eyePos;
                hasKOrigin = true;
            } else if (p.hasWorldPos) {
                kOrigin = EnemyHeadPos(p);
                hasKOrigin = true;
            } else if (prev.hasLastPos) {
                kOrigin = prev.lastPos;
                hasKOrigin = true;
            }
            math3d::Vec3 kLook{};
            bool hasKLook = false;
            if (p.hasPose && math3d::IsValidVec3(p.lookDir)) {
                kLook = p.lookDir;
                hasKLook = true;
            } else if (p.hasBodyForward && math3d::IsValidVec3(p.bodyForward)) {
                kLook = p.bodyForward;
                hasKLook = true;
            } else if (prev.hasLastLookDir) {
                kLook = prev.lastLookDir;
                hasKLook = true;
            }

            for (int32_t k = 0; k < kDelta; ++k) {
                PendingKill pk{};
                pk.time = now;
                pk.killerID = p.id;
                pk.killerTeam = p.team;
                pk.killerName = pName;
                pk.isTargetKiller = isTargetKiller;
                pk.killerEye = kOrigin;
                pk.hasKillerEye = hasKOrigin;
                pk.killerLookDir = kLook;
                pk.hasKillerLookDir = hasKLook;
                pk.killerSoldierPtr = (p.soldierPtr != 0) ? p.soldierPtr : prev.soldierPtr;
                pk.killerControlledPtr = (p.controlledPtr != 0) ? p.controlledPtr : prev.controlledPtr;
                if (isTargetKiller && closestEnemy) {
                    pk.hintVictimID = closestEnemy->id;
                    pk.hintAngle = minAngle;
                }
                pendingKills_.push_back(std::move(pk));
            }
        }

        // Update stored snapshot (small negative kDelta from revives updates baseline silently)
        prev.isAlive = p.isAlive;
        prev.kills = p.kills;
        prev.deaths = p.deaths;
        prev.team = p.team;
        prev.name = pName;
        if (p.isAlive && (p.hasWorldPos || p.hasPose)) {
            prev.lastPos = EnemyHeadPos(p);
            prev.hasLastPos = true;
            prev.soldierPtr = p.soldierPtr;
            prev.controlledPtr = p.controlledPtr;
        }
        if (p.hasPose && math3d::IsValidVec3(p.lookDir)) {
            prev.lastLookDir = p.lookDir;
            prev.hasLastLookDir = true;
        } else if (p.hasBodyForward && math3d::IsValidVec3(p.bodyForward)) {
            prev.lastLookDir = p.bodyForward;
            prev.hasLastLookDir = true;
        }
    }

    // Catch alive players who vanished from allPlayers this frame
    for (auto& kv : prevPlayerStates_) {
        if (kv.second.isAlive && seenThisFrame.find(kv.first) == seenThisFrame.end()) {
            kv.second.isAlive = false;
            bool alreadyRecorded = false;
            for (const auto& rd : recentDeaths_) {
                if (rd.victimID == kv.first && std::chrono::duration<float>(now - rd.time).count() < 1.2f) {
                    alreadyRecorded = true;
                    break;
                }
            }
            if (!alreadyRecorded) {
                RecentPlayerDeath rd{};
                rd.time = now;
                rd.victimID = kv.first;
                rd.victimTeam = kv.second.team;
                rd.victimName = kv.second.name.empty() ? ("ID " + std::to_string(kv.first)) : kv.second.name;
                rd.victimPos = kv.second.lastPos;
                rd.hasVictimPos = kv.second.hasLastPos;
                rd.victimSoldierPtr = kv.second.soldierPtr;
                rd.victimControlledPtr = kv.second.controlledPtr;
                recentDeaths_.push_back(std::move(rd));
            }
        }
    }

    // 2. Prune stale recent deaths (> 1.6s)
    recentDeaths_.erase(
        std::remove_if(recentDeaths_.begin(), recentDeaths_.end(), [&](const RecentPlayerDeath& rd) {
            return rd.matched || std::chrono::duration<float>(now - rd.time).count() > 1.6f;
        }),
        recentDeaths_.end());

    // 3. Match pending kills (for ANY player) against recent deaths within 1.5s window.
    for (auto it = pendingKills_.begin(); it != pendingKills_.end();) {
        const float age = std::chrono::duration<float>(now - it->time).count();

        int bestIdx = -1;
        float bestScore = 1e9f;
        float bestDist = 0.0f;
        float bestAngle = 999.0f;

        for (size_t i = 0; i < recentDeaths_.size(); ++i) {
            const auto& rd = recentDeaths_[i];
            if (rd.matched || rd.victimID == it->killerID) continue;
            const float dt = std::fabs(std::chrono::duration<float>(rd.time - it->time).count());
            if (dt > 1.5f) continue;

            // Strongly prefer opposing team (teamkills only if no enemy death fits)
            const bool sameTeam = (it->killerTeam != 0 && rd.victimTeam != 0 && it->killerTeam == rd.victimTeam);
            float dist = 0.0f;
            float ang = 999.0f;
            if (it->hasKillerEye && rd.hasVictimPos) {
                dist = math3d::Vec3Dist(it->killerEye, rd.victimPos);
                if (it->hasKillerLookDir && dist > 0.2f) {
                    const math3d::Vec3 toV{
                        rd.victimPos.x - it->killerEye.x,
                        rd.victimPos.y - it->killerEye.y,
                        rd.victimPos.z - it->killerEye.z
                    };
                    ang = math3d::AngleBetweenDeg(it->killerLookDir, toV);
                }
            }

            float score = 0.0f;
            if (it->isTargetKiller) {
                score = (ang < 180.0f ? ang : 90.0f) + dist * 0.005f;
                if (it->hintVictimID >= 0 && rd.victimID == it->hintVictimID && it->hintAngle < 15.0f) {
                    score -= 4.0f;
                }
            } else if (ang < 180.0f) {
                score = ang + dist * 0.08f + dt * 5.0f;
            } else {
                score = 45.0f + dist * 0.25f + dt * 10.0f;
            }
            if (sameTeam) {
                score += 200.0f;
            }

            if (score < bestScore) {
                bestScore = score;
                bestIdx = static_cast<int>(i);
                bestDist = dist;
                bestAngle = ang;
            }
        }

        if (bestIdx >= 0) {
            auto& matched = recentDeaths_[bestIdx];
            matched.matched = true;
            const bool involvesTarget = it->isTargetKiller || (watchedID >= 0 && matched.victimID == watchedID);
            raycast::VisResult vis = raycast::VisResult::Unknown;
            if (it->isTargetKiller && it->hasKillerEye && matched.hasVictimPos) {
                vis = CheckTargetEnemyLos(it->killerEye, matched.victimPos,
                                          it->killerSoldierPtr, it->killerControlledPtr,
                                          matched.victimSoldierPtr, matched.victimControlledPtr);
            }
            const bool hasEvPos = matched.hasVictimPos || it->hasKillerEye;
            const math3d::Vec3 evPos = matched.hasVictimPos ? matched.victimPos : it->killerEye;
            RecordKill(now, it->killerID, it->killerTeam, it->killerName,
                       matched.victimName, matched.victimID, matched.victimTeam,
                       bestDist, (bestAngle < 180.0f) ? bestAngle : -1.0f,
                       false, it->isTargetKiller, involvesTarget, vis, evPos, hasEvPos);
            it = pendingKills_.erase(it);
        } else if (it->isTargetKiller && age >= 0.65f) {
            // Fallback for watched target: most recent closely-aimed enemy within 2.5s
            int bestAimIdx = -1;
            float bestAimScore = 1e9f;
            for (size_t i = 0; i < recentAimed_.size(); ++i) {
                const auto& ra = recentAimed_[i];
                const float aimAge = std::chrono::duration<float>(now - ra.time).count();
                if (aimAge > 2.5f) continue;
                float score = ra.angle + aimAge * 2.5f;
                if (it->hintVictimID >= 0 && ra.enemyID == it->hintVictimID) {
                    score -= 1.5f;
                }
                if (score < bestAimScore) {
                    bestAimScore = score;
                    bestAimIdx = static_cast<int>(i);
                }
            }
            if (bestAimIdx >= 0) {
                const auto& ra = recentAimed_[bestAimIdx];
                raycast::VisResult vis = raycast::VisResult::Unknown;
                if (it->hasKillerEye && ra.hasEnemyPos) {
                    vis = CheckTargetEnemyLos(it->killerEye, ra.enemyPos,
                                              it->killerSoldierPtr, it->killerControlledPtr,
                                              ra.enemySoldierPtr, ra.enemyControlledPtr);
                }
                const bool hasEvPos = ra.hasEnemyPos || it->hasKillerEye;
                const math3d::Vec3 evPos = ra.hasEnemyPos ? ra.enemyPos : it->killerEye;
                RecordKill(now, it->killerID, it->killerTeam, it->killerName,
                           ra.enemyName, ra.enemyID, ra.enemyTeam,
                           ra.distance, ra.angle, true, true, true, vis, evPos, hasEvPos);
            } else {
                RecordKill(now, it->killerID, it->killerTeam, it->killerName,
                           "Unknown", -1, 0, 0.0f, -1.0f, false, true, true,
                           raycast::VisResult::Unknown, it->killerEye, it->hasKillerEye);
            }
            it = pendingKills_.erase(it);
        } else if (!it->isTargetKiller && age >= 0.85f) {
            RecordKill(now, it->killerID, it->killerTeam, it->killerName,
                       "Unknown", -1, 0, 0.0f, -1.0f, false, false, false,
                       raycast::VisResult::Unknown, it->killerEye, it->hasKillerEye);
            it = pendingKills_.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace aim

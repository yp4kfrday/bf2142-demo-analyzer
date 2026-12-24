#include "test_runner.h"
#include "aim_analyzer.h"

#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

using namespace aim;
using namespace game;
using namespace math3d;

namespace {

PlayerInfo MakePlayer(int32_t id, const char* name, uint32_t team, Vec3 pos, Vec3 lookDir = {0, 0, 1}) {
    PlayerInfo p{};
    p.id = id;
    p.name = name;
    p.team = team;
    p.isAlive = true;
    p.hasWorldPos = true;
    p.worldPos = pos;
    p.feetPos = {pos.x, pos.y - 1.0f, pos.z};
    p.headPos = {pos.x, pos.y + 0.62f, pos.z};
    p.hasPose = true;
    p.eyePos = {pos.x, pos.y + 0.47f, pos.z};
    p.lookDir = Vec3Normalize(lookDir);
    p.zoomFactor = 1.0f;
    return p;
}

Vec3 DirToward(const Vec3& from, const Vec3& to) {
    return Vec3Normalize({to.x - from.x, to.y - from.y, to.z - from.z});
}

} // namespace

TEST_CASE(FindClosestEnemyFiltering) {
    const PlayerInfo target = MakePlayer(1, "Watched", 1, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f});
    const PlayerInfo ally = MakePlayer(2, "Ally", 1, {0.0f, 0.0f, 10.0f});
    PlayerInfo deadEnemy = MakePlayer(3, "DeadEnemy", 2, {0.0f, 0.0f, 15.0f});
    deadEnemy.isAlive = false;
    const PlayerInfo farOffEnemy = MakePlayer(4, "SideEnemy", 2, {20.0f, 0.0f, 20.0f});
    const PlayerInfo aimedEnemy = MakePlayer(5, "AimedEnemy", 2, {0.5f, 0.0f, 30.0f});

    std::vector<PlayerInfo> alive = {target, ally, deadEnemy, farOffEnemy, aimedEnemy};
    Vec3 aimPt{};
    float minAng = 999.0f;
    float dist = 0.0f;
    const PlayerInfo* found = AimAnalyzer::FindClosestEnemy(&target, alive, aimPt, minAng, dist);

    EXPECT_TRUE(found != nullptr);
    EXPECT_EQ(found->id, 5);
    EXPECT_TRUE(minAng < 2.0f);
    EXPECT_NEAR(dist, 30.0f, 1.0f);
}

TEST_CASE(SnapDetectionAndCooldown) {
    AimAnalyzer analyzer;
    analyzer.Reset(1, "Watched", "UNIT TEST");

    PlayerInfo target = MakePlayer(1, "Watched", 1, {0.0f, 0.0f, 0.0f}, {0.25f, 0.0f, 1.0f});
    const PlayerInfo enemy = MakePlayer(2, "EnemyA", 2, {0.0f, 0.0f, 40.0f});

    // Tick 1: off-target (~14 deg)
    Vec3 aimPt{};
    float ang1 = AimAnalyzer::ClosestAimPoint(target, enemy, aimPt);
    float dist = Vec3Dist(enemy.worldPos, target.eyePos);
    EXPECT_TRUE(ang1 > 10.0f);
    analyzer.ProcessFrame(&target, &enemy, ang1, dist, true);

    std::this_thread::sleep_for(std::chrono::milliseconds(30));

    // Tick 2: snap directly onto enemy head (< 1.5 deg)
    target.lookDir = DirToward(target.eyePos, AimAnalyzer::EnemyHeadPos(enemy));
    float ang2 = AimAnalyzer::ClosestAimPoint(target, enemy, aimPt);
    EXPECT_TRUE(ang2 < 0.5f);
    analyzer.ProcessFrame(&target, &enemy, ang2, dist, true);

    EXPECT_EQ(analyzer.SnapCount(), 1);
    EXPECT_TRUE(analyzer.MaxSnapAngle() > 10.0f);
    EXPECT_FALSE(analyzer.TelemetryEvents().empty());
}

TEST_CASE(StaticZeroMovementLockIsFilteredOut) {
    AimAnalyzer analyzer;
    analyzer.Reset(1, "Watched", "UNIT TEST STATIC");

    PlayerInfo target = MakePlayer(1, "Watched", 1, {0.0f, 0.0f, 0.0f});
    const PlayerInfo enemy = MakePlayer(2, "StaticEnemy", 2, {0.0f, 0.0f, 35.0f});
    target.lookDir = DirToward(target.eyePos, AimAnalyzer::EnemyHeadPos(enemy));

    // Hold aim on completely stationary enemy while only twitching target position by tiny 0.01m
    for (int i = 0; i < 7; ++i) {
        target.eyePos.x = (i % 2 == 0) ? 0.0f : 0.01f;
        Vec3 pt{};
        const float ang = AimAnalyzer::ClosestAimPoint(target, enemy, pt);
        const float dist = Vec3Dist(enemy.worldPos, target.eyePos);
        analyzer.ProcessFrame(&target, &enemy, ang, dist, true);
        std::this_thread::sleep_for(std::chrono::milliseconds(75));
    }

    // Break lock (look away for > 3 frames)
    target.lookDir = {1.0f, 0.0f, 0.0f};
    for (int i = 0; i < 5; ++i) {
        analyzer.ProcessFrame(&target, &enemy, 90.0f, 35.0f, true);
    }

    // Must NOT count as a suspicious moving-target lock
    EXPECT_EQ(analyzer.LockCount(), 0);
}

TEST_CASE(MovingTargetLockDetected) {
    AimAnalyzer analyzer;
    analyzer.Reset(1, "Watched", "UNIT TEST LOCK");

    PlayerInfo target = MakePlayer(1, "Watched", 1, {0.0f, 0.0f, 0.0f});
    PlayerInfo enemy = MakePlayer(2, "Runner", 2, {-2.0f, 0.0f, 30.0f});

    // Enemy strafes 3.0m sideways across 7 ticks (~0.5s total) while target tracks perfectly
    for (int i = 0; i < 7; ++i) {
        const float ex = -2.0f + static_cast<float>(i) * 0.5f;
        enemy.worldPos = {ex, 0.0f, 30.0f};
        enemy.feetPos = {ex, -1.0f, 30.0f};
        enemy.headPos = {ex, 0.62f, 30.0f};
        enemy.eyePos = {ex, 0.47f, 30.0f};
        target.lookDir = DirToward(target.eyePos, AimAnalyzer::EnemyHeadPos(enemy));

        Vec3 pt{};
        const float ang = AimAnalyzer::ClosestAimPoint(target, enemy, pt);
        const float dist = Vec3Dist(enemy.worldPos, target.eyePos);
        analyzer.ProcessFrame(&target, &enemy, ang, dist, true);
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
    }

    // Break lock so FinalizeLock evaluates the tracked window
    target.lookDir = {0.0f, 0.0f, -1.0f};
    for (int i = 0; i < 5; ++i) {
        analyzer.ProcessFrame(&target, &enemy, 180.0f, 30.0f, true);
    }

    EXPECT_EQ(analyzer.LockCount(), 1);
}

TEST_CASE(KillTrackingReviveAndRewind) {
    AimAnalyzer analyzer;
    analyzer.Reset(1, "Watched", "UNIT TEST KILLS");

    PlayerInfo target = MakePlayer(1, "Watched", 1, {0.0f, 0.0f, 0.0f});
    target.kills = 5;
    PlayerInfo enemy = MakePlayer(2, "VictimOne", 2, {0.0f, 0.0f, 45.0f});
    target.lookDir = DirToward(target.eyePos, AimAnalyzer::EnemyHeadPos(enemy));

    // Seed initial state
    std::vector<PlayerInfo> all = {target, enemy};
    analyzer.TrackKills(&target, all, &enemy, 0.2f, 45.0f);
    EXPECT_EQ(analyzer.TrackedKillCount(), 0);

    // Explicit kill: target kills 5 -> 6 and enemy dies
    target.kills = 6;
    enemy.isAlive = false;
    enemy.deaths = 1;
    all = {target, enemy};
    analyzer.TrackKills(&target, all, nullptr, 999.0f, 0.0f);

    EXPECT_EQ(analyzer.TrackedKillCount(), 1);
    EXPECT_EQ(analyzer.KillFeed().size(), static_cast<size_t>(1));
    EXPECT_EQ(analyzer.KillFeed()[0].victimName, std::string("VictimOne"));
    EXPECT_FALSE(analyzer.KillFeed()[0].inferredFromAim);

    // Small negative delta (-1) from enemy revive must NOT wipe kill feed
    target.kills = 5;
    enemy.isAlive = true;
    all = {target, enemy};
    analyzer.TrackKills(&target, all, &enemy, 0.5f, 45.0f);
    EXPECT_EQ(analyzer.KillFeed().size(), static_cast<size_t>(1));

    // Subsequent kill after revive (5 -> 6) must still register
    target.kills = 6;
    enemy.isAlive = false;
    enemy.deaths = 2;
    all = {target, enemy};
    analyzer.TrackKills(&target, all, nullptr, 999.0f, 0.0f);
    EXPECT_EQ(analyzer.TrackedKillCount(), 2);

    // Large negative delta (< -3) indicates demo rewind and must clear kill feed
    target.kills = 1;
    all = {target, enemy};
    analyzer.TrackKills(&target, all, nullptr, 999.0f, 0.0f);
    EXPECT_TRUE(analyzer.KillFeed().empty());
}

TEST_CASE(DeathRespawnAndResetHandling) {
    AimAnalyzer analyzer;
    analyzer.Reset(1, "Watched", "UNIT TEST RESPAWN");

    PlayerInfo target = MakePlayer(1, "Watched", 1, {0.0f, 0.0f, 0.0f}, {0.3f, 0.0f, 1.0f});
    const PlayerInfo enemy = MakePlayer(2, "EnemyB", 2, {0.0f, 0.0f, 30.0f});

    // Trigger 1 snap first
    Vec3 pt{};
    analyzer.ProcessFrame(&target, &enemy, AimAnalyzer::ClosestAimPoint(target, enemy, pt), 30.0f, true);
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
    target.lookDir = DirToward(target.eyePos, AimAnalyzer::EnemyHeadPos(enemy));
    analyzer.ProcessFrame(&target, &enemy, AimAnalyzer::ClosestAimPoint(target, enemy, pt), 30.0f, true);
    EXPECT_EQ(analyzer.SnapCount(), 1);

    // Target dies -> transitions to waitingRespawn without wiping SnapCount
    target.isAlive = false;
    analyzer.ProcessFrame(&target, &enemy, 999.0f, 30.0f, true);
    EXPECT_TRUE(analyzer.WaitingRespawn());
    EXPECT_EQ(analyzer.SnapCount(), 1);

    // Target respawns -> clears waitingRespawn and preserves SnapCount
    target.isAlive = true;
    analyzer.ProcessFrame(&target, &enemy, 5.0f, 30.0f, true);
    EXPECT_FALSE(analyzer.WaitingRespawn());
    EXPECT_EQ(analyzer.SnapCount(), 1);

    // Manual reset clears stats
    analyzer.Reset(1, "Watched", "MANUAL RESET");
    EXPECT_EQ(analyzer.SnapCount(), 0);
    EXPECT_EQ(analyzer.LockCount(), 0);
    EXPECT_EQ(analyzer.TrackedKillCount(), 0);
    EXPECT_FALSE(analyzer.WaitingRespawn());
}

int main() {
    return testutil::TestRegistry::Instance().RunAll();
}

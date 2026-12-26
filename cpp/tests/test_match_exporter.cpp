#include "test_runner.h"
#include "aim_analyzer.h"
#include "match_exporter.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace exporter;
using namespace aim;
using namespace game;
using namespace math3d;

namespace {

PlayerInfo MakePlayer(int32_t id, const char* name, uint32_t team, Vec3 pos, Vec3 lookDir = {0, 0, 1}, bool veh = false, float zoom = 1.0f) {
    PlayerInfo p{};
    p.id = id;
    p.name = name;
    p.team = team;
    p.isAlive = true;
    p.inVehicle = veh;
    p.hasWorldPos = true;
    p.worldPos = pos;
    p.feetPos = {pos.x, pos.y - 1.0f, pos.z};
    p.headPos = {pos.x, pos.y + 0.62f, pos.z};
    p.hasPose = true;
    p.eyePos = {pos.x, pos.y + 0.47f, pos.z};
    p.lookDir = Vec3Normalize(lookDir);
    p.zoomFactor = zoom;
    return p;
}

Vec3 DirToward(const Vec3& from, const Vec3& to) {
    return Vec3Normalize({to.x - from.x, to.y - from.y, to.z - from.z});
}

std::string ReadTextFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::ostringstream oss;
    oss << f.rdbuf();
    return oss.str();
}

} // namespace

TEST_CASE(JsonStringEscapingStrict) {
    std::string out;
    MatchExporter::AppendJsonString(out, "Bob \"The\\Sniper\"\t\n\r\x01");
    EXPECT_EQ(out, std::string("\"Bob \\\"The\\\\Sniper\\\"\\t\\n\\r\\u0001\""));

    std::string utf8Out;
    MatchExporter::AppendJsonString(utf8Out, "[CLAN] Player_1");
    EXPECT_EQ(utf8Out, std::string("\"[CLAN] Player_1\""));
}

TEST_CASE(SamplingRateAndPauseGating) {
    MatchExporter exp;
    exp.Start("test_unused_rate.json");

    PlayerListResult list{};
    list.validList = true;
    PlayerInfo p1 = MakePlayer(1, "Alpha", 1, {10.5f, 2.25f, -30.75f}, {0.6f, 0.25f, 0.6f}, false, 0.5f);
    PlayerInfo p2 = MakePlayer(2, "DeadGuy", 2, {50.0f, 1.0f, 50.0f});
    p2.isAlive = false;
    list.allPlayers = {p1, p2};
    list.alivePlayers = {p1};

    std::vector<UavSample> uavs;
    uavs.push_back(UavSample{1, 100.0f, -50.0f, 50.0f, "uav"});
    uavs.push_back(UavSample{2, -20.5f, 15.25f, 25.0f, "sonar"});

    SampleInput in{};
    in.inActiveDemoMatch = true;
    in.demoActive = true;
    in.mapName = "Camp_Gibraltar";
    in.worldBounds = {-512.0f, 512.0f, -512.0f, 512.0f, true};
    in.players = &list;
    in.uavs = &uavs;

    const auto t0 = std::chrono::steady_clock::now();

    // Not in active match -> must not sample
    in.inActiveDemoMatch = false;
    EXPECT_FALSE(exp.Sample(in, t0));
    EXPECT_EQ(exp.TickCount(), static_cast<size_t>(0));

    // Active match -> first tick samples immediately at t=0
    in.inActiveDemoMatch = true;
    EXPECT_TRUE(exp.Sample(in, t0));
    EXPECT_EQ(exp.TickCount(), static_cast<size_t>(1));

    // 50ms later -> throttled (below 100ms 10 Hz interval)
    EXPECT_FALSE(exp.Sample(in, t0 + std::chrono::milliseconds(50)));
    EXPECT_EQ(exp.TickCount(), static_cast<size_t>(1));

    // 100ms later -> samples second tick
    EXPECT_TRUE(exp.Sample(in, t0 + std::chrono::milliseconds(100)));
    EXPECT_EQ(exp.TickCount(), static_cast<size_t>(2));

    // Pause for 5 seconds -> clock must pause and not sample
    in.inActiveDemoMatch = false;
    in.demoActive = false;
    EXPECT_FALSE(exp.Sample(in, t0 + std::chrono::milliseconds(5100)));
    EXPECT_EQ(exp.TickCount(), static_cast<size_t>(2));

    // Resume after pause -> still around ~0.1s elapsed, so +50ms doesn't sample, +100ms does
    in.inActiveDemoMatch = true;
    in.demoActive = true;
    EXPECT_FALSE(exp.Sample(in, t0 + std::chrono::milliseconds(5100)));
    EXPECT_FALSE(exp.Sample(in, t0 + std::chrono::milliseconds(5150)));
    EXPECT_TRUE(exp.Sample(in, t0 + std::chrono::milliseconds(5200)));
    EXPECT_EQ(exp.TickCount(), static_cast<size_t>(3));
    EXPECT_NEAR(exp.DurationSec(), 0.20f, 0.02f);

    const std::string json = exp.BuildJson();
    // Strictly compact (no newlines)
    EXPECT_EQ(json.find('\n'), std::string::npos);
    EXPECT_EQ(json.find('\r'), std::string::npos);
    // Verify required schema keys & values
    EXPECT_TRUE(json.find("\"version\":1") != std::string::npos);
    EXPECT_TRUE(json.find("\"mapName\":\"Camp_Gibraltar\"") != std::string::npos);
    EXPECT_TRUE(json.find("\"worldBounds\":{\"minX\":-512,\"maxX\":512,\"minZ\":-512,\"maxZ\":512}") != std::string::npos);
    EXPECT_TRUE(json.find("\"tickRateHz\":10") != std::string::npos);
    EXPECT_TRUE(json.find("\"durationSec\":0.2") != std::string::npos);
    // Both alive and dead players present in unique players table
    EXPECT_TRUE(json.find("{\"id\":1,\"name\":\"Alpha\",\"team\":1}") != std::string::npos);
    EXPECT_TRUE(json.find("{\"id\":2,\"name\":\"DeadGuy\",\"team\":2}") != std::string::npos);
    // Tick player fields (including vertical look dy) & UAV fields
    // Normalized {0.6, 0.25, 0.6} -> len = sqrt(0.36 + 0.0625 + 0.36) = sqrt(0.7825) ~= 0.88459 -> (0.678, 0.283, 0.678)
    EXPECT_TRUE(json.find("\"id\":1,\"x\":10.5,\"y\":2.25,\"z\":-30.75,\"dx\":0.678,\"dy\":0.283,\"dz\":0.678,\"alive\":true,\"veh\":false,\"zoom\":0.5") != std::string::npos);
    EXPECT_TRUE(json.find("{\"team\":1,\"x\":100,\"z\":-50,\"r\":50,\"type\":\"uav\"}") != std::string::npos);
    EXPECT_TRUE(json.find("{\"team\":2,\"x\":-20.5,\"z\":15.25,\"r\":25,\"type\":\"sonar\"}") != std::string::npos);

    // Cancel without leaving temp file behind
    const std::string tmpPath = "test_match_exporter_tmp.json";
    exp.Start(tmpPath);
    EXPECT_TRUE(exp.Stop());
    std::remove(tmpPath.c_str());
}

TEST_CASE(DemoOnlyBuildStrictDemoActiveGate) {
    MatchExporter exp;
    exp.Start("test_demo_gate.json");

    PlayerListResult list{};
    list.validList = true;
    PlayerInfo p1 = MakePlayer(1, "Solo", 1, {0.0f, 0.0f, 0.0f});
    list.allPlayers = {p1};
    list.alivePlayers = {p1};

    SampleInput in{};
    in.inActiveDemoMatch = true;
    in.demoActive = false; // demoActive is FALSE!
    in.mapName = "Suez_Canal";
    in.players = &list;

    const auto t0 = std::chrono::steady_clock::now();
    const bool sampled = exp.Sample(in, t0);

#ifdef DEMO_ONLY_BUILD
    EXPECT_FALSE(sampled);
    EXPECT_EQ(exp.TickCount(), static_cast<size_t>(0));
#else
    EXPECT_TRUE(sampled);
    EXPECT_EQ(exp.TickCount(), static_cast<size_t>(1));
#endif

    // Prevent destructor from creating file on disk
    exp.Start("");
}

TEST_CASE(AimAnalyzerEventHookAndFileWrite) {
    const std::string outPath = "test_export_match_output.json";
    std::remove(outPath.c_str());

    MatchExporter exp;
    exp.Start(outPath);

    AimAnalyzer analyzer;
    analyzer.Reset(1, "Sniper\"One\\X", "UNIT TEST EXPORT");
    analyzer.SetEventCallback([&](const AimEventRecord& ev) {
        exp.OnAimEvent(ev);
    });

    PlayerInfo target = MakePlayer(1, "Sniper\"One\\X", 1, {12.0f, 1.0f, -8.0f}, {0.3f, 0.0f, 1.0f});
    target.kills = 0;
    PlayerInfo enemy = MakePlayer(2, "Runner", 2, {12.0f, 1.0f, 32.0f});
    enemy.deaths = 0;

    PlayerListResult list{};
    list.validList = true;
    list.allPlayers = {target, enemy};
    list.alivePlayers = {target, enemy};

    SampleInput in{};
    in.inActiveDemoMatch = true;
    in.demoActive = true;
    in.mapName = "Minsk";
    in.worldBounds = {-512.0f, 512.0f, -512.0f, 512.0f, true};
    in.players = &list;

    const auto t0 = std::chrono::steady_clock::now();
    EXPECT_TRUE(exp.Sample(in, t0));

    // Seed kill tracking + initial off-target aim tick
    Vec3 pt{};
    float ang1 = AimAnalyzer::ClosestAimPoint(target, enemy, pt);
    float dist = Vec3Dist(enemy.worldPos, target.eyePos);
    analyzer.ProcessFrame(&target, &enemy, ang1, dist, true);
    analyzer.TrackKills(&target, list.allPlayers, &enemy, ang1, dist);

    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    exp.BeginFrame(true, true, std::chrono::steady_clock::now());

    // Snap directly onto enemy -> emits SNAP event
    target.lookDir = DirToward(target.eyePos, AimAnalyzer::EnemyHeadPos(enemy));
    float ang2 = AimAnalyzer::ClosestAimPoint(target, enemy, pt);
    analyzer.ProcessFrame(&target, &enemy, ang2, dist, true);

    // Enemy dies and target gets +1 kill -> emits KILL event
    target.kills = 1;
    enemy.isAlive = false;
    enemy.deaths = 1;
    list.allPlayers = {target, enemy};
    list.alivePlayers = {target};
    analyzer.TrackKills(&target, list.allPlayers, nullptr, 999.0f, 0.0f);

    EXPECT_EQ(exp.EventCount(), static_cast<size_t>(2));

    std::string writtenPath;
    EXPECT_TRUE(exp.Stop(&writtenPath));
    EXPECT_EQ(writtenPath, outPath);
    EXPECT_FALSE(exp.IsRecording());

    const std::string diskJson = ReadTextFile(outPath);
    std::remove(outPath.c_str());

    EXPECT_FALSE(diskJson.empty());
    EXPECT_EQ(diskJson.find('\n'), std::string::npos);
    EXPECT_TRUE(diskJson.find("\"name\":\"Sniper\\\"One\\\\X\"") != std::string::npos);
    EXPECT_TRUE(diskJson.find("\"type\":\"SNAP\",\"actorId\":1,\"targetId\":2") != std::string::npos);
    EXPECT_TRUE(diskJson.find("\"type\":\"KILL\",\"actorId\":1,\"targetId\":2") != std::string::npos);
    EXPECT_TRUE(diskJson.find("\"angleDeg\":") != std::string::npos);
    EXPECT_TRUE(diskJson.find("\"label\":") != std::string::npos);
}

TEST_CASE(NonFiniteFloatsSanitized) {
    MatchExporter exp;
    exp.Start("");

    PlayerListResult list{};
    list.validList = true;
    PlayerInfo p = MakePlayer(7, "FloatTestGuy", 1, {1.0f, 2.0f, 3.0f});
    p.zoomFactor = std::numeric_limits<float>::quiet_NaN();
    list.allPlayers = {p};
    list.alivePlayers = {p};

    SampleInput in{};
    in.inActiveDemoMatch = true;
    in.demoActive = true;
    in.mapName = "Berlin";
    in.worldBounds = {std::numeric_limits<float>::infinity(), 512.0f, -512.0f, 512.0f, false};
    in.players = &list;

    EXPECT_TRUE(exp.Sample(in, std::chrono::steady_clock::now()));
    const std::string json = exp.BuildJson();
    EXPECT_EQ(json.find("nan"), std::string::npos);
    EXPECT_EQ(json.find("NaN"), std::string::npos);
    EXPECT_EQ(json.find("inf"), std::string::npos);
    EXPECT_EQ(json.find("Inf"), std::string::npos);
    EXPECT_TRUE(json.find("\"minX\":0") != std::string::npos);
    EXPECT_TRUE(json.find("\"zoom\":1") != std::string::npos);
}

int main() {
    return testutil::TestRegistry::Instance().RunAll();
}

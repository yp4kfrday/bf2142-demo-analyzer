#pragma once

#include "aim_analyzer.h"
#include "game_state.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace exporter {

struct WorldBounds {
    float minX = -512.0f;
    float maxX = 512.0f;
    float minZ = -512.0f;
    float maxZ = 512.0f;
    bool fromHeightdata = false;
};

struct UavSample {
    uint32_t team = 0;
    float x = 0.0f;
    float z = 0.0f;
    float r = 50.0f;
    const char* type = "uav"; // "uav", "sonar", or "radar"
};

struct SampleInput {
    bool inActiveDemoMatch = false;
    bool demoActive = false;
    std::string mapName;
    WorldBounds worldBounds{};
    const game::PlayerListResult* players = nullptr;
    const std::vector<UavSample>* uavs = nullptr;
};

class MatchExporter {
public:
    static constexpr int kFormatVersion = 1;
    static constexpr int kTickRateHz = 10;
    static constexpr double kSampleIntervalSec = 1.0 / static_cast<double>(kTickRateHz);

    MatchExporter() = default;
    ~MatchExporter();

    MatchExporter(const MatchExporter&) = delete;
    MatchExporter& operator=(const MatchExporter&) = delete;

    // Starts a fresh recording session targeting outputPath (e.g. export_match.json next to the DLL).
    void Start(const std::string& outputPath);

    // Stops recording and writes compact JSON cleanly to outputPath.
    // Returns true if recording was active and the JSON file was written successfully.
    bool Stop(std::string* outWrittenPath = nullptr);

    // Advances the active-match clock (pausing automatically when outside an active demo match).
    // Returns true if recording is active and sampling is permitted right now.
    bool BeginFrame(
        bool inActiveDemoMatch,
        bool demoActive,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    // True when a new 10 Hz tick should be captured on this frame.
    bool ShouldSampleNow() const;

    // Captures a single tick (metadata, unique players, alive/valid player states, active UAVs/sonars).
    // Respects inActiveDemoMatch (and strictly demoActive under DEMO_ONLY_BUILD) and 10 Hz cadence.
    bool Sample(
        const SampleInput& input,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    // Records an AimAnalyzer event (SNAP / LOCK / KILL) aligned to the current recording timestamp.
    void OnAimEvent(const aim::AimEventRecord& ev);

    // Serializes the currently recorded session as compact (non-pretty-printed) RFC 8259 JSON.
    std::string BuildJson() const;

    // Writes BuildJson() to the given path.
    bool WriteToFile(const std::string& path) const;

    // Utility exposed for testing: appends a JSON-escaped quoted string to out.
    static void AppendJsonString(std::string& out, const std::string& s);

    bool IsRecording() const { return recording_; }
    size_t TickCount() const { return ticks_.size(); }
    size_t EventCount() const { return events_.size(); }
    size_t PlayerCount() const { return players_.size(); }
    float DurationSec() const { return static_cast<float>(activeElapsedSec_); }
    const std::string& OutputPath() const { return outputPath_; }

private:
    struct PlayerMeta {
        int32_t id = -1;
        std::string name;
        uint32_t team = 0;
    };

    struct TickPlayer {
        int32_t id = -1;
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        float dx = 0.0f;
        float dy = 0.0f;
        float dz = 0.0f;
        bool alive = true;
        bool veh = false;
        float zoom = 1.0f;
    };

    struct TickUav {
        uint32_t team = 0;
        float x = 0.0f;
        float z = 0.0f;
        float r = 50.0f;
        std::string type;
    };

    struct TickRecord {
        float t = 0.0f;
        std::vector<TickPlayer> players;
        std::vector<TickUav> uavs;
    };

    struct EventRecord {
        float t = 0.0f;
        const char* type = "SNAP";
        int32_t actorId = -1;
        int32_t targetId = -1;
        float x = 0.0f;
        float z = 0.0f;
        bool hasAngle = false;
        float angleDeg = 0.0f;
        int8_t visible = -1; // -1 = unknown/omitted, 0 = false, 1 = true
        std::string label;
    };

    bool IsCaptureAllowed(bool inActiveDemoMatch, bool demoActive) const;
    void UpsertPlayerMeta(const game::PlayerInfo& p);

    bool recording_ = false;
    bool activeMatchAllowed_ = false;
    bool hasLastActiveTime_ = false;
    std::chrono::steady_clock::time_point lastActiveTime_{};
    double activeElapsedSec_ = 0.0;
    bool hasSampledAnyTick_ = false;
    double nextSampleAtSec_ = 0.0;

    std::string outputPath_;
    std::string mapName_;
    WorldBounds worldBounds_{};
    bool hasBounds_ = false;

    std::unordered_map<int32_t, PlayerMeta> players_;
    std::vector<TickRecord> ticks_;
    std::vector<EventRecord> events_;
};

} // namespace exporter

#include "match_exporter.h"

#include "math3d.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace exporter {

namespace {

// Formats a finite float cleanly into compact JSON (locale-independent, no NaN/Inf, no "-0",
// trailing zeros trimmed).
void AppendJsonFloat(std::string& out, float value, int decimals) {
    if (!std::isfinite(value)) {
        out.push_back('0');
        return;
    }

    float eps = 0.5f;
    for (int i = 0; i < decimals; ++i) {
        eps *= 0.1f;
    }
    if (std::fabs(value) < eps) {
        out.push_back('0');
        return;
    }

    char buf[48] = {};
    int len = 0;
    switch (decimals) {
        case 1:  len = std::snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(value)); break;
        case 2:  len = std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(value)); break;
        case 3:  len = std::snprintf(buf, sizeof(buf), "%.3f", static_cast<double>(value)); break;
        default: len = std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(value)); break;
    }
    if (len <= 0 || len >= static_cast<int>(sizeof(buf))) {
        out.push_back('0');
        return;
    }

    // Sanitize decimal separator in case host process changed LC_NUMERIC
    char* dot = nullptr;
    for (int i = 0; i < len; ++i) {
        if (buf[i] == ',') {
            buf[i] = '.';
        }
        if (buf[i] == '.') {
            dot = buf + i;
        }
    }

    if (dot != nullptr) {
        while (len > 0 && buf[len - 1] == '0') {
            --len;
        }
        if (len > 0 && buf[len - 1] == '.') {
            --len;
        }
    }

    if (len == 2 && buf[0] == '-' && buf[1] == '0') {
        out.push_back('0');
        return;
    }

    out.append(buf, static_cast<size_t>(len));
}

void AppendJsonInt(std::string& out, int32_t value) {
    char buf[24] = {};
    const int len = std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(value));
    if (len > 0) {
        out.append(buf, static_cast<size_t>(len));
    }
}

void AppendJsonUInt(std::string& out, uint32_t value) {
    char buf[24] = {};
    const int len = std::snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(value));
    if (len > 0) {
        out.append(buf, static_cast<size_t>(len));
    }
}

const char* AimEventTypeToStr(aim::TelemetryEventType type) {
    switch (type) {
        case aim::TelemetryEventType::Snap: return "SNAP";
        case aim::TelemetryEventType::Lock: return "LOCK";
        case aim::TelemetryEventType::Kill: return "KILL";
        default:                            return "SNAP";
    }
}

} // namespace

MatchExporter::~MatchExporter() {
    if (recording_) {
        Stop();
    }
}

bool MatchExporter::IsCaptureAllowed(bool inActiveDemoMatch, bool demoActive) const {
#ifdef DEMO_ONLY_BUILD
    return inActiveDemoMatch && demoActive;
#else
    (void)demoActive;
    return inActiveDemoMatch;
#endif
}

void MatchExporter::Start(const std::string& outputPath) {
    recording_ = true;
    activeMatchAllowed_ = false;
    hasLastActiveTime_ = false;
    lastActiveTime_ = {};
    activeElapsedSec_ = 0.0;
    hasSampledAnyTick_ = false;
    nextSampleAtSec_ = 0.0;

    outputPath_ = outputPath;
    mapName_.clear();
    worldBounds_ = WorldBounds{};
    hasBounds_ = false;

    players_.clear();
    ticks_.clear();
    events_.clear();
    ticks_.reserve(3000);
    events_.reserve(128);
}

bool MatchExporter::Stop(std::string* outWrittenPath) {
    if (!recording_) {
        return false;
    }
    recording_ = false;
    activeMatchAllowed_ = false;
    hasLastActiveTime_ = false;

    const bool ok = !outputPath_.empty() && WriteToFile(outputPath_);
    if (ok && outWrittenPath) {
        *outWrittenPath = outputPath_;
    }
    return ok;
}

bool MatchExporter::BeginFrame(
    bool inActiveDemoMatch,
    bool demoActive,
    std::chrono::steady_clock::time_point now) {
    const bool allowed = IsCaptureAllowed(inActiveDemoMatch, demoActive);
    activeMatchAllowed_ = allowed;
    if (!recording_) {
        return false;
    }
    if (!allowed) {
        // Pause active recording clock whenever demo is paused or outside a match
        hasLastActiveTime_ = false;
        return false;
    }

    if (!hasLastActiveTime_) {
        lastActiveTime_ = now;
        hasLastActiveTime_ = true;
        return true;
    }

    double dt = std::chrono::duration<double>(now - lastActiveTime_).count();
    lastActiveTime_ = now;
    if (dt > 0.0) {
        if (dt > 0.25) {
            dt = 0.25;
        }
        activeElapsedSec_ += dt;
    }
    return true;
}

bool MatchExporter::ShouldSampleNow() const {
    if (!recording_ || !activeMatchAllowed_) {
        return false;
    }
    return !hasSampledAnyTick_ || (activeElapsedSec_ >= nextSampleAtSec_);
}

void MatchExporter::UpsertPlayerMeta(const game::PlayerInfo& p) {
    if (p.id < 0) {
        return;
    }
    auto it = players_.find(p.id);
    if (it == players_.end()) {
        PlayerMeta meta{};
        meta.id = p.id;
        meta.name = p.name;
        meta.team = p.team;
        players_.emplace(p.id, std::move(meta));
    } else {
        if (!p.name.empty() && p.name != "<unknown>" &&
            (it->second.name.empty() || it->second.name == "<unknown>")) {
            it->second.name = p.name;
        }
        if (p.team != 0) {
            it->second.team = p.team;
        }
    }
}

bool MatchExporter::Sample(const SampleInput& input, std::chrono::steady_clock::time_point now) {
    if (!recording_) {
        return false;
    }

    // Allow callers to either call BeginFrame() beforehand or call Sample() directly.
    if (!hasLastActiveTime_ || now != lastActiveTime_) {
        BeginFrame(input.inActiveDemoMatch, input.demoActive, now);
    } else {
        activeMatchAllowed_ = IsCaptureAllowed(input.inActiveDemoMatch, input.demoActive);
    }

    if (!ShouldSampleNow()) {
        return false;
    }

    if (mapName_.empty() && !input.mapName.empty()) {
        mapName_ = input.mapName;
    }
    if (!hasBounds_ || (!worldBounds_.fromHeightdata && input.worldBounds.fromHeightdata)) {
        worldBounds_ = input.worldBounds;
        hasBounds_ = true;
    }

    TickRecord tick{};
    tick.t = static_cast<float>(activeElapsedSec_);

    if (input.players && input.players->validList) {
        for (const auto& p : input.players->allPlayers) {
            UpsertPlayerMeta(p);
        }

        tick.players.reserve(input.players->alivePlayers.size());
        for (const auto& p : input.players->alivePlayers) {
            if (!p.isAlive || p.id < 0 || (!p.hasWorldPos && !p.hasPose)) {
                continue;
            }
            const math3d::Vec3 pos = p.hasWorldPos ? p.worldPos : p.eyePos;
            if (!math3d::IsValidVec3(pos)) {
                continue;
            }

            // Ensure alive players are always registered in players_ even if caller populated only alivePlayers
            UpsertPlayerMeta(p);

            float dx = 0.0f;
            float dy = 0.0f;
            float dz = 0.0f;
            math3d::Vec3 faceVec{};
            bool hasFace = false;
            if (p.hasPose && math3d::IsValidVec3(p.lookDir)) {
                faceVec = p.lookDir;
                hasFace = true;
            } else if (p.hasBodyForward && math3d::IsValidVec3(p.bodyForward)) {
                faceVec = p.bodyForward;
                hasFace = true;
            }
            if (hasFace) {
                const float len3D = std::sqrt(faceVec.x * faceVec.x + faceVec.y * faceVec.y + faceVec.z * faceVec.z);
                if (len3D > 1e-4f) {
                    dx = faceVec.x / len3D;
                    dy = faceVec.y / len3D;
                    dz = faceVec.z / len3D;
                }
            }

            TickPlayer tp{};
            tp.id = p.id;
            tp.x = pos.x;
            tp.y = pos.y;
            tp.z = pos.z;
            tp.dx = dx;
            tp.dy = dy;
            tp.dz = dz;
            tp.alive = p.isAlive;
            tp.veh = p.inVehicle;
            tp.zoom = (std::isfinite(p.zoomFactor) && p.zoomFactor >= 0.05f && p.zoomFactor <= 1.05f)
                          ? p.zoomFactor
                          : 1.0f;
            tick.players.push_back(tp);
        }
    }

    if (input.uavs && !input.uavs->empty()) {
        tick.uavs.reserve(input.uavs->size());
        for (const auto& u : *input.uavs) {
            if (!std::isfinite(u.x) || !std::isfinite(u.z) || !std::isfinite(u.r)) {
                continue;
            }
            TickUav tu{};
            tu.team = u.team;
            tu.x = u.x;
            tu.z = u.z;
            tu.r = u.r;
            tu.type = (u.type && u.type[0]) ? u.type : "uav";
            tick.uavs.push_back(std::move(tu));
        }
    }

    ticks_.push_back(std::move(tick));

    if (!hasSampledAnyTick_) {
        hasSampledAnyTick_ = true;
        nextSampleAtSec_ = activeElapsedSec_ + kSampleIntervalSec;
    } else {
        nextSampleAtSec_ += kSampleIntervalSec;
        if (nextSampleAtSec_ <= activeElapsedSec_) {
            nextSampleAtSec_ = activeElapsedSec_ + kSampleIntervalSec;
        }
    }

    return true;
}

void MatchExporter::OnAimEvent(const aim::AimEventRecord& ev) {
    if (!recording_ || !activeMatchAllowed_) {
        return;
    }

    EventRecord rec{};
    rec.t = static_cast<float>(activeElapsedSec_);
    rec.type = AimEventTypeToStr(ev.type);
    rec.actorId = ev.actorId;
    rec.targetId = ev.targetId;
    rec.x = std::isfinite(ev.x) ? ev.x : 0.0f;
    rec.z = std::isfinite(ev.z) ? ev.z : 0.0f;
    rec.hasAngle = ev.hasAngle && std::isfinite(ev.angleDeg);
    rec.angleDeg = rec.hasAngle ? ev.angleDeg : 0.0f;
    if (ev.vis == raycast::VisResult::Visible) {
        rec.visible = 1;
    } else if (ev.vis == raycast::VisResult::Occluded) {
        rec.visible = 0;
    } else {
        rec.visible = -1;
    }
    rec.label = ev.label;

    events_.push_back(std::move(rec));
}

void MatchExporter::AppendJsonString(std::string& out, const std::string& s) {
    out.push_back('"');
    for (unsigned char ch : s) {
        switch (ch) {
            case '"':  out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\b': out.append("\\b");  break;
            case '\f': out.append("\\f");  break;
            case '\n': out.append("\\n");  break;
            case '\r': out.append("\\r");  break;
            case '\t': out.append("\\t");  break;
            default:
                if (ch < 0x20u) {
                    char esc[8] = {};
                    std::snprintf(esc, sizeof(esc), "\\u%04x", static_cast<unsigned>(ch));
                    out.append(esc);
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
}

std::string MatchExporter::BuildJson() const {
    std::string out;
    out.reserve(512 + players_.size() * 48 + ticks_.size() * 1024 + events_.size() * 128);

    // Metadata
    out.append("{\"version\":");
    AppendJsonInt(out, kFormatVersion);
    out.append(",\"mapName\":");
    AppendJsonString(out, mapName_);
    out.append(",\"worldBounds\":{\"minX\":");
    AppendJsonFloat(out, worldBounds_.minX, 2);
    out.append(",\"maxX\":");
    AppendJsonFloat(out, worldBounds_.maxX, 2);
    out.append(",\"minZ\":");
    AppendJsonFloat(out, worldBounds_.minZ, 2);
    out.append(",\"maxZ\":");
    AppendJsonFloat(out, worldBounds_.maxZ, 2);
    out.append("},\"tickRateHz\":");
    AppendJsonInt(out, kTickRateHz);
    out.append(",\"durationSec\":");
    float dur = static_cast<float>(activeElapsedSec_);
    if (!ticks_.empty() && ticks_.back().t > dur) {
        dur = ticks_.back().t;
    }
    AppendJsonFloat(out, dur, 2);

    // Unique players sorted by persistent ID
    std::vector<const PlayerMeta*> sortedPlayers;
    sortedPlayers.reserve(players_.size());
    for (const auto& kv : players_) {
        sortedPlayers.push_back(&kv.second);
    }
    std::sort(sortedPlayers.begin(), sortedPlayers.end(),
              [](const PlayerMeta* a, const PlayerMeta* b) { return a->id < b->id; });

    out.append(",\"players\":[");
    for (size_t i = 0; i < sortedPlayers.size(); ++i) {
        if (i > 0) out.push_back(',');
        const PlayerMeta& pm = *sortedPlayers[i];
        out.append("{\"id\":");
        AppendJsonInt(out, pm.id);
        out.append(",\"name\":");
        AppendJsonString(out, pm.name);
        out.append(",\"team\":");
        AppendJsonUInt(out, pm.team);
        out.push_back('}');
    }

    // Per-tick array
    out.append("],\"ticks\":[");
    for (size_t i = 0; i < ticks_.size(); ++i) {
        if (i > 0) out.push_back(',');
        const TickRecord& tr = ticks_[i];
        out.append("{\"t\":");
        AppendJsonFloat(out, tr.t, 2);
        out.append(",\"p\":[");
        for (size_t j = 0; j < tr.players.size(); ++j) {
            if (j > 0) out.push_back(',');
            const TickPlayer& tp = tr.players[j];
            out.append("{\"id\":");
            AppendJsonInt(out, tp.id);
            out.append(",\"x\":");
            AppendJsonFloat(out, tp.x, 2);
            out.append(",\"y\":");
            AppendJsonFloat(out, tp.y, 2);
            out.append(",\"z\":");
            AppendJsonFloat(out, tp.z, 2);
            out.append(",\"dx\":");
            AppendJsonFloat(out, tp.dx, 3);
            out.append(",\"dy\":");
            AppendJsonFloat(out, tp.dy, 3);
            out.append(",\"dz\":");
            AppendJsonFloat(out, tp.dz, 3);
            out.append(",\"alive\":");
            out.append(tp.alive ? "true" : "false");
            out.append(",\"veh\":");
            out.append(tp.veh ? "true" : "false");
            out.append(",\"zoom\":");
            AppendJsonFloat(out, tp.zoom, 3);
            out.push_back('}');
        }
        out.append("],\"uav\":[");
        for (size_t j = 0; j < tr.uavs.size(); ++j) {
            if (j > 0) out.push_back(',');
            const TickUav& tu = tr.uavs[j];
            out.append("{\"team\":");
            AppendJsonUInt(out, tu.team);
            out.append(",\"x\":");
            AppendJsonFloat(out, tu.x, 2);
            out.append(",\"z\":");
            AppendJsonFloat(out, tu.z, 2);
            out.append(",\"r\":");
            AppendJsonFloat(out, tu.r, 1);
            out.append(",\"type\":");
            AppendJsonString(out, tu.type);
            out.push_back('}');
        }
        out.append("]}");
    }

    // Events array
    out.append("],\"events\":[");
    for (size_t i = 0; i < events_.size(); ++i) {
        if (i > 0) out.push_back(',');
        const EventRecord& ev = events_[i];
        out.append("{\"t\":");
        AppendJsonFloat(out, ev.t, 2);
        out.append(",\"type\":");
        AppendJsonString(out, ev.type ? ev.type : "SNAP");
        out.append(",\"actorId\":");
        AppendJsonInt(out, ev.actorId);
        out.append(",\"targetId\":");
        AppendJsonInt(out, ev.targetId);
        out.append(",\"x\":");
        AppendJsonFloat(out, ev.x, 2);
        out.append(",\"z\":");
        AppendJsonFloat(out, ev.z, 2);
        if (ev.hasAngle) {
            out.append(",\"angleDeg\":");
            AppendJsonFloat(out, ev.angleDeg, 2);
        }
        if (ev.visible >= 0) {
            out.append(",\"visible\":");
            out.append(ev.visible != 0 ? "true" : "false");
        }
        if (!ev.label.empty()) {
            out.append(",\"label\":");
            AppendJsonString(out, ev.label);
        }
        out.push_back('}');
    }

    out.append("]}");
    return out;
}

bool MatchExporter::WriteToFile(const std::string& path) const {
    if (path.empty()) {
        return false;
    }
    const std::string json = BuildJson();
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        return false;
    }
    const size_t written = std::fwrite(json.data(), 1, json.size(), f);
    const int flushRc = std::fflush(f);
    const int closeRc = std::fclose(f);
    return (written == json.size()) && (flushRc == 0) && (closeRc == 0);
}

} // namespace exporter

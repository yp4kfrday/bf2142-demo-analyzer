#include "overlay_ui.h"
#include "raycast.h"
#include "safe_mem.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace ui {

namespace {

constexpr float kPi = 3.14159265358979323846f;

// High-contrast 8-direction black outline + subtle dark background pill for bright sand/snow/sky readability.
void AddTextHighContrast(ImDrawList* dl, const ImVec2& pos, const ImVec2& textSz, ImU32 col, const char* text) {
    const float padX = 3.0f;
    const float padY = 1.0f;
    dl->AddRectFilled(ImVec2(pos.x - padX, pos.y - padY),
                      ImVec2(pos.x + textSz.x + padX, pos.y + textSz.y + padY),
                      IM_COL32(8, 12, 16, 185), 2.5f);

    const ImU32 outline = IM_COL32(0, 0, 0, 255);
    dl->AddText(ImVec2(pos.x - 1.0f, pos.y - 1.0f), outline, text);
    dl->AddText(ImVec2(pos.x,        pos.y - 1.0f), outline, text);
    dl->AddText(ImVec2(pos.x + 1.0f, pos.y - 1.0f), outline, text);
    dl->AddText(ImVec2(pos.x - 1.0f, pos.y),        outline, text);
    dl->AddText(ImVec2(pos.x + 1.0f, pos.y),        outline, text);
    dl->AddText(ImVec2(pos.x - 1.0f, pos.y + 1.0f), outline, text);
    dl->AddText(ImVec2(pos.x,        pos.y + 1.0f), outline, text);
    dl->AddText(ImVec2(pos.x + 1.0f, pos.y + 1.0f), outline, text);
    dl->AddText(pos, col, text);
}

void AddTextShadow(ImDrawList* dl, const ImVec2& pos, ImU32 col, const char* text) {
    dl->AddText(ImVec2(pos.x + 1.0f, pos.y + 1.0f), IM_COL32(0, 0, 0, 210), text);
    dl->AddText(pos, col, text);
}

void DrawDiamond(ImDrawList* dl, const ImVec2& c, float r, ImU32 fillCol, ImU32 borderCol) {
    ImVec2 pts[4] = {
        ImVec2(c.x, c.y - r),
        ImVec2(c.x + r, c.y),
        ImVec2(c.x, c.y + r),
        ImVec2(c.x - r, c.y)
    };
    dl->AddConvexPolyFilled(pts, 4, fillCol);
    dl->AddPolyline(pts, 4, borderCol, ImDrawFlags_Closed, 1.0f);
}

#ifndef DEMO_ONLY_BUILD
void AppendRawFloatDump(std::ostringstream& oss, uintptr_t baseAddr, uint32_t startOff, uint32_t endOff, uintptr_t highlightAddr = 0) {
    char line[256];
    for (uint32_t off = startOff; off < endOff; off += 16) {
        float vals[4] = {};
        const uintptr_t rowAddr = baseAddr + off;
        if (safemem::SafeReadBytes(rowAddr, vals, sizeof(vals))) {
            const char* mark = (highlightAddr != 0 && rowAddr >= highlightAddr && rowAddr < highlightAddr + 64) ? " <-- Mat4" : "";
            std::snprintf(line, sizeof(line),
                          "    +0x%03X (0x%08X): [%9.3f, %9.3f, %9.3f, %9.3f]%s\n",
                          off, static_cast<unsigned>(rowAddr),
                          vals[0], vals[1], vals[2], vals[3], mark);
        } else {
            std::snprintf(line, sizeof(line),
                          "    +0x%03X (0x%08X): <unreadable>\n",
                          off, static_cast<unsigned>(rowAddr));
        }
        oss << line;
    }
}

void AppendSoldierSkeletonProbe(std::ostringstream& oss, uintptr_t soldierPtr) {
    if (!safemem::IsReadableRange(soldierPtr, 0x3A0)) {
        oss << "    [Skeleton Probe] CSoldier+0x00..+0x3A0 not readable\n";
        return;
    }

    oss << "    [Skeleton Probe (CSoldier +0x200..+0x3A0 -> +0x00..+0x40 -> Mat4[24])]\n";
    int hits = 0;
    char line[320];

    for (uint32_t compOff = 0x200; compOff <= 0x39C; compOff += 4) {
        uint32_t compPtr = 0;
        if (!safemem::SafeRead<uint32_t>(soldierPtr + compOff, compPtr) ||
            !safemem::IsReadableRange(compPtr, 0x48)) {
            continue;
        }

        for (uint32_t arrOff = 0x00; arrOff <= 0x40; arrOff += 4) {
            uint32_t arrPtr = 0;
            if (!safemem::SafeRead<uint32_t>(compPtr + arrOff, arrPtr) ||
                !safemem::IsReadableRange(arrPtr, 24 * sizeof(math3d::Mat4))) {
                continue;
            }

            int validLocal = 0;
            int nonZeroPos = 0;
            math3d::Vec3 samplePos[6]{};
            static const int kSampleIdx[6] = {0, 1, 2, 6, 10, 15};

            for (int b = 0; b < 24; ++b) {
                math3d::Mat4 bm{};
                if (!safemem::SafeRead<math3d::Mat4>(arrPtr + static_cast<uintptr_t>(b) * sizeof(math3d::Mat4), bm)) {
                    break;
                }
                if (!math3d::IsPlausibleRigidWorldMat(bm)) {
                    continue;
                }
                const math3d::Vec3 t{bm.m[3][0], bm.m[3][1], bm.m[3][2]};
                if (std::fabs(t.x) <= 3.5f && std::fabs(t.y) <= 3.5f && std::fabs(t.z) <= 3.5f) {
                    ++validLocal;
                    if (std::fabs(t.x) > 0.01f || std::fabs(t.y) > 0.01f || std::fabs(t.z) > 0.01f) {
                        ++nonZeroPos;
                    }
                }
                for (int s = 0; s < 6; ++s) {
                    if (b == kSampleIdx[s]) {
                        samplePos[s] = t;
                    }
                }
            }

            if (validLocal >= 8 && nonZeroPos >= 4) {
                uint32_t prevU32 = 0, nextU32 = 0;
                if (arrOff >= 4) safemem::SafeRead<uint32_t>(compPtr + arrOff - 4, prevU32);
                safemem::SafeRead<uint32_t>(compPtr + arrOff + 4, nextU32);

                std::snprintf(line, sizeof(line),
                              "      HIT: CSoldier+0x%03X -> Comp 0x%08X -> +0x%02X -> BoneArr 0x%08X "
                              "(validLocal=%d/24, nonZero=%d, prevU32=%u, nextU32=%u)\n"
                              "           B[0]=(%.2f,%.2f,%.2f) B[2]=(%.2f,%.2f,%.2f) B[6]=(%.2f,%.2f,%.2f) B[10]=(%.2f,%.2f,%.2f) B[15]=(%.2f,%.2f,%.2f)\n",
                              compOff, static_cast<unsigned>(compPtr), arrOff, static_cast<unsigned>(arrPtr),
                              validLocal, nonZeroPos, prevU32, nextU32,
                              samplePos[0].x, samplePos[0].y, samplePos[0].z,
                              samplePos[2].x, samplePos[2].y, samplePos[2].z,
                              samplePos[3].x, samplePos[3].y, samplePos[3].z,
                              samplePos[4].x, samplePos[4].y, samplePos[4].z,
                              samplePos[5].x, samplePos[5].y, samplePos[5].z);
                oss << line;
                if (++hits >= 4) {
                    return;
                }
            }
        }
    }

    if (hits == 0) {
        oss << "      (no local Mat4[24] bone array found; nearby pointers +0x280..+0x2C0:";
        for (uint32_t off = 0x280; off <= 0x2BC; off += 4) {
            uint32_t p = 0;
            if (safemem::SafeRead<uint32_t>(soldierPtr + off, p) && safemem::IsValidUserRange(p, 0x20)) {
                std::snprintf(line, sizeof(line), " +0x%X=0x%08X", off, static_cast<unsigned>(p));
                oss << line;
            }
        }
        oss << ")\n";
    }
}
#endif

void RenderPOVCrosshair(ImDrawList* dl, float screenW, float screenH) {
    const float cx = std::floor(screenW * 0.5f);
    const float cy = std::floor(screenH * 0.5f);
    const float gap = 4.0f;
    const float arm = 10.0f;
    const ImU32 shadow = IM_COL32(0, 0, 0, 200);
    const ImU32 mainCol = IM_COL32(0, 255, 180, 240);

    // Shadow
    dl->AddLine(ImVec2(cx - gap - arm + 1, cy + 1), ImVec2(cx - gap + 1, cy + 1), shadow, 1.0f);
    dl->AddLine(ImVec2(cx + gap + 1, cy + 1), ImVec2(cx + gap + arm + 1, cy + 1), shadow, 1.0f);
    dl->AddLine(ImVec2(cx + 1, cy - gap - arm + 1), ImVec2(cx + 1, cy - gap + 1), shadow, 1.0f);
    dl->AddLine(ImVec2(cx + 1, cy + gap + 1), ImVec2(cx + 1, cy + gap + arm + 1), shadow, 1.0f);

    // Crisp 1px arms + center dot
    dl->AddLine(ImVec2(cx - gap - arm, cy), ImVec2(cx - gap, cy), mainCol, 1.0f);
    dl->AddLine(ImVec2(cx + gap, cy), ImVec2(cx + gap + arm, cy), mainCol, 1.0f);
    dl->AddLine(ImVec2(cx, cy - gap - arm), ImVec2(cx, cy - gap), mainCol, 1.0f);
    dl->AddLine(ImVec2(cx, cy + gap), ImVec2(cx, cy + gap + arm), mainCol, 1.0f);
    dl->AddRectFilled(ImVec2(cx, cy), ImVec2(cx + 1.0f, cy + 1.0f), mainCol);
}

void RenderPOVScopeReticle(ImDrawList* dl, float screenW, float screenH, float zoomFactor) {
    const float cx = std::floor(screenW * 0.5f);
    const float cy = std::floor(screenH * 0.5f);
    const float radius = std::floor(std::min(screenW, screenH) * 0.43f);
    if (radius < 40.0f) {
        RenderPOVCrosshair(dl, screenW, screenH);
        return;
    }

    // Light translucent outer vignette rings (keeps peripheral ESP 100% readable)
    const float maxDim = std::hypot(screenW * 0.5f, screenH * 0.5f);
    const float outerSpan = std::max(24.0f, maxDim - radius);
    const int kBands = 4;
    const float bandStep = outerSpan / static_cast<float>(kBands);
    for (int i = 0; i < kBands; ++i) {
        const float rMid = radius + bandStep * (static_cast<float>(i) + 0.5f);
        const int alpha = 26 + i * 8; // 26..50 subtle darkening toward screen corners
        dl->AddCircle(ImVec2(cx, cy), rMid, IM_COL32(8, 10, 14, alpha), 96, bandStep + 1.5f);
    }

    // Crisp double optic lens bezel
    dl->AddCircle(ImVec2(cx, cy), radius, IM_COL32(10, 12, 16, 225), 96, 2.2f);
    dl->AddCircle(ImVec2(cx, cy), radius - 2.0f, IM_COL32(95, 120, 140, 95), 96, 1.0f);

    const ImU32 blackWire = IM_COL32(10, 12, 14, 235);
    const ImU32 softEdge = IM_COL32(230, 240, 245, 55); // Faint highlight so black wire stays visible in dark areas
    const float postInner = std::floor(radius * 0.42f);
    const float gap = 4.0f;

    // Outer thicker rangefinder posts (left, right, bottom, top)
    dl->AddLine(ImVec2(cx - radius, cy), ImVec2(cx - postInner, cy), blackWire, 2.6f);
    dl->AddLine(ImVec2(cx + postInner, cy), ImVec2(cx + radius, cy), blackWire, 2.6f);
    dl->AddLine(ImVec2(cx, cy + postInner), ImVec2(cx, cy + radius), blackWire, 2.6f);
    dl->AddLine(ImVec2(cx, cy - radius), ImVec2(cx, cy - postInner), blackWire, 1.8f);

    // Fine 1px inner crosshairs with subtle contrast backing
    dl->AddLine(ImVec2(cx - postInner, cy + 1.0f), ImVec2(cx - gap, cy + 1.0f), softEdge, 1.0f);
    dl->AddLine(ImVec2(cx + gap, cy + 1.0f), ImVec2(cx + postInner, cy + 1.0f), softEdge, 1.0f);
    dl->AddLine(ImVec2(cx + 1.0f, cy - postInner), ImVec2(cx + 1.0f, cy - gap), softEdge, 1.0f);
    dl->AddLine(ImVec2(cx + 1.0f, cy + gap), ImVec2(cx + 1.0f, cy + postInner), softEdge, 1.0f);

    dl->AddLine(ImVec2(cx - postInner, cy), ImVec2(cx - gap, cy), blackWire, 1.0f);
    dl->AddLine(ImVec2(cx + gap, cy), ImVec2(cx + postInner, cy), blackWire, 1.0f);
    dl->AddLine(ImVec2(cx, cy - postInner), ImVec2(cx, cy - gap), blackWire, 1.0f);
    dl->AddLine(ImVec2(cx, cy + gap), ImVec2(cx, cy + postInner), blackWire, 1.0f);

    // Mil-dots & stadia tick marks along inner axes
    const float milStep = std::max(14.0f, std::floor(postInner / 5.0f));
    for (int m = 1; m <= 4; ++m) {
        const float off = milStep * static_cast<float>(m);
        if (off >= postInner - 4.0f) {
            break;
        }
        const float halfTick = (m % 2 == 0) ? 4.5f : 2.5f;
        // Horizontal ticks + mil-dots
        dl->AddLine(ImVec2(cx - off, cy - halfTick), ImVec2(cx - off, cy + halfTick), blackWire, 1.0f);
        dl->AddLine(ImVec2(cx + off, cy - halfTick), ImVec2(cx + off, cy + halfTick), blackWire, 1.0f);
        dl->AddCircleFilled(ImVec2(cx - off, cy), 1.4f, blackWire);
        dl->AddCircleFilled(ImVec2(cx + off, cy), 1.4f, blackWire);

        // Vertical BDC ticks + mil-dots (below & above center)
        dl->AddLine(ImVec2(cx - halfTick, cy + off), ImVec2(cx + halfTick, cy + off), blackWire, 1.0f);
        dl->AddCircleFilled(ImVec2(cx, cy + off), 1.4f, blackWire);
        if (m <= 2) {
            dl->AddLine(ImVec2(cx - 2.5f, cy - off), ImVec2(cx + 2.5f, cy - off), blackWire, 1.0f);
        }
    }

    // Crisp illuminated center aiming dot
    dl->AddCircleFilled(ImVec2(cx, cy), 2.2f, IM_COL32(0, 0, 0, 210));
    dl->AddCircleFilled(ImVec2(cx, cy), 1.3f, IM_COL32(255, 70, 55, 245));

    // Subtle optical magnification tag inside lower-right of lens
    if (zoomFactor >= 0.05f) {
        char magBuf[24] = {};
        std::snprintf(magBuf, sizeof(magBuf), "%.1fx", 1.0f / zoomFactor);
        const float tx = cx + postInner * 0.52f;
        const float ty = cy + postInner * 0.42f;
        AddTextShadow(dl, ImVec2(tx, ty), IM_COL32(220, 230, 235, 195), magBuf);
    }
}

void RenderESP(ImDrawList* dl, const OverlaySettings& cfg, const FrameSnapshot& snap) {
    if (cfg.espMode >= 3 || snap.players.alivePlayers.empty()) {
        return;
    }

    const bool wantSkeleton = (cfg.espMode == 0 || cfg.espMode == 2);
    const bool wantBox = (cfg.espMode == 1 || cfg.espMode == 2);

    // Reference origin for distance calculation (active POV eye -> active camera -> watched target)
    math3d::Vec3 refOrigin = snap.cam.pos;
    bool hasRefOrigin = math3d::IsValidVec3(refOrigin) &&
                        (std::fabs(refOrigin.x) > 0.1f || std::fabs(refOrigin.y) > 0.1f || std::fabs(refOrigin.z) > 0.1f);
    if (cfg.povActive && snap.targetPlayer && snap.targetPlayer->hasPose && math3d::IsValidVec3(snap.targetPlayer->eyePos)) {
        refOrigin = snap.targetPlayer->eyePos;
        hasRefOrigin = true;
    } else if (!hasRefOrigin && snap.targetPlayer && snap.targetPlayer->hasWorldPos) {
        refOrigin = snap.targetPlayer->worldPos;
        hasRefOrigin = true;
    }

    // Throttled (~12.5 Hz) per-enemy Line-of-Sight visibility cache using shared core/raycast
    static std::unordered_map<int32_t, raycast::VisResult> s_espVisCache;
    static std::chrono::steady_clock::time_point s_lastEspVisScan{};
    static int32_t s_lastEspVisTargetID = -1;

    const int32_t curTargetID = snap.targetPlayer ? snap.targetPlayer->id : -1;
    if (curTargetID != s_lastEspVisTargetID) {
        s_espVisCache.clear();
        s_lastEspVisTargetID = curTargetID;
        s_lastEspVisScan = {};
    }

#ifdef DEMO_ONLY_BUILD
    const bool allowEspRaycast = snap.demoState.demoActive && snap.bf2142Base != 0 && !raycast::IsDisabledByFault();
#else
    const bool allowEspRaycast = (snap.bf2142Base != 0 && !raycast::IsDisabledByFault());
#endif

    if (allowEspRaycast) {
        const auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration<float>(now - s_lastEspVisScan).count() >= 0.08f) {
            s_lastEspVisScan = now;
            s_espVisCache.clear();

            raycast::EngineContext rayCtx{};
            const bool hasLosOrigin = (snap.targetPlayer && snap.targetPlayer->isAlive && snap.targetPlayer->hasPose &&
                                       math3d::IsValidVec3(snap.targetPlayer->eyePos)) ||
                                      hasRefOrigin;
            if (hasLosOrigin && raycast::ResolveContext(snap.bf2142Base, rayCtx)) {
                const math3d::Vec3 losOrigin =
                    (snap.targetPlayer && snap.targetPlayer->isAlive && snap.targetPlayer->hasPose &&
                     math3d::IsValidVec3(snap.targetPlayer->eyePos))
                        ? snap.targetPlayer->eyePos
                        : refOrigin;

                const uintptr_t viewerSoldier = snap.targetPlayer ? snap.targetPlayer->soldierPtr : 0;
                const uintptr_t viewerCtrl = snap.targetPlayer ? snap.targetPlayer->controlledPtr : 0;

                for (const auto& ep : snap.players.alivePlayers) {
                    if (!ep.isAlive || !ep.hasWorldPos || !math3d::IsValidVec3(ep.worldPos)) {
                        continue;
                    }
                    if (snap.targetPlayer && (ep.id == snap.targetPlayer->id || (ep.addr != 0 && ep.addr == snap.targetPlayer->addr))) {
                        continue;
                    }
                    const bool epIsAlly = snap.targetPlayer ? (ep.team == snap.targetPlayer->team) : (ep.team == 1);
                    if (epIsAlly) {
                        continue;
                    }

                    raycast::RayFilter filter{};
                    filter.mask = raycast::kCollisionMaskSolid;
                    filter.ignoreA0 = viewerSoldier;
                    filter.ignoreA1 = viewerCtrl;
                    filter.ignoreB0 = ep.soldierPtr;
                    filter.ignoreB1 = ep.controlledPtr;

                    // Test head first (catches head-glitches/peeks); if occluded, test chest/torso as fallback
                    const math3d::Vec3 headPt = aim::AimAnalyzer::EnemyHeadPos(ep);
                    raycast::VisResult vis = raycast::CheckLineOfSight(rayCtx, losOrigin, headPt, filter);
                    if (vis == raycast::VisResult::Occluded) {
                        const math3d::Vec3 chestPt = aim::AimAnalyzer::EnemyTrackPos(ep);
                        if (math3d::Vec3Dist(headPt, chestPt) > 0.15f) {
                            const raycast::VisResult chestVis = raycast::CheckLineOfSight(rayCtx, losOrigin, chestPt, filter);
                            if (chestVis == raycast::VisResult::Visible) {
                                vis = raycast::VisResult::Visible;
                            }
                        }
                    }
                    s_espVisCache[ep.id] = vis;
                }
            }
        }
    } else if (!s_espVisCache.empty()) {
        s_espVisCache.clear();
    }

    constexpr float kNearCullZ = 0.25f;
    const ImU32 darkBorder = IM_COL32(0, 0, 0, 220);

    for (const auto& p : snap.players.alivePlayers) {
        if (!p.isAlive || !p.hasWorldPos || !math3d::IsValidVec3(p.worldPos)) {
            continue;
        }

        // Skip currently followed / POV target so its skeleton/box never blocks the camera
        if (snap.targetPlayer && (p.id == snap.targetPlayer->id || (p.addr != 0 && p.addr == snap.targetPlayer->addr))) {
            continue;
        }
        if (cfg.hasSelectedTarget && p.id == cfg.selectedTargetID) {
            continue;
        }
        if (!cfg.povEnabled && snap.demoState.demoActive && snap.demoState.cameraMode != 0 &&
            p.id == snap.demoState.followedPlayerID) {
            continue;
        }

        const bool isAlly = snap.targetPlayer ? (p.team == snap.targetPlayer->team) : (p.team == 1);
        const bool isClosestAimEnemy = (!isAlly && snap.closestEnemy && p.id == snap.closestEnemy->id &&
                                        snap.minAngle <= 12.0f);

        raycast::VisResult enemyVis = raycast::VisResult::Unknown;
        if (!isAlly) {
            const auto vit = s_espVisCache.find(p.id);
            if (vit != s_espVisCache.end()) {
                enemyVis = vit->second;
            }
        }

        ImU32 mainCol = isAlly ? IM_COL32(65, 185, 255, 245) : IM_COL32(255, 70, 70, 250);
        if (!isAlly) {
            if (enemyVis == raycast::VisResult::Visible) {
                mainCol = isClosestAimEnemy ? IM_COL32(255, 215, 40, 255) : IM_COL32(255, 55, 55, 255);
            } else if (enemyVis == raycast::VisResult::Occluded) {
                mainCol = isClosestAimEnemy ? IM_COL32(215, 130, 50, 210) : IM_COL32(185, 65, 145, 185);
            } else if (isClosestAimEnemy) {
                mainCol = IM_COL32(255, 205, 45, 255);
            }
        }

        float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
        float labelCenterX = 0.0f;
        float lowestScreenY = 0.0f;
        bool hasValidBounds = false;
        bool drewSkeleton = false;

        // 1) Derive tight 2D bounds directly from projected world-space skeleton bones when available
        if (p.hasSkeleton && !p.skelPoints.empty()) {
            float minSX = 1e9f, minSY = 1e9f;
            float maxSX = -1e9f, maxSY = -1e9f;
            int projectedCount = 0;

            auto includeWorldPt = [&](const math3d::Vec3& wp) {
                const math3d::Vec3 vp = snap.cam.WorldToView(wp);
                if (!math3d::IsFinite(vp.z) || vp.z < kNearCullZ) {
                    return;
                }
                math3d::Vec2 sp{};
                if (snap.cam.ViewToScreen(vp, snap.screenW, snap.screenH, cfg.fovScale, sp)) {
                    if (sp.x < minSX) minSX = sp.x;
                    if (sp.x > maxSX) maxSX = sp.x;
                    if (sp.y < minSY) minSY = sp.y;
                    if (sp.y > maxSY) maxSY = sp.y;
                    ++projectedCount;
                }
            };

            for (const auto& bp : p.skelPoints) {
                includeWorldPt(bp);
            }
            if (p.hasSkelHead) {
                // Include top of helmet (~12cm above head joint)
                includeWorldPt({p.skelHeadPos.x, p.skelHeadPos.y + 0.12f, p.skelHeadPos.z});
            }

            if (projectedCount >= 4 && (maxSY - minSY) >= 3.0f && (maxSY - minSY) <= snap.screenH * 2.5f) {
                const float rawH = maxSY - minSY;
                const float minBodyW = std::max(4.0f, rawH * 0.28f);
                const float cx = (minSX + maxSX) * 0.5f;
                const float halfW = std::max((maxSX - minSX) * 0.5f + 3.0f, minBodyW * 0.5f);

                x0 = std::round(cx - halfW);
                x1 = std::round(cx + halfW);
                y0 = std::round(minSY - 2.0f);
                y1 = std::round(maxSY + 2.0f);
                labelCenterX = cx;
                lowestScreenY = maxSY;
                hasValidBounds = !(x1 < 0.0f || x0 > snap.screenW || y1 < 0.0f || y0 > snap.screenH);
            }

            if (wantSkeleton && hasValidBounds) {
                // Dark under-stroke pass for contrast on bright desert/snow/sky
                for (const auto& seg : p.skelSegments) {
                    math3d::Vec2 s1{}, s2{};
                    if (snap.cam.ProjectLine3D(seg.a, seg.b, snap.screenW, snap.screenH, cfg.fovScale, s1, s2)) {
                        dl->AddLine(ImVec2(s1.x, s1.y), ImVec2(s2.x, s2.y), darkBorder, 3.0f);
                        drewSkeleton = true;
                    }
                }
                // Crisp team-colored bone pass
                for (const auto& seg : p.skelSegments) {
                    math3d::Vec2 s1{}, s2{};
                    if (snap.cam.ProjectLine3D(seg.a, seg.b, snap.screenW, snap.screenH, cfg.fovScale, s1, s2)) {
                        dl->AddLine(ImVec2(s1.x, s1.y), ImVec2(s2.x, s2.y), mainCol, 1.4f);
                    }
                }
                // Head circle
                if (p.hasSkelHead) {
                    const math3d::Vec3 headCenter{p.skelHeadPos.x, p.skelHeadPos.y + 0.05f, p.skelHeadPos.z};
                    const math3d::Vec3 headTop{p.skelHeadPos.x, p.skelHeadPos.y + 0.14f, p.skelHeadPos.z};
                    math3d::Vec2 sc{}, st{};
                    if (snap.cam.WorldToScreen(headCenter, snap.screenW, snap.screenH, cfg.fovScale, sc) &&
                        snap.cam.WorldToScreen(headTop, snap.screenW, snap.screenH, cfg.fovScale, st)) {
                        const float headR = math3d::ClampF32(std::fabs(sc.y - st.y), 2.5f, 18.0f);
                        dl->AddCircle(ImVec2(sc.x, sc.y), headR, darkBorder, 16, 2.6f);
                        dl->AddCircle(ImVec2(sc.x, sc.y), headR, mainCol, 16, 1.3f);
                    }
                }
            }
        }

        // 2) Fallback bounds (vehicles or distant LODs without active skeleton) using center-corrected feetPos/headPos
        if (!hasValidBounds) {
            const math3d::Vec3 feetWorld = math3d::IsValidVec3(p.feetPos)
                                               ? p.feetPos
                                               : math3d::Vec3{p.worldPos.x, p.worldPos.y - 1.00f, p.worldPos.z};
            math3d::Vec3 headWorld = p.headPos;
            if (!math3d::IsValidVec3(headWorld) || headWorld.y <= feetWorld.y + 0.4f) {
                headWorld = {p.worldPos.x, p.worldPos.y + (p.inVehicle ? 1.50f : 0.62f), p.worldPos.z};
            }

            const math3d::Vec3 vFeet = snap.cam.WorldToView(feetWorld);
            const math3d::Vec3 vHead = snap.cam.WorldToView(headWorld);
            if (!math3d::IsFinite(vFeet.z) || !math3d::IsFinite(vHead.z) ||
                vFeet.z < kNearCullZ || vHead.z < kNearCullZ) {
                continue;
            }

            math3d::Vec2 sFeet{}, sHead{};
            if (!snap.cam.ViewToScreen(vFeet, snap.screenW, snap.screenH, cfg.fovScale, sFeet) ||
                !snap.cam.ViewToScreen(vHead, snap.screenW, snap.screenH, cfg.fovScale, sHead)) {
                continue;
            }

            const float boxH = std::fabs(sFeet.y - sHead.y);
            if (boxH < 3.0f || boxH > snap.screenH * 2.5f) {
                continue;
            }

            const float widthRatio = p.inVehicle ? 0.85f : 0.42f;
            const float boxW = std::max(4.0f, boxH * widthRatio);
            const float cx = (sFeet.x + sHead.x) * 0.5f;

            x0 = std::round(cx - boxW * 0.5f);
            x1 = std::round(cx + boxW * 0.5f);
            y0 = std::round(std::min(sHead.y, sFeet.y));
            y1 = std::round(std::max(sHead.y, sFeet.y));
            labelCenterX = cx;
            lowestScreenY = y1;

            if (x1 < 0.0f || x0 > snap.screenW || y1 < 0.0f || y0 > snap.screenH) {
                continue;
            }
            hasValidBounds = true;
        }

        // Draw 2D box if Box/Both mode is active (or as vehicle/LOD fallback when skeleton wasn't available)
        if (wantBox || (wantSkeleton && !drewSkeleton)) {
            dl->AddRect(ImVec2(x0 - 1.0f, y0 - 1.0f), ImVec2(x1 + 1.0f, y1 + 1.0f), darkBorder, 0.0f, 0, 1.0f);
            if ((x1 - x0) >= 6.0f && (y1 - y0) >= 6.0f) {
                dl->AddRect(ImVec2(x0 + 1.0f, y0 + 1.0f), ImVec2(x1 - 1.0f, y1 - 1.0f), darkBorder, 0.0f, 0, 1.0f);
            }
            dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), mainCol, 0.0f, 0, 1.0f);
        }

        // Distance label centered cleanly below the lowest bone / box bottom
        const float distVal = hasRefOrigin ? math3d::Vec3Dist(refOrigin, p.worldPos) : p.distance;
        if (math3d::IsFinite(distVal) && distVal >= 0.0f && distVal < 10000.0f) {
            char distBuf[32];
            std::snprintf(distBuf, sizeof(distBuf), "%dm", static_cast<int>(std::lround(distVal)));
            const ImVec2 textSz = ImGui::CalcTextSize(distBuf);
            const float tx = std::round(labelCenterX - textSz.x * 0.5f);
            const float ty = std::round(lowestScreenY) + 3.0f;
            AddTextHighContrast(dl, ImVec2(tx, ty), textSz, IM_COL32(255, 244, 120, 255), distBuf);
        }
    }
}

void RenderLasers(ImDrawList* dl, const OverlaySettings& cfg, const FrameSnapshot& snap) {
    if (cfg.laserMode >= 2 || !cfg.hasSelectedTarget || !snap.targetPlayer) {
        return;
    }
    const auto& target = *snap.targetPlayer;
    if (!target.isAlive || !target.hasPose) {
        return;
    }

    const math3d::Vec3 p1 = target.eyePos;
    const math3d::Vec3 p2{
        p1.x + target.lookDir.x * cfg.laserLength,
        p1.y + target.lookDir.y * cfg.laserLength,
        p1.z + target.lookDir.z * cfg.laserLength
    };

    const ImU32 beamCol = IM_COL32(255, 235, 0, 235);
    const ImU32 shadowCol = IM_COL32(0, 0, 0, 200);

    if (cfg.laserMode == 0) {
        math3d::Vec2 s1{}, s2{};
        if (snap.cam.ProjectLine3D(p1, p2, snap.screenW, snap.screenH, cfg.fovScale, s1, s2)) {
            dl->AddLine(ImVec2(s1.x + 1.0f, s1.y + 1.0f), ImVec2(s2.x + 1.0f, s2.y + 1.0f), shadowCol, 1.0f);
            dl->AddLine(ImVec2(s1.x, s1.y), ImVec2(s2.x, s2.y), beamCol, 1.0f);

            math3d::Vec2 sEye{};
            if (snap.cam.WorldToScreen(p1, snap.screenW, snap.screenH, cfg.fovScale, sEye)) {
                if (sEye.x >= 0.0f && sEye.x < snap.screenW && sEye.y >= 0.0f && sEye.y < snap.screenH) {
                    dl->AddCircleFilled(ImVec2(sEye.x, sEye.y), 2.5f, beamCol);
                }
            }
        }
    }

    math3d::Vec2 sEnd{};
    if (snap.cam.WorldToScreen(p2, snap.screenW, snap.screenH, cfg.fovScale, sEnd)) {
        if (sEnd.x >= 0.0f && sEnd.x < snap.screenW && sEnd.y >= 0.0f && sEnd.y < snap.screenH) {
            DrawDiamond(dl, ImVec2(sEnd.x, sEnd.y), 4.5f, beamCol, shadowCol);
        }
    }
}

enum class UavFaction : uint8_t {
    None = 0,
    EU = 1,
    PAC = 2
};

static std::string ToLowerAscii(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char ch : s) {
        out.push_back((ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : static_cast<char>(ch));
    }
    return out;
}

static std::string ReadObjectTemplateNameSafe(uintptr_t tmpl) {
    if (!safemem::IsReadableRange(tmpl, 0x48)) {
        return {};
    }
    // ObjectTemplate::getName() (vt[+0x28] = 0x004B7510) returns std::string at tmpl + 0x0C
    std::string name = safemem::SafeReadStdString(tmpl + 0x0C, 64);
    if (name.empty()) {
        name = safemem::SafeReadStdString(tmpl + 0x28, 64);
    }
    return name;
}

static UavFaction ClassifyCommanderUavTemplateName(const std::string& name) {
    if (name.empty()) {
        return UavFaction::None;
    }
    const std::string lower = ToLowerAscii(name);
    if (lower == "eu_drone") {
        return UavFaction::EU;
    }
    if (lower == "pac_drone") {
        return UavFaction::PAC;
    }
    return UavFaction::None;
}

static bool IsDeployedSonarTemplateName(const std::string& name) {
    if (name.empty()) {
        return false;
    }
    const std::string lower = ToLowerAscii(name);
    return (lower == "bp1_sonar_projectile" || lower == "bp1_grenade_radar_projectile");
}

static uint32_t InferTeamFromNearestPlayer(const game::PlayerListResult& players, const math3d::Vec3& pos, float maxDist = 15.0f) {
    const float maxDistSq = maxDist * maxDist;
    float bestDistSq = maxDistSq;
    uint32_t bestTeam = 0;
    for (const auto& p : players.alivePlayers) {
        if (!p.isAlive || (p.team != 1 && p.team != 2) || (!p.hasWorldPos && !p.hasPose)) {
            continue;
        }
        const math3d::Vec3 pPos = p.hasWorldPos ? p.worldPos : p.eyePos;
        const float dx = pPos.x - pos.x;
        const float dy = pPos.y - pos.y;
        const float dz = pPos.z - pos.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 <= bestDistSq) {
            bestDistSq = d2;
            bestTeam = p.team;
        }
    }
    return bestTeam;
}

static void InferFactionTeams(
    const game::PlayerListResult& players,
    uint32_t& outEuTeam,
    uint32_t& outPacTeam) {
    outEuTeam = 2;
    outPacTeam = 1;
    int checked = 0;
    for (const auto& p : players.alivePlayers) {
        if (checked >= 16) break;
        if (p.soldierPtr == 0 || (p.team != 1 && p.team != 2)) continue;
        uintptr_t tmpl = 0;
        if (!safemem::SafeRead<uintptr_t>(p.soldierPtr + 0x24, tmpl) || tmpl < safemem::kMinUserAddr) {
            continue;
        }
        ++checked;
        const std::string lower = ToLowerAscii(ReadObjectTemplateNameSafe(tmpl));
        if (lower.rfind("eu_", 0) == 0) {
            outEuTeam = p.team;
            outPacTeam = (p.team == 1) ? 2u : 1u;
            return;
        }
        if (lower.rfind("pac_", 0) == 0) {
            outPacTeam = p.team;
            outEuTeam = (p.team == 1) ? 2u : 1u;
            return;
        }
    }
}

static uint32_t ReadObjectTeamSafe(uintptr_t bf2142Base, uintptr_t obj) {
    if (bf2142Base == 0 || !safemem::IsReadableRange(obj, 0x40)) {
        return 0;
    }
    // Walk to root parent (matches CObject::getRootParent at 0x006F1D70)
    uintptr_t cur = obj;
    for (int hop = 0; hop < 6; ++hop) {
        uint8_t rootFlags = 0;
        if (!safemem::SafeRead<uint8_t>(cur + game::offsets::kObjectRootFlags17, rootFlags)) {
            break;
        }
        if ((rootFlags & 0x01) != 0) {
            break;
        }
        uintptr_t parent = 0;
        if (!safemem::SafeRead<uintptr_t>(cur + game::offsets::kObjectParent34, parent) ||
            !safemem::IsReadableRange(parent, 0x40) || parent == cur) {
            break;
        }
        cur = parent;
    }
    // Query IID_PCO (*(bf2142Base + 0x59889C)) via vt[0x0C] and call PCO->vt[0x9C]() (getTeam)
    uint32_t iidPco = 0;
    uintptr_t vt = 0;
    uintptr_t fnQI = 0;
    if (!safemem::SafeRead<uint32_t>(bf2142Base + 0x59889C, iidPco) || iidPco == 0 ||
        !safemem::SafeRead<uintptr_t>(cur, vt) ||
        !safemem::SafeRead<uintptr_t>(vt + 0x0C, fnQI) ||
        !safemem::IsExecutableAddr(fnQI)) {
        return 0;
    }
    using FnQueryIface = uintptr_t(__thiscall*)(void*, uint32_t);
    const uintptr_t pco = reinterpret_cast<FnQueryIface>(fnQI)(reinterpret_cast<void*>(cur), iidPco);
    if (!safemem::IsReadableRange(pco, 0x20)) {
        return 0;
    }
    uintptr_t pcoVt = 0;
    uintptr_t fnGetTeam = 0;
    if (!safemem::SafeRead<uintptr_t>(pco, pcoVt) ||
        !safemem::SafeRead<uintptr_t>(pcoVt + 0x9C, fnGetTeam) ||
        !safemem::IsExecutableAddr(fnGetTeam)) {
        return 0;
    }
    using FnGetTeam = uint32_t(__thiscall*)(void*);
    const uint32_t team = reinterpret_cast<FnGetTeam>(fnGetTeam)(reinterpret_cast<void*>(pco));
    return (team <= 4) ? team : 0;
}

static bool ReadObjectAbilityRadarSafe(
    uintptr_t bf2142Base,
    uintptr_t tmpl,
    bool& outRadialRadar,
    int32_t& outRadarRadius) {
    outRadialRadar = false;
    outRadarRadius = 0;
    if (bf2142Base == 0 || !safemem::IsReadableRange(tmpl, 0x30)) {
        return false;
    }
    uint32_t iidAbility = 0;
    uintptr_t tmplVt = 0;
    uintptr_t fnGetComp = 0;
    if (!safemem::SafeRead<uint32_t>(bf2142Base + 0x518E10, iidAbility) || iidAbility == 0 ||
        !safemem::SafeRead<uintptr_t>(tmpl, tmplVt) ||
        !safemem::SafeRead<uintptr_t>(tmplVt + 0x58, fnGetComp) ||
        !safemem::IsExecutableAddr(fnGetComp)) {
        return false;
    }
    using FnGetComp = uintptr_t(__thiscall*)(void*, uint32_t);
    const uintptr_t abilTmpl = reinterpret_cast<FnGetComp>(fnGetComp)(reinterpret_cast<void*>(tmpl), iidAbility);
    if (!safemem::IsReadableRange(abilTmpl, 0x28)) {
        return false;
    }
    uint8_t radial = 0;
    int32_t radius = 0;
    if (!safemem::SafeRead<uint8_t>(abilTmpl + 0x21, radial) ||
        !safemem::SafeRead<int32_t>(abilTmpl + 0x1C, radius)) {
        return false;
    }
    outRadialRadar = (radial != 0);
    outRadarRadius = radius;
    return true;
}

static bool ReadObjectWorldPosSafe(uintptr_t obj, math3d::Vec3& outPos) {
    if (!safemem::IsReadableRange(obj, 0xE0)) {
        return false;
    }
    uintptr_t vt = 0;
    uintptr_t fnGetTransform = 0;
    if (safemem::SafeRead<uintptr_t>(obj, vt) &&
        safemem::SafeRead<uintptr_t>(vt + game::offsets::kVtObjGetTransform, fnGetTransform) &&
        safemem::IsExecutableAddr(fnGetTransform)) {
        using FnGetTransform = const math3d::Mat4*(__thiscall*)(void*);
        auto fn = reinterpret_cast<FnGetTransform>(fnGetTransform);
        const math3d::Mat4* matPtr = fn(reinterpret_cast<void*>(obj));
        const uintptr_t matAddr = reinterpret_cast<uintptr_t>(matPtr);
        math3d::Mat4 m{};
        if (matAddr >= safemem::kMinUserAddr && safemem::SafeRead<math3d::Mat4>(matAddr, m)) {
            const math3d::Vec3 p{m.m[3][0], m.m[3][1], m.m[3][2]};
            if (std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
                std::fabs(p.x) < 10000.0f && std::fabs(p.y) < 10000.0f && std::fabs(p.z) < 10000.0f) {
                outPos = p;
                return true;
            }
        }
    }
    // Fallback to standard CObject m_transform (+0x88, translation at +0xB8)
    math3d::Vec3 p{};
    if (safemem::SafeRead<math3d::Vec3>(obj + 0xB8, p) &&
        std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
        std::fabs(p.x) < 10000.0f && std::fabs(p.y) < 10000.0f && std::fabs(p.z) < 10000.0f) {
        outPos = p;
        return true;
    }
    return false;
}

static void ReadActiveUAVs(
    uintptr_t bf2142Base,
    const game::PlayerListResult& players,
    std::vector<ActiveUavZone>& out) {
    out.clear();
    if (bf2142Base == 0) {
        return;
    }

    auto appendUnique = [&](const ActiveUavZone& cand) {
        for (const auto& existing : out) {
            if (existing.obj != 0 && existing.obj == cand.obj) {
                return;
            }
            const float dx = existing.pos.x - cand.pos.x;
            const float dz = existing.pos.z - cand.pos.z;
            if ((dx * dx + dz * dz) < 25.0f && existing.team == cand.team) {
                return;
            }
        }
        out.push_back(cand);
    };

    // 1. UAVManager singleton (BF2142.exe + 0x667410)
    uint8_t initGuard = 0;
    if (safemem::SafeRead<uint8_t>(bf2142Base + 0x667444, initGuard) && initGuard != 0) {
        const uintptr_t uavMgrAddr = bf2142Base + 0x667410;
        for (int teamIdx = 1; teamIdx <= 2; ++teamIdx) {
            uintptr_t entryPtr = 0;
            const uint32_t entryOff = (teamIdx == 1) ? 0x08u : 0x0Cu;
            if (!safemem::SafeRead<uintptr_t>(uavMgrAddr + entryOff, entryPtr) ||
                !safemem::IsReadableRange(entryPtr, 0x18)) {
                continue;
            }
            uintptr_t listHead = 0;
            uint32_t activeCount = 0;
            int32_t owningTeam = 0;
            if (!safemem::SafeRead<uintptr_t>(entryPtr + 0x08, listHead) ||
                !safemem::SafeRead<uint32_t>(entryPtr + 0x0C, activeCount) ||
                activeCount == 0 || activeCount > 32 ||
                !safemem::IsReadableRange(listHead, 0x0C)) {
                continue;
            }
            safemem::SafeRead<int32_t>(entryPtr + 0x10, owningTeam);
            const uint32_t uavTeam = (owningTeam == 1 || owningTeam == 2)
                                         ? static_cast<uint32_t>(owningTeam)
                                         : static_cast<uint32_t>(teamIdx);

            uintptr_t node = 0;
            if (!safemem::SafeRead<uintptr_t>(listHead, node)) {
                continue;
            }
            for (uint32_t k = 0; k < activeCount && k < 16 && node != 0 && node != listHead; ++k) {
                uintptr_t nextNode = 0;
                uintptr_t uavObj = 0;
                if (!safemem::SafeRead<uintptr_t>(node, nextNode) ||
                    !safemem::SafeRead<uintptr_t>(node + 0x08, uavObj)) {
                    break;
                }
                if (safemem::IsReadableRange(uavObj, 0x30)) {
                    uint8_t objFlags = 0;
                    safemem::SafeRead<uint8_t>(uavObj + game::offsets::kObjectFlags, objFlags);
                    if ((objFlags & game::offsets::kObjectFlagDead) == 0) {
                        math3d::Vec3 pos{};
                        if (ReadObjectWorldPosSafe(uavObj, pos)) {
                            float radius = 50.0f;
                            uintptr_t tmpl = 0;
                            if (safemem::SafeRead<uintptr_t>(uavObj + 0x24, tmpl) &&
                                safemem::IsReadableRange(tmpl, 0x2A8)) {
                                float rawRad = 0.0f;
                                if (safemem::SafeRead<float>(tmpl + 0x2A0, rawRad) &&
                                    std::isfinite(rawRad) && rawRad > 1.0f && rawRad <= 250.0f) {
                                    radius = rawRad;
                                }
                            }
                            appendUnique(ActiveUavZone{uavObj, pos, radius, uavTeam});
                        }
                    }
                }
                node = nextNode;
            }
        }
    }

    // 2. Cached ObjectManager scan (throttled ~5 Hz) for Commander UAVs ("eu_drone" / "pac_drone"),
    //    deployed Motion Sonars ("bp1_sonar_projectile" / "bp1_grenade_radar_projectile"),
    //    and active RadialRadar objects (AbilityComponentTemplate +0x21 != 0, radius +0x1C)
    struct TmplUavCacheEntry {
        bool isUav = false;
        bool isRadialRadar = false;
        bool isSonar = false;
        UavFaction faction = UavFaction::None;
        float radius = 50.0f;
    };
    struct CachedObjUav {
        uintptr_t obj = 0;
        uintptr_t tmpl = 0;
        UavFaction faction = UavFaction::None;
        float radius = 50.0f;
        uint32_t team = 0;
        bool isRadialRadar = false;
        bool isSonar = false;
        math3d::Vec3 pos{};
    };

    static uintptr_t s_lastObjMgr = 0;
    static std::chrono::steady_clock::time_point s_lastScanTime{};
    static std::unordered_map<uintptr_t, TmplUavCacheEntry> s_tmplCache;
    static std::unordered_map<uintptr_t, uint32_t> s_sonarInferredTeam;
    static std::vector<CachedObjUav> s_cachedObjUavs;

    uintptr_t objMgr = 0;
    if (!safemem::SafeRead<uintptr_t>(bf2142Base + 0x685220, objMgr) ||
        !safemem::IsReadableRange(objMgr, 0xB8)) {
        s_cachedObjUavs.clear();
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    const bool mgrChanged = (objMgr != s_lastObjMgr);
    if (mgrChanged) {
        s_lastObjMgr = objMgr;
        s_tmplCache.clear();
        s_sonarInferredTeam.clear();
        s_cachedObjUavs.clear();
    }

    const float elapsedMs = std::chrono::duration<float, std::milli>(now - s_lastScanTime).count();
    if (mgrChanged || s_lastScanTime.time_since_epoch().count() == 0 || elapsedMs >= 200.0f) {
        s_lastScanTime = now;
        s_cachedObjUavs.clear();

        uintptr_t mapHead = 0;
        uint32_t mapSize = 0;
        safemem::SafeRead<uintptr_t>(objMgr + 0xAC, mapHead);
        safemem::SafeRead<uint32_t>(objMgr + 0xB0, mapSize);

        if (safemem::IsReadableRange(mapHead, 0x18) && mapSize > 0 && mapSize < 65536) {
            uint32_t euTeam = 2;
            uint32_t pacTeam = 1;
            InferFactionTeams(players, euTeam, pacTeam);

            uintptr_t root = 0;
            safemem::SafeRead<uintptr_t>(mapHead + 0x04, root);
            std::vector<uintptr_t> stack;
            stack.reserve(64);
            if (root != 0 && root != mapHead) {
                stack.push_back(root);
            }

            if (s_tmplCache.size() > 4096) {
                s_tmplCache.clear();
            }

            const int maxNodes = static_cast<int>(std::min<uint32_t>(mapSize + 64u, 32768u));
            int visited = 0;
            while (!stack.empty() && visited < maxNodes) {
                const uintptr_t n = stack.back();
                stack.pop_back();
                if (n == 0 || n == mapHead || !safemem::IsReadableRange(n, 0x18)) {
                    continue;
                }
                uint8_t isNil = 1;
                safemem::SafeRead<uint8_t>(n + 0x15, isNil);
                if (isNil != 0) {
                    continue;
                }
                ++visited;

                uintptr_t left = 0, right = 0, obj = 0;
                safemem::SafeRead<uintptr_t>(n + 0x00, left);
                safemem::SafeRead<uintptr_t>(n + 0x08, right);
                safemem::SafeRead<uintptr_t>(n + 0x10, obj);
                if (right != 0 && right != mapHead) stack.push_back(right);
                if (left != 0 && left != mapHead) stack.push_back(left);

                if (!safemem::IsReadableRange(obj, 0x30)) {
                    continue;
                }
                uint8_t objFlags = 0;
                safemem::SafeRead<uint8_t>(obj + game::offsets::kObjectFlags, objFlags);
                if ((objFlags & game::offsets::kObjectFlagDead) != 0) {
                    continue;
                }
                uintptr_t tmpl = 0;
                if (!safemem::SafeRead<uintptr_t>(obj + 0x24, tmpl) || tmpl < safemem::kMinUserAddr) {
                    continue;
                }

                auto it = s_tmplCache.find(tmpl);
                if (it == s_tmplCache.end()) {
                    TmplUavCacheEntry entry{};
                    if (safemem::IsReadableRange(tmpl, 0x48)) {
                        const std::string tName = ReadObjectTemplateNameSafe(tmpl);
                        entry.faction = ClassifyCommanderUavTemplateName(tName);
                        if (entry.faction != UavFaction::None) {
                            entry.isUav = true;
                        }
                        if (IsDeployedSonarTemplateName(tName)) {
                            entry.isSonar = true;
                            entry.radius = 25.0f;
                        }
                        if (safemem::IsReadableRange(tmpl, 0x2A8)) {
                            uint32_t vehType = 0;
                            float rawRad = 0.0f;
                            if (safemem::SafeRead<uint32_t>(tmpl + 0x29C, vehType) && vehType == 7) {
                                entry.isUav = true;
                            }
                            if (entry.isUav && safemem::SafeRead<float>(tmpl + 0x2A0, rawRad) &&
                                std::isfinite(rawRad) && rawRad > 1.0f && rawRad <= 250.0f) {
                                entry.radius = rawRad;
                            }
                        }
                        if (!entry.isUav && !entry.isSonar) {
                            bool radial = false;
                            int32_t radMeters = 0;
                            if (ReadObjectAbilityRadarSafe(bf2142Base, tmpl, radial, radMeters) && radial) {
                                entry.isRadialRadar = true;
                                entry.radius = (radMeters >= 5 && radMeters <= 250)
                                                   ? static_cast<float>(radMeters)
                                                   : 30.0f;
                            }
                        }
                    }
                    it = s_tmplCache.emplace(tmpl, entry).first;
                }

                if (!it->second.isUav && !it->second.isRadialRadar && !it->second.isSonar) {
                    continue;
                }

                math3d::Vec3 pos{};
                if (!ReadObjectWorldPosSafe(obj, pos)) {
                    continue;
                }
                uint32_t team = ReadObjectTeamSafe(bf2142Base, obj);
                if (team == 0) {
                    if (it->second.faction == UavFaction::EU) {
                        team = euTeam;
                    } else if (it->second.faction == UavFaction::PAC) {
                        team = pacTeam;
                    } else if (it->second.isSonar) {
                        // Infer team once from nearest alive player within 15m when first seen; fallback 0 (neutral)
                        auto sit = s_sonarInferredTeam.find(obj);
                        if (sit == s_sonarInferredTeam.end()) {
                            const uint32_t inferred = InferTeamFromNearestPlayer(players, pos, 15.0f);
                            if (s_sonarInferredTeam.size() > 256) s_sonarInferredTeam.clear();
                            sit = s_sonarInferredTeam.emplace(obj, inferred).first;
                        }
                        team = sit->second;
                    }
                }
                s_cachedObjUavs.push_back(CachedObjUav{
                    obj, tmpl, it->second.faction, it->second.radius, team,
                    it->second.isRadialRadar, it->second.isSonar, pos
                });
            }
        }
    } else {
        // Between scans, refresh live world position of already-found UAV objects at full frame rate
        for (auto it = s_cachedObjUavs.begin(); it != s_cachedObjUavs.end();) {
            uint8_t objFlags = 0;
            uintptr_t curTmpl = 0;
            math3d::Vec3 pos{};
            if (!safemem::IsReadableRange(it->obj, 0x30) ||
                !safemem::SafeRead<uint8_t>(it->obj + game::offsets::kObjectFlags, objFlags) ||
                (objFlags & game::offsets::kObjectFlagDead) != 0 ||
                !safemem::SafeRead<uintptr_t>(it->obj + 0x24, curTmpl) ||
                curTmpl != it->tmpl ||
                !ReadObjectWorldPosSafe(it->obj, pos)) {
                it = s_cachedObjUavs.erase(it);
                continue;
            }
            it->pos = pos;
            ++it;
        }
    }

    for (const auto& u : s_cachedObjUavs) {
        appendUnique(ActiveUavZone{u.obj, u.pos, u.radius, u.team, u.isRadialRadar, u.isSonar});
    }
}

struct IntelLosCacheEntry {
    bool visible = false;
    std::string source;
    std::chrono::steady_clock::time_point lastCheck{};
};

struct IntelEnemyTrack {
    bool wasDetected = false;
    std::chrono::steady_clock::time_point lastEventTime{};
};

static std::string FormatWallClockHMS() {
    std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
    localtime_s(&tmBuf, &now);
    char ts[16] = {};
    std::strftime(ts, sizeof(ts), "[%H:%M:%S]", &tmBuf);
    return std::string(ts);
}

static bool IsEnemyVisibleToTeamCached(
    const FrameSnapshot& snap,
    const game::PlayerInfo& enemy,
    const std::vector<const game::PlayerInfo*>& allies,
    bool hasRayCtx,
    const raycast::EngineContext& rayCtx,
    std::string& outSource) {
    static std::unordered_map<int32_t, IntelLosCacheEntry> s_intelLosCache;
    static int32_t s_lastWatchedTeam = -1;

    const int32_t curTeam = snap.targetPlayer ? static_cast<int32_t>(snap.targetPlayer->team) : 1;
    if (curTeam != s_lastWatchedTeam) {
        s_intelLosCache.clear();
        s_lastWatchedTeam = curTeam;
    }

    const auto now = std::chrono::steady_clock::now();
    auto& entry = s_intelLosCache[enemy.id];
    const float ageMs = (entry.lastCheck.time_since_epoch().count() == 0)
                            ? 9999.0f
                            : std::chrono::duration<float, std::milli>(now - entry.lastCheck).count();
    if (ageMs < 100.0f) { // ~10 Hz throttle per enemy
        if (entry.visible) {
            outSource = entry.source;
        }
        return entry.visible;
    }
    entry.lastCheck = now;

    if (!hasRayCtx) {
        entry.visible = false;
        entry.source.clear();
        return false;
    }

    // Target aim point on enemy: chest/upper-torso or head
    math3d::Vec3 enemyPt = enemy.hasWorldPos
                               ? math3d::Vec3{enemy.worldPos.x, enemy.worldPos.y + 0.35f, enemy.worldPos.z}
                               : (enemy.hasPose ? enemy.eyePos : enemy.headPos);

    auto checkObserver = [&](const game::PlayerInfo& obs, float maxDist) -> bool {
        if (!obs.isAlive || (!obs.hasPose && !obs.hasWorldPos)) {
            return false;
        }
        const math3d::Vec3 obsEye = obs.hasPose
                                        ? obs.eyePos
                                        : math3d::Vec3{obs.worldPos.x, obs.worldPos.y + 0.45f, obs.worldPos.z};
        const float dist = math3d::Vec3Dist(obsEye, enemyPt);
        if (dist <= 0.4f) {
            return true;
        }
        if (dist > maxDist) {
            return false;
        }
        raycast::RayFilter rf{};
        rf.mask = raycast::kCollisionMaskSolid;
        rf.ignoreA0 = obs.soldierPtr;
        rf.ignoreA1 = obs.controlledPtr;
        rf.ignoreB0 = enemy.soldierPtr;
        rf.ignoreB1 = enemy.controlledPtr;
        return raycast::CheckLineOfSight(rayCtx, obsEye, enemyPt, rf) == raycast::VisResult::Visible;
    };

    // 1. Direct LOS from watched target (up to 200m)
    if (snap.targetPlayer && checkObserver(*snap.targetPlayer, 200.0f)) {
        entry.visible = true;
        entry.source = "Target";
        outSource = entry.source;
        return true;
    }

    // 2. Direct LOS from nearest alive teammates within 150m (up to 6 closest to keep FPS high)
    struct AllyCandidate {
        const game::PlayerInfo* p;
        float distSq;
    };
    AllyCandidate cands[32];
    size_t nCands = 0;
    constexpr float kMaxAllyRangeSq = 150.0f * 150.0f;
    for (const auto* ally : allies) {
        if (!ally || (snap.targetPlayer && ally->id == snap.targetPlayer->id)) {
            continue;
        }
        const math3d::Vec3 aPos = ally->hasWorldPos ? ally->worldPos : ally->eyePos;
        const float dx = aPos.x - enemyPt.x;
        const float dy = aPos.y - enemyPt.y;
        const float dz = aPos.z - enemyPt.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 <= kMaxAllyRangeSq && nCands < 32) {
            cands[nCands++] = AllyCandidate{ally, d2};
        }
    }
    const size_t checkLimit = std::min<size_t>(nCands, 6);
    if (checkLimit > 1) {
        std::partial_sort(cands, cands + checkLimit, cands + nCands,
                          [](const AllyCandidate& a, const AllyCandidate& b) { return a.distSq < b.distSq; });
    }
    for (size_t i = 0; i < checkLimit; ++i) {
        if (checkObserver(*cands[i].p, 150.0f)) {
            entry.visible = true;
            entry.source = cands[i].p->name.empty() ? "Ally" : TruncateUTF8(cands[i].p->name, 14);
            outSource = entry.source;
            return true;
        }
    }

    entry.visible = false;
    entry.source.clear();
    return false;
}

void DrawRadarContents(
    ImDrawList* dl,
    OverlaySettings& cfg,
    const FrameSnapshot& snap,
    float rx0, float ry0, float radarSize, float scale,
    bool hoveredOrDragging) {
    const float rx1 = rx0 + radarSize;
    const float ry1 = ry0 + radarSize;
    const float rcx = rx0 + radarSize * 0.5f;
    const float rcy = ry0 + radarSize * 0.5f;
    const float rAlpha = math3d::ClampF32(cfg.radarOpacity, 0.25f, 1.0f);

    // Base dark background (fallback when minimap texture is unavailable or outside map bounds)
    dl->AddRectFilled(ImVec2(rx0, ry0), ImVec2(rx1, ry1),
                      IM_COL32(14, 18, 24, static_cast<int>(215.0f * rAlpha)), 3.0f);

    // Determine radar center in world (X, Z) ground plane (Y is vertical altitude in Refractor 2)
    math3d::Vec3 centerPos{};
    bool hasCenter = false;
    if (snap.targetPlayer && snap.targetPlayer->isAlive &&
        (snap.targetPlayer->hasWorldPos || snap.targetPlayer->hasPose)) {
        centerPos = snap.targetPlayer->hasWorldPos ? snap.targetPlayer->worldPos : snap.targetPlayer->eyePos;
        hasCenter = true;
    } else if (math3d::IsValidVec3(snap.cam.pos) &&
               (std::fabs(snap.cam.pos.x) > 0.1f || std::fabs(snap.cam.pos.z) > 0.1f)) {
        centerPos = snap.cam.pos;
        hasCenter = true;
    }

    // Orthonormal 2D basis in XZ ground plane:
    // Forward = unit (fx, fz)
    // In DirectX left-handed (+X East/Right, +Y Up, +Z North/Forward):
    // Up(0,1,0) x Forward(fx,0,fz) = Right(fz, 0, -fx).
    // Note: Camera ViewMatrix stores camera Forward in column 2: (m[0][2], m[1][2], m[2][2]).
    float fwdX = 0.0f;
    float fwdZ = 1.0f;
    if (snap.targetPlayer && snap.targetPlayer->isAlive && snap.targetPlayer->hasPose) {
        fwdX = snap.targetPlayer->lookDir.x;
        fwdZ = snap.targetPlayer->lookDir.z;
    } else {
        fwdX = snap.cam.viewMatrix.m[0][2];
        fwdZ = snap.cam.viewMatrix.m[2][2];
    }
    const float fwdLen = std::hypot(fwdX, fwdZ);
    if (fwdLen > 1e-4f) {
        fwdX /= fwdLen;
        fwdZ /= fwdLen;
    } else {
        fwdX = 0.0f;
        fwdZ = 1.0f;
    }
    const float rightX = fwdZ;
    const float rightZ = -fwdX;

    const float dotR = std::max(2.5f, std::round(3.0f * scale));
    constexpr float kRadarRange = 160.0f;
    const float pad = dotR + 3.0f;
    const float usableHalf = radarSize * 0.5f - pad;

    // Render native BF2142 ingameMap.dds texture underneath grid, UAV rings, and player dots.
    // Projecting the 4 playable map world corners (NW, NE, SE, SW) with the exact same radar basis
    // guarantees 1:1 alignment with dots/UAVs in both ALL and VIEW modes with zero UV wrap artifacts.
#ifdef DEMO_ONLY_BUILD
    const bool allowMinimapTex = snap.demoState.demoActive;
#else
    const bool allowMinimapTex = true;
#endif
    if (allowMinimapTex && hasCenter && snap.minimapTex != nullptr) {
        auto worldToRadarPx = [&](float wx, float wz) -> ImVec2 {
            const float dx = wx - centerPos.x;
            const float dz = wz - centerPos.z;
            const float lr = dx * rightX + dz * rightZ;
            const float lf = dx * fwdX + dz * fwdZ;
            return ImVec2(rcx + (lr / kRadarRange) * usableHalf,
                          rcy - (lf / kRadarRange) * usableHalf);
        };
        const auto& b = snap.minimapBounds;
        // BF2142 verified UV mapping (0x0077EFD8..0x0077F073): +X -> +U, +Z (North) -> -V (top)
        const ImVec2 pNW = worldToRadarPx(b.minX, b.maxZ); // UV (0, 0)
        const ImVec2 pNE = worldToRadarPx(b.maxX, b.maxZ); // UV (1, 0)
        const ImVec2 pSE = worldToRadarPx(b.maxX, b.minZ); // UV (1, 1)
        const ImVec2 pSW = worldToRadarPx(b.minX, b.minZ); // UV (0, 1)

        dl->PushClipRect(ImVec2(rx0 + 1.0f, ry0 + 1.0f), ImVec2(rx1 - 1.0f, ry1 - 1.0f), true);
        dl->AddImageQuad(reinterpret_cast<ImTextureID>(snap.minimapTex),
                         pNW, pNE, pSE, pSW,
                         ImVec2(0.0f, 0.0f), ImVec2(1.0f, 0.0f),
                         ImVec2(1.0f, 1.0f), ImVec2(0.0f, 1.0f),
                         IM_COL32(205, 215, 225, static_cast<int>(225.0f * rAlpha)));
        dl->PopClipRect();
    }

    // Subtle crosshair grid & 90 deg FOV guide lines over the map
    const ImU32 gridCol = (snap.minimapTex != nullptr)
                              ? IM_COL32(200, 220, 240, static_cast<int>(65.0f * rAlpha))
                              : IM_COL32(42, 54, 70, static_cast<int>(200.0f * rAlpha));
    dl->AddLine(ImVec2(rx0 + 1.0f, rcy), ImVec2(rx1 - 1.0f, rcy), gridCol, 1.0f);
    dl->AddLine(ImVec2(rcx, ry0 + 1.0f), ImVec2(rcx, ry1 - 1.0f), gridCol, 1.0f);

    const float coneLen = radarSize * 0.42f * 0.70710678f;
    const int coneAlpha = static_cast<int>(145.0f * rAlpha);
    dl->AddLine(ImVec2(rcx, rcy), ImVec2(rcx - coneLen, rcy - coneLen), IM_COL32(220, 200, 90, coneAlpha), 1.0f);
    dl->AddLine(ImVec2(rcx, rcy), ImVec2(rcx + coneLen, rcy - coneLen), IM_COL32(220, 200, 90, coneAlpha), 1.0f);

    const ImU32 borderCol = hoveredOrDragging
                                ? IM_COL32(255, 220, 80, 250)
                                : IM_COL32(68, 86, 110, static_cast<int>(235.0f * rAlpha));
    dl->AddRect(ImVec2(rx0, ry0), ImVec2(rx1, ry1), borderCol, 3.0f, 0, 1.0f);

    if (hasCenter) {
        constexpr float kViewRange = 100.0f;
        const float cosHalfCone = std::cos(55.0f * kPi / 180.0f);

        const bool drawEnemyCones = snap.demoState.demoActive;
        const bool hasTargetForAimCheck = drawEnemyCones && snap.targetPlayer && snap.targetPlayer->isAlive &&
                                          (snap.targetPlayer->hasPose || snap.targetPlayer->hasWorldPos);
        const math3d::Vec3 targetAimPt = hasTargetForAimCheck
                                             ? (snap.targetPlayer->hasPose ? snap.targetPlayer->eyePos : snap.targetPlayer->worldPos)
                                             : math3d::Vec3{};

        dl->PushClipRect(ImVec2(rx0 + 1.0f, ry0 + 1.0f), ImVec2(rx1 - 1.0f, ry1 - 1.0f), true);

#ifdef DEMO_ONLY_BUILD
        const bool allowUavRings = snap.demoState.demoActive;
#else
        const bool allowUavRings = true;
#endif
        const bool intelMode = (cfg.radarMode == 2);
        std::vector<ActiveUavZone> uavZones;
        if (allowUavRings && snap.bf2142Base != 0) {
            ReadActiveUAVs(snap.bf2142Base, snap.players, uavZones);
            for (const auto& uav : uavZones) {
                const bool uavNeutral = (uav.team == 0);
                const bool uavIsAlly = !uavNeutral && (snap.targetPlayer ? (uav.team == snap.targetPlayer->team) : (uav.team == 1));
                const bool allowInIntel = uavIsAlly || (uav.isSonar && uavNeutral);
                if (intelMode && !allowInIntel) {
                    continue; // In Intel mode, only show friendly UAV/radar or friendly/neutral deployed sonars
                }
                const float udx = uav.pos.x - centerPos.x;
                const float udz = uav.pos.z - centerPos.z;
                const float uLocalRight = udx * rightX + udz * rightZ;
                const float uLocalFwd = udx * fwdX + udz * fwdZ;
                const float ux = rcx + (uLocalRight / kRadarRange) * usableHalf;
                const float uy = rcy - (uLocalFwd / kRadarRange) * usableHalf;
                const float radPx = (uav.radius / kRadarRange) * usableHalf;

                if (ux + radPx < rx0 || ux - radPx > rx1 || uy + radPx < ry0 || uy - radPx > ry1) {
                    continue;
                }
                ImU32 fillCol = 0, ringCol = 0, lblCol = 0;
                if (uav.isSonar) {
                    if (uavNeutral) {
                        fillCol = IM_COL32(255, 200, 65, 28);
                        ringCol = IM_COL32(255, 215, 85, 185);
                        lblCol = IM_COL32(255, 230, 125, 225);
                    } else if (uavIsAlly) {
                        fillCol = IM_COL32(60, 225, 210, 28);
                        ringCol = IM_COL32(85, 240, 225, 185);
                        lblCol = IM_COL32(140, 250, 240, 225);
                    } else {
                        fillCol = IM_COL32(255, 110, 75, 24);
                        ringCol = IM_COL32(255, 125, 85, 175);
                        lblCol = IM_COL32(255, 160, 130, 220);
                    }
                } else {
                    fillCol = uavIsAlly ? IM_COL32(65, 175, 255, 28) : IM_COL32(255, 85, 70, 28);
                    ringCol = uavIsAlly ? IM_COL32(80, 195, 255, 180) : IM_COL32(255, 105, 85, 180);
                    lblCol = uavIsAlly ? IM_COL32(130, 220, 255, 220) : IM_COL32(255, 145, 125, 220);
                }

                dl->AddCircleFilled(ImVec2(ux, uy), radPx, fillCol, 32);
                dl->AddCircle(ImVec2(ux, uy), radPx, ringCol, 32, 1.3f);
                if (ux >= rx0 + 4.0f && ux <= rx1 - 4.0f && uy >= ry0 + 4.0f && uy <= ry1 - 4.0f) {
                    dl->AddCircleFilled(ImVec2(ux, uy), 2.0f, ringCol);
                    const char* zoneLbl = uav.isSonar ? "SONAR" : (uav.isRadialRadar ? "RADAR" : "UAV");
                    AddTextShadow(dl, ImVec2(ux + 4.0f, uy - 7.0f), lblCol, zoneLbl);
                }
            }
        }

        // Pre-collect alive teammates & raycast context once per frame for Intel mode
        std::vector<const game::PlayerInfo*> intelAllies;
        raycast::EngineContext intelRayCtx{};
        bool hasIntelRayCtx = false;
        if (intelMode && allowUavRings) {
            intelAllies.reserve(24);
            for (const auto& cand : snap.players.alivePlayers) {
                const bool candAlly = snap.targetPlayer ? (cand.team == snap.targetPlayer->team) : (cand.team == 1);
                if (candAlly && (cand.hasWorldPos || cand.hasPose)) {
                    intelAllies.push_back(&cand);
                }
            }
            if (snap.bf2142Base != 0 && !raycast::IsDisabledByFault()) {
                hasIntelRayCtx = raycast::ResolveContext(snap.bf2142Base, intelRayCtx);
            }
        }

        // Per-enemy hidden -> detected tracker for Intel Spot Feed (5s per-enemy cooldown)
        static std::unordered_map<int32_t, IntelEnemyTrack> s_intelTrack;
        static int32_t s_lastIntelTeam = -1;
        const int32_t watchedTeam = snap.targetPlayer ? static_cast<int32_t>(snap.targetPlayer->team) : 1;
        if (!intelMode || !snap.demoState.demoActive || watchedTeam != s_lastIntelTeam) {
            s_intelTrack.clear();
            cfg.intelFeed.clear();
            s_lastIntelTeam = watchedTeam;
        }
        const auto nowTp = std::chrono::steady_clock::now();

        for (const auto& p : snap.players.alivePlayers) {
            if (!p.hasWorldPos && !p.hasPose) {
                continue;
            }
            if (snap.targetPlayer && p.id == snap.targetPlayer->id) {
                continue;
            }

            const math3d::Vec3 pPos = p.hasWorldPos ? p.worldPos : p.eyePos;
            const float dx = pPos.x - centerPos.x; // World X (East-West)
            const float dz = pPos.z - centerPos.z; // World Z (North-South)

            const float localRight = dx * rightX + dz * rightZ;
            const float localFwd = dx * fwdX + dz * fwdZ;

            const bool isAlly = snap.targetPlayer ? (p.team == snap.targetPlayer->team) : (p.team == 1);

            if (cfg.radarMode == 1 && !isAlly) {
                const float dist2D = std::hypot(dx, dz);
                const bool inRange = (dist2D <= kViewRange);
                const bool inCone = (dist2D > 0.01f) && ((localFwd / dist2D) >= cosHalfCone);
                if (!inRange && !inCone) {
                    continue;
                }
            } else if (intelMode && !isAlly) {
                // Show enemy in Intel mode ONLY if inside a friendly UAV/radar zone OR visible via team LOS
                bool detected = false;
                bool detectedByUavOrRadar = false;
                std::string spotSource;
                for (const auto& uav : uavZones) {
                    const bool uavNeutral = (uav.team == 0);
                    const bool uavIsAlly = !uavNeutral && (snap.targetPlayer ? (uav.team == snap.targetPlayer->team) : (uav.team == 1));
                    if (!uavIsAlly && !(uav.isSonar && uavNeutral)) continue;
                    const float ux = pPos.x - uav.pos.x;
                    const float uz = pPos.z - uav.pos.z;
                    if ((ux * ux + uz * uz) <= (uav.radius * uav.radius)) {
                        detected = true;
                        detectedByUavOrRadar = true;
                        spotSource = uav.isSonar ? "Sonar" : (uav.isRadialRadar ? "Radar" : "UAV");
                        break;
                    }
                }
                if (!detected) {
                    detected = IsEnemyVisibleToTeamCached(snap, p, intelAllies, hasIntelRayCtx, intelRayCtx, spotSource);
                }

                if (snap.demoState.demoActive) {
                    auto& tr = s_intelTrack[p.id];
                    if (detected && !tr.wasDetected) {
                        const float cdSec = (tr.lastEventTime.time_since_epoch().count() == 0)
                                                ? 999.0f
                                                : std::chrono::duration<float>(nowTp - tr.lastEventTime).count();
                        if (cdSec >= 5.0f) {
                            IntelSpotEvent ev{};
                            ev.timestamp = FormatWallClockHMS();
                            ev.source = spotSource.empty() ? "LOS" : spotSource;
                            if (detectedByUavOrRadar) {
                                if (spotSource == "Sonar") ev.tag = "[SONAR]";
                                else if (spotSource == "Radar") ev.tag = "[RADAR]";
                                else ev.tag = "[UAV]";
                            } else {
                                ev.tag = "[LOS]";
                            }
                            ev.enemyName = p.name.empty() ? ("ID " + std::to_string(p.id)) : TruncateUTF8(p.name, 14);
                            ev.isUavOrRadar = detectedByUavOrRadar;
                            ev.time = nowTp;
                            cfg.intelFeed.insert(cfg.intelFeed.begin(), std::move(ev));
                            if (cfg.intelFeed.size() > 5) {
                                cfg.intelFeed.resize(5);
                            }
                            tr.lastEventTime = nowTp;
                        }
                    }
                    tr.wasDetected = detected;
                }

                if (!detected) {
                    continue;
                }
            }

            // Radial clamping preserves true bearing angle when outside radar range
            float normX = localRight / kRadarRange;
            float normY = localFwd / kRadarRange;
            const float maxAbs = std::max(std::fabs(normX), std::fabs(normY));
            const bool clampedAtEdge = (maxAbs > 1.0f);
            if (clampedAtEdge) {
                normX /= maxAbs;
                normY /= maxAbs;
            }

            const float px = rcx + normX * usableHalf;
            const float py = rcy - normY * usableHalf;

            bool aimingAtTarget = false;
            if (drawEnemyCones && !isAlly && !clampedAtEdge) {
                // Prefer live CViewMatrix lookDir when fresh; otherwise use live CSoldier/PCO WorldMatrix row 2 (bodyForward).
                // Skip drawing if neither is valid so stale/zero vectors never produce bogus cones.
                math3d::Vec3 faceVec{};
                bool hasFaceVec = false;
                if (p.hasPose && math3d::IsValidVec3(p.lookDir)) {
                    faceVec = p.lookDir;
                    hasFaceVec = true;
                } else if (p.hasBodyForward && math3d::IsValidVec3(p.bodyForward)) {
                    faceVec = p.bodyForward;
                    hasFaceVec = true;
                }

                const float eLen = hasFaceVec ? std::hypot(faceVec.x, faceVec.z) : 0.0f;
                if (eLen > 0.1f) {
                    const float eFwdX = faceVec.x / eLen;
                    const float eFwdZ = faceVec.z / eLen;
                    const float dirRight = eFwdX * rightX + eFwdZ * rightZ;
                    const float dirFwd = eFwdX * fwdX + eFwdZ * fwdZ;
                    const float sx = dirRight;
                    const float sy = -dirFwd;

                    if (hasTargetForAimCheck) {
                        const float toTx = targetAimPt.x - pPos.x;
                        const float toTz = targetAimPt.z - pPos.z;
                        const float dist2D = std::hypot(toTx, toTz);
                        if (dist2D > 0.5f && dist2D <= 180.0f) {
                            const float dotH = math3d::ClampF32((eFwdX * toTx + eFwdZ * toTz) / dist2D, -1.0f, 1.0f);
                            if (dotH >= 0.9848f) { // within ~10 deg horizontal bearing
                                aimingAtTarget = true;
                            }
                        }
                    }

                    // Compact, clean FOV cone + short look-direction tick
                    const float coneR = (aimingAtTarget ? 15.0f : 10.5f) * scale;
                    const float tickR = (aimingAtTarget ? 11.5f : 7.5f) * scale;
                    constexpr float kCosHalf = 0.96126170f; // cos(16 deg)
                    constexpr float kSinHalf = 0.27563736f; // sin(16 deg)
                    const ImVec2 p0(px, py);
                    const ImVec2 pL(px + (sx * kCosHalf - sy * kSinHalf) * coneR,
                                    py + (sx * kSinHalf + sy * kCosHalf) * coneR);
                    const ImVec2 pR(px + (sx * kCosHalf + sy * kSinHalf) * coneR,
                                    py + (-sx * kSinHalf + sy * kCosHalf) * coneR);
                    const ImVec2 pTip(px + sx * tickR, py + sy * tickR);

                    const ImU32 coneCol = aimingAtTarget ? IM_COL32(255, 205, 55, 72) : IM_COL32(255, 95, 75, 34);
                    const ImU32 tickCol = aimingAtTarget ? IM_COL32(255, 225, 75, 240) : IM_COL32(255, 130, 105, 190);
                    dl->AddTriangleFilled(p0, pL, pR, coneCol);
                    dl->AddLine(p0, pTip, tickCol, aimingAtTarget ? 1.4f : 1.0f);
                }
            }

            const ImU32 fillCol = isAlly
                                      ? IM_COL32(70, 170, 255, 240)
                                      : (aimingAtTarget ? IM_COL32(255, 195, 55, 255) : IM_COL32(255, 75, 75, 240));
            const ImU32 outCol = IM_COL32(10, 14, 18, 220);

            if (aimingAtTarget) {
                dl->AddCircle(ImVec2(px, py), dotR + 2.5f, IM_COL32(255, 220, 65, 235), 0, 1.3f);
            }
            if (p.inVehicle) {
                DrawDiamond(dl, ImVec2(px, py), dotR + 1.5f, fillCol, outCol);
            } else {
                dl->AddCircleFilled(ImVec2(px, py), dotR, fillCol);
                dl->AddCircle(ImVec2(px, py), dotR, outCol, 0, 1.0f);
            }
        }
        dl->PopClipRect();
    }

    // Watched target center marker
    dl->AddCircleFilled(ImVec2(rcx, rcy), dotR + 1.0f, IM_COL32(255, 225, 50, 255));
    dl->AddCircle(ImVec2(rcx, rcy), dotR + 1.0f, IM_COL32(0, 0, 0, 220), 0, 1.0f);

    const char* baseTag = (cfg.radarMode == 1) ? "VIEW" : ((cfg.radarMode == 2) ? "INTEL" : "ALL");
    char tagBuf[32];
    std::snprintf(tagBuf, sizeof(tagBuf), cfg.scoreboardOpen ? "%s [Drag]" : "%s", baseTag);
    AddTextShadow(dl, ImVec2(rx0 + 6.0f, ry0 + 4.0f),
                  hoveredOrDragging ? IM_COL32(255, 230, 110, 250) : IM_COL32(155, 175, 195, 230),
                  tagBuf);
}

static void RenderIntelSpotFeed(ImDrawList* dl, OverlaySettings& cfg, const FrameSnapshot& snap, float rx0, float ry1, float radarSize) {
    if (cfg.radarMode != 2 || !snap.demoState.demoActive || cfg.intelFeed.empty()) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    // Prune expired entries (> 4.5s)
    while (!cfg.intelFeed.empty()) {
        const float age = std::chrono::duration<float>(now - cfg.intelFeed.back().time).count();
        if (age > 4.5f) {
            cfg.intelFeed.pop_back();
        } else {
            break;
        }
    }
    if (cfg.intelFeed.empty()) {
        return;
    }

    const float rowH = ImGui::GetTextLineHeight() + 4.0f;
    float y = ry1 + 6.0f;
    const float rx1 = rx0 + radarSize;

    // Compact header above the Intel Spot Feed
    static const char* kIntelHdr = "INTEL SPOT (LOS / UAV / SONAR)";
    const ImVec2 hdrSz = ImGui::CalcTextSize(kIntelHdr);
    const float hdrW = std::max(radarSize, hdrSz.x + 12.0f);
    const float hdrX0 = std::max(4.0f, rx1 - hdrW);
    const float hdrH = ImGui::GetTextLineHeight() + 4.0f;
    dl->AddRectFilled(ImVec2(hdrX0, y), ImVec2(hdrX0 + hdrW, y + hdrH), IM_COL32(18, 25, 34, 215), 3.0f);
    dl->AddRect(ImVec2(hdrX0, y), ImVec2(hdrX0 + hdrW, y + hdrH), IM_COL32(75, 105, 138, 220), 3.0f, 0, 1.0f);
    AddTextShadow(dl, ImVec2(hdrX0 + 6.0f, y + 2.0f), IM_COL32(140, 215, 255, 240), kIntelHdr);
    y += hdrH + 3.0f;

    for (const auto& ev : cfg.intelFeed) {
        const float age = std::chrono::duration<float>(now - ev.time).count();
        if (age > 4.5f) continue;
        float alpha = 1.0f;
        if (age > 3.2f) {
            alpha = std::max(0.0f, 1.0f - (age - 3.2f) / 1.3f);
        }
        const int aBg = static_cast<int>(195.0f * alpha);
        const int aTxt = static_cast<int>(250.0f * alpha);
        const int aAcc = static_cast<int>(235.0f * alpha);
        if (aTxt <= 4) continue;

        char line[180] = {};
        const char* tagStr = ev.tag.empty() ? (ev.isUavOrRadar ? "[UAV]" : "[LOS]") : ev.tag.c_str();
        std::snprintf(line, sizeof(line), "%s %s -> %s %s",
                      ev.timestamp.c_str(), ev.source.c_str(), ev.enemyName.c_str(), tagStr);
        const ImVec2 sz = ImGui::CalcTextSize(line);
        const float padX = 6.0f;
        const float pillW = sz.x + padX * 2.0f + 3.0f;
        const float x0 = std::max(4.0f, rx1 - pillW);

        const ImU32 accCol = ev.isUavOrRadar ? IM_COL32(85, 205, 255, aAcc) : IM_COL32(255, 205, 70, aAcc);
        const ImU32 txtCol = ev.isUavOrRadar ? IM_COL32(190, 235, 255, aTxt) : IM_COL32(245, 235, 195, aTxt);

        dl->AddRectFilled(ImVec2(x0, y), ImVec2(x0 + pillW, y + rowH), IM_COL32(14, 18, 24, aBg), 3.0f);
        dl->AddRectFilled(ImVec2(x0, y), ImVec2(x0 + 3.0f, y + rowH), accCol, 2.0f);
        dl->AddRect(ImVec2(x0, y), ImVec2(x0 + pillW, y + rowH), IM_COL32(60, 78, 100, aBg), 3.0f, 0, 1.0f);
        AddTextShadow(dl, ImVec2(x0 + padX + 2.0f, y + 2.0f), txtCol, line);

        y += rowH + 2.0f;
        if (y + rowH > snap.screenH - 10.0f) {
            break;
        }
    }
}

void RenderRadar(ImDrawList* bgDl, OverlaySettings& cfg, const FrameSnapshot& snap) {
    if (cfg.radarMode >= 3) {
        return;
    }

    const float scale = math3d::ClampF32(snap.screenH / 720.0f, 0.8f, 2.2f);
    const float userScale = math3d::ClampF32(cfg.radarScale, 0.70f, 1.50f);
    const float radarSize = std::round(190.0f * scale * userScale);
    const float margin = 12.0f;
    if (snap.screenW < radarSize + margin * 2.0f || snap.screenH < radarSize + margin * 2.0f) {
        return;
    }

    // Default position anchored in the top-right corner (native BF2142 minimap spot)
    float rx0 = snap.screenW - radarSize - margin;
    float ry0 = margin;

    if (cfg.radarHasCustomPos) {
        rx0 = cfg.radarPosX;
        ry0 = cfg.radarPosY;
    }
    rx0 = math3d::ClampF32(rx0, 2.0f, std::max(2.0f, snap.screenW - radarSize - 2.0f));
    ry0 = math3d::ClampF32(ry0, 2.0f, std::max(2.0f, snap.screenH - radarSize - 2.0f));

    const bool canDrag = cfg.scoreboardOpen || cfg.showMenu;
    if (!canDrag) {
        DrawRadarContents(bgDl, cfg, snap, rx0, ry0, radarSize, scale * userScale, false);
        RenderIntelSpotFeed(bgDl, cfg, snap, rx0, ry0 + radarSize, radarSize);
        return;
    }

    // When Scoreboard (Tab) or Menu (F1) is open, wrap radar in an interactive frameless drag zone
    // (NoBringToFrontOnFocus ensures dragging never occludes the Scoreboard/Menu or their [X] close buttons)
    ImGui::SetNextWindowPos(ImVec2(rx0, ry0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(radarSize, radarSize), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                   ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBackground |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("##DraggableRadarWin", nullptr, flags)) {
        ImGui::InvisibleButton("##RadarDragHandle", ImVec2(radarSize, radarSize));
        const bool hovered = ImGui::IsItemHovered();
        const bool activeDrag = ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f);
        static bool s_wasDraggingRadar = false;
        if (activeDrag) {
            const ImVec2 delta = ImGui::GetIO().MouseDelta;
            rx0 = math3d::ClampF32(rx0 + delta.x, 2.0f, std::max(2.0f, snap.screenW - radarSize - 2.0f));
            ry0 = math3d::ClampF32(ry0 + delta.y, 2.0f, std::max(2.0f, snap.screenH - radarSize - 2.0f));
            cfg.radarPosX = rx0;
            cfg.radarPosY = ry0;
            cfg.radarHasCustomPos = true;
            s_wasDraggingRadar = true;
        } else if (s_wasDraggingRadar) {
            s_wasDraggingRadar = false;
            cfg.settingsDirty = true;
        }
        DrawRadarContents(ImGui::GetWindowDrawList(), cfg, snap, rx0, ry0, radarSize, scale * userScale, hovered || activeDrag);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    RenderIntelSpotFeed(bgDl, cfg, snap, rx0, ry0 + radarSize, radarSize);
}

void RenderHUD(ImDrawList* dl, const OverlaySettings& cfg, const FrameSnapshot& snap, const aim::AimAnalyzer& analyzer) {
    if (!cfg.showHUD) {
        return;
    }

    char camTag[32] = "Off";
    if (cfg.povEnabled) {
        std::snprintf(camTag, sizeof(camTag), cfg.povActive ? "POV" : "POV-WAIT");
    } else if (snap.demoState.demoActive || snap.demoState.demoPaused) {
        std::snprintf(camTag, sizeof(camTag), "%s", (snap.demoState.cameraMode != 0) ? "Follow" : "Free");
    }

    const std::string menuKey = KeyNameFromVK(cfg.KeyFor(BindAction::MenuToggle));
    char speedTag[24] = {};
    if ((snap.demoState.demoActive || snap.demoState.demoPaused) && snap.demoState.hasPlaybackSpeed) {
        if (snap.demoState.demoPaused) {
            std::snprintf(speedTag, sizeof(speedTag), " | PAUSED");
        } else if (std::fabs(snap.demoState.playbackSpeed - 1.0f) > 0.03f) {
            std::snprintf(speedTag, sizeof(speedTag), " | %.0f%%", snap.demoState.playbackSpeed * 100.0f);
        }
    }

    const char* recTag = cfg.exportRecording ? " | REC" : "";

    char line1[256] = {};
    ImU32 line1Col = IM_COL32(240, 245, 250, 255);
    if (snap.targetPlayer) {
        const auto& tp = *snap.targetPlayer;
        const char* st = "LIVE";
        if (!tp.isAlive || !tp.hasPose) {
            st = "WAIT";
            line1Col = IM_COL32(255, 175, 110, 255);
        } else if (tp.inVehicle) {
            st = "VEH";
            line1Col = IM_COL32(255, 220, 110, 255);
        }
        char zoomStr[24] = {};
        if (tp.isAlive && tp.zoomFactor >= 0.05f && tp.zoomFactor < 0.95f) {
            const float mag = 1.0f / tp.zoomFactor;
            std::snprintf(zoomStr, sizeof(zoomStr), " | %s %.1fx", (mag >= 3.0f) ? "SCOPE" : "ADS", mag);
            if (!tp.inVehicle) {
                line1Col = (mag >= 3.0f) ? IM_COL32(255, 195, 85, 255) : IM_COL32(115, 240, 255, 255);
            }
        }
        std::snprintf(line1, sizeof(line1), "%s (%s) | %s%s%s%s | [%s] Menu",
                      tp.name.c_str(), st, camTag, zoomStr, speedTag, recTag, menuKey.c_str());
    } else if (cfg.hasSelectedTarget && !cfg.selectedTargetName.empty()) {
        line1Col = IM_COL32(255, 175, 110, 255);
        std::snprintf(line1, sizeof(line1), "%s (WAIT) | %s%s%s | [%s] Menu",
                      cfg.selectedTargetName.c_str(), camTag, speedTag, recTag, menuKey.c_str());
    } else {
        std::snprintf(line1, sizeof(line1), "No Target | %s%s%s | [%s] Menu",
                      camTag, speedTag, recTag, menuKey.c_str());
    }

    const bool hasStatusToast = !cfg.statusMsg.empty() && std::chrono::steady_clock::now() < cfg.statusUntil;
    const bool showAim = snap.targetPlayer && snap.targetPlayer->isAlive && snap.targetPlayer->hasPose &&
                         snap.closestEnemy && snap.minAngle <= 12.0f && snap.closestDist <= 120.0f;

    char line2[256] = {};
    ImU32 line2Col = IM_COL32(195, 210, 225, 255);
    const bool showLine2 = showAim || hasStatusToast;
    if (showAim) {
        if (snap.minAngle <= 1.5f) line2Col = IM_COL32(255, 85, 80, 255);
        else if (snap.minAngle <= 5.0f) line2Col = IM_COL32(255, 230, 70, 255);

        char lockBuf[48] = {};
        if (analyzer.IsLocking() && (analyzer.CurrentLockDuration() >= 0.1f || snap.minAngle <= 1.5f)) {
            std::snprintf(lockBuf, sizeof(lockBuf), " [LOCK %.1fs]", analyzer.CurrentLockDuration());
        }
        if (hasStatusToast) {
            std::snprintf(line2, sizeof(line2), "Aim -> %s %.1f deg (%.0fm)%s | %s",
                          snap.closestEnemy->name.c_str(), snap.minAngle, snap.closestDist,
                          lockBuf, cfg.statusMsg.c_str());
        } else {
            std::snprintf(line2, sizeof(line2), "Aim -> %s %.1f deg (%.0fm)%s",
                          snap.closestEnemy->name.c_str(), snap.minAngle, snap.closestDist, lockBuf);
        }
    } else if (hasStatusToast) {
        line2Col = IM_COL32(140, 225, 255, 250);
        std::snprintf(line2, sizeof(line2), "%s", cfg.statusMsg.c_str());
    }

    static const char* kWatermark = "demoanal by pauk";
    const ImVec2 szBrand = ImGui::CalcTextSize(kWatermark);
    const ImVec2 sz1 = ImGui::CalcTextSize(line1);
    const ImVec2 sz2 = showLine2 ? ImGui::CalcTextSize(line2) : ImVec2(0, 0);
    const float row1W = sz1.x + 16.0f + szBrand.x;
    const float maxW = std::max({row1W, sz2.x, 220.0f});
    const float rowH = ImGui::GetTextLineHeight() + 2.0f;
    const int numRows = showLine2 ? 2 : 1;
    const float padX = 9.0f;
    const float padY = 5.0f;
    const float x0 = 10.0f;
    const float y0 = 10.0f;
    const float hudW = maxW + padX * 2.0f;
    const float hudH = padY * 2.0f + rowH * numRows;
    const float hAlpha = math3d::ClampF32(cfg.hudOpacity, 0.25f, 1.0f);

    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + hudW, y0 + hudH),
                      IM_COL32(14, 18, 24, static_cast<int>(210.0f * hAlpha)), 4.0f);
    dl->AddRect(ImVec2(x0, y0), ImVec2(x0 + hudW, y0 + hudH),
                IM_COL32(65, 84, 108, static_cast<int>(215.0f * hAlpha)), 4.0f, 0, 1.0f);

    float yCur = y0 + padY;
    AddTextShadow(dl, ImVec2(x0 + padX, yCur), line1Col, line1);
    AddTextShadow(dl, ImVec2(x0 + hudW - padX - szBrand.x, yCur),
                  IM_COL32(115, 215, 255, static_cast<int>(225.0f * hAlpha)), kWatermark);
    if (showLine2) {
        yCur += rowH;
        AddTextShadow(dl, ImVec2(x0 + padX, yCur), line2Col, line2);
    }
}

static void RenderTargetZoomBadge(ImDrawList* dl, const FrameSnapshot& snap) {
    if (!snap.targetPlayer || !snap.targetPlayer->isAlive) {
        return;
    }
    const float zf = snap.targetPlayer->zoomFactor;
    if (zf < 0.05f || zf >= 0.95f) {
        return;
    }
    const float mag = 1.0f / zf;
    const bool isScope = (mag >= 3.0f);
    char label[32] = {};
    std::snprintf(label, sizeof(label), "%s %.1fx", isScope ? "SCOPE" : "ADS", mag);

    const ImVec2 sz = ImGui::CalcTextSize(label);
    const float padX = 8.0f;
    const float padY = 3.0f;
    const float w = sz.x + padX * 2.0f;
    const float h = sz.y + padY * 2.0f;
    const float x = snap.screenW * 0.5f - w * 0.5f;
    const float y = snap.screenH * 0.5f + 22.0f;

    const ImU32 accentCol = isScope ? IM_COL32(255, 185, 65, 245) : IM_COL32(95, 235, 255, 245);
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), IM_COL32(16, 20, 26, 205), 3.0f);
    dl->AddRect(ImVec2(x, y), ImVec2(x + w, y + h), accentCol, 3.0f, 0, 1.2f);
    AddTextShadow(dl, ImVec2(x + padX, y + padY), accentCol, label);
}

static void RenderAimTelemetry(ImDrawList* dl, const OverlaySettings& cfg, const FrameSnapshot& snap, const aim::AimAnalyzer& analyzer) {
    if (!cfg.showTelemetry || !snap.demoState.demoActive) {
        return;
    }

    const float scale = math3d::ClampF32(snap.screenH / 720.0f, 0.85f, 1.8f);
    const float padX = std::round(8.0f * scale);
    const float padY = std::round(6.0f * scale);
    const float rowH = ImGui::GetTextLineHeight() + 2.0f;
    const float plotH = std::round(56.0f * scale);
    const float cardW = std::round(300.0f * scale);
    const float cardH = padY * 2.0f + rowH * 2.0f + plotH + 8.0f;
    const float margin = std::round(10.0f * scale);
    if (snap.screenW < cardW + margin * 2.0f || snap.screenH < cardH + margin * 2.0f) {
        return;
    }

    const float x0 = margin;
    const float y0 = snap.screenH - cardH - margin;
    const float x1 = x0 + cardW;
    const float y1 = y0 + cardH;

    // Card frame
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(14, 18, 24, 218), 4.0f);
    dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(65, 84, 108, 235), 4.0f, 0, 1.0f);

    // Header: Target name + live angle & look-speed
    std::string tName = "None";
    if (snap.targetPlayer && !snap.targetPlayer->name.empty()) {
        tName = TruncateUTF8(snap.targetPlayer->name, 14);
    } else if (cfg.hasSelectedTarget && !cfg.selectedTargetName.empty()) {
        tName = TruncateUTF8(cfg.selectedTargetName, 14);
    }

    char hdrLeft[64] = {};
    std::snprintf(hdrLeft, sizeof(hdrLeft), "AIM %s", tName.c_str());

    char hdrRight[64] = {};
    const bool hasLiveAng = snap.targetPlayer && snap.targetPlayer->isAlive &&
                            snap.closestEnemy && snap.minAngle < 180.0f;
    if (hasLiveAng) {
        std::snprintf(hdrRight, sizeof(hdrRight), "%.1fdeg | %.0f/s", snap.minAngle, analyzer.LastLookSpeedDegS());
    } else {
        std::snprintf(hdrRight, sizeof(hdrRight), "-- | %.0f/s", analyzer.LastLookSpeedDegS());
    }

    const ImVec2 szRight = ImGui::CalcTextSize(hdrRight);
    AddTextShadow(dl, ImVec2(x0 + padX, y0 + padY), IM_COL32(130, 220, 255, 245), hdrLeft);
    AddTextShadow(dl, ImVec2(x1 - padX - szRight.x, y0 + padY),
                  (hasLiveAng && snap.minAngle <= 1.5f) ? IM_COL32(255, 90, 80, 250) : IM_COL32(215, 225, 235, 240),
                  hdrRight);

    // Plot area (5.0s rolling window)
    const float px0 = x0 + padX;
    const float py0 = y0 + padY + rowH + 3.0f;
    const float px1 = x1 - padX;
    const float py1 = py0 + plotH;
    const float plotW = px1 - px0;

    dl->AddRectFilled(ImVec2(px0, py0), ImVec2(px1, py1), IM_COL32(9, 12, 16, 225), 2.0f);
    dl->AddRect(ImVec2(px0, py0), ImVec2(px1, py1), IM_COL32(45, 58, 76, 210), 2.0f, 0, 1.0f);

    constexpr float kWindowSec = 5.0f;
    constexpr float kMaxAngleDeg = 30.0f;
    constexpr float kMaxSpeedDegS = 360.0f;

    auto angleToY = [&](float deg) -> float {
        const float clamped = math3d::ClampF32(deg, 0.0f, kMaxAngleDeg);
        // Bottom = 0 deg (on-target), Top = 30 deg
        return py1 - (clamped / kMaxAngleDeg) * (plotH - 2.0f) - 1.0f;
    };
    auto speedToY = [&](float degS) -> float {
        const float clamped = math3d::ClampF32(degS, 0.0f, kMaxSpeedDegS);
        return py1 - (clamped / kMaxSpeedDegS) * (plotH - 2.0f) - 1.0f;
    };

    // Horizontal reference guides: 1.5 deg lock band, 5 deg, 15 deg
    const float yLock = angleToY(1.5f);
    const float y5 = angleToY(5.0f);
    const float y15 = angleToY(15.0f);
    dl->AddRectFilled(ImVec2(px0 + 1.0f, yLock), ImVec2(px1 - 1.0f, py1 - 1.0f), IM_COL32(255, 65, 65, 26));
    dl->AddLine(ImVec2(px0 + 1.0f, yLock), ImVec2(px1 - 1.0f, yLock), IM_COL32(255, 85, 80, 95), 1.0f);
    dl->AddLine(ImVec2(px0 + 1.0f, y5), ImVec2(px1 - 1.0f, y5), IM_COL32(70, 90, 115, 70), 1.0f);
    dl->AddLine(ImVec2(px0 + 1.0f, y15), ImVec2(px1 - 1.0f, y15), IM_COL32(70, 90, 115, 55), 1.0f);

    const auto now = std::chrono::steady_clock::now();
    auto timeToX = [&](std::chrono::steady_clock::time_point tp) -> float {
        const float age = std::chrono::duration<float>(now - tp).count();
        const float u = 1.0f - math3d::ClampF32(age / kWindowSec, 0.0f, 1.0f);
        return px0 + 1.0f + u * (plotW - 2.0f);
    };

    dl->PushClipRect(ImVec2(px0 + 1.0f, py0 + 1.0f), ImVec2(px1 - 1.0f, py1 - 1.0f), true);

    const auto& samples = analyzer.TelemetrySamples();
    if (samples.size() >= 2) {
        // Trace 1: Look-speed (soft violet-blue)
        for (size_t i = 1; i < samples.size(); ++i) {
            const auto& a = samples[i - 1];
            const auto& b = samples[i];
            const float dt = std::chrono::duration<float>(b.time - a.time).count();
            if (dt <= 0.0f || dt > 0.45f) continue;
            const float ax = timeToX(a.time);
            const float bx = timeToX(b.time);
            if (bx <= px0 + 1.0f) continue;
            dl->AddLine(ImVec2(ax, speedToY(a.lookSpeedDegS)),
                        ImVec2(bx, speedToY(b.lookSpeedDegS)),
                        IM_COL32(150, 125, 255, 165), 1.1f);
        }

        // Trace 2: Angular distance to closest enemy (cyan -> yellow -> red when tight)
        for (size_t i = 1; i < samples.size(); ++i) {
            const auto& a = samples[i - 1];
            const auto& b = samples[i];
            if (!a.hasEnemy || !b.hasEnemy) continue;
            const float dt = std::chrono::duration<float>(b.time - a.time).count();
            if (dt <= 0.0f || dt > 0.45f) continue;
            const float ax = timeToX(a.time);
            const float bx = timeToX(b.time);
            if (bx <= px0 + 1.0f) continue;

            ImU32 segCol = IM_COL32(75, 220, 255, 235);
            if (b.isLocking || b.minAngle <= 1.5f) {
                segCol = IM_COL32(255, 85, 75, 245);
            } else if (b.minAngle <= 5.0f) {
                segCol = IM_COL32(255, 220, 70, 240);
            }
            dl->AddLine(ImVec2(ax, angleToY(a.minAngle)),
                        ImVec2(bx, angleToY(b.minAngle)),
                        segCol, 1.5f);
        }
    }

    // Event markers: SNAP (amber), LOCK (red), KILL (green-gold)
    for (const auto& ev : analyzer.TelemetryEvents()) {
        const float age = std::chrono::duration<float>(now - ev.time).count();
        if (age < 0.0f || age > kWindowSec) continue;
        const float ex = timeToX(ev.time);

        if (ev.type == aim::TelemetryEventType::Snap) {
            const ImU32 col = IM_COL32(255, 185, 45, 235);
            dl->AddLine(ImVec2(ex, py0 + 2.0f), ImVec2(ex, py1 - 2.0f), IM_COL32(255, 185, 45, 130), 1.0f);
            dl->AddTriangleFilled(ImVec2(ex, py0 + 8.0f), ImVec2(ex - 3.5f, py0 + 2.0f), ImVec2(ex + 3.5f, py0 + 2.0f), col);
        } else if (ev.type == aim::TelemetryEventType::Lock) {
            const ImU32 col = IM_COL32(255, 75, 75, 240);
            dl->AddLine(ImVec2(ex, py0 + 2.0f), ImVec2(ex, py1 - 2.0f), IM_COL32(255, 75, 75, 140), 1.2f);
            dl->AddRectFilled(ImVec2(ex - 3.0f, py0 + 2.0f), ImVec2(ex + 3.0f, py0 + 8.0f), col);
        } else {
            const ImU32 col = IM_COL32(95, 245, 135, 245);
            dl->AddLine(ImVec2(ex, py0 + 2.0f), ImVec2(ex, py1 - 2.0f), IM_COL32(95, 245, 135, 155), 1.3f);
            DrawDiamond(dl, ImVec2(ex, py0 + 6.0f), 3.5f, col, IM_COL32(10, 14, 18, 220));
        }
    }

    dl->PopClipRect();

    // Footer: Per-player summary counters
    char footer[128] = {};
    std::snprintf(footer, sizeof(footer), "Snaps:%d  Locks:%d  Kills:%d  ADS:%.0f%%",
                  analyzer.SnapCount(), analyzer.LockCount(), analyzer.TrackedKillCount(), analyzer.AdsSharePct());
    AddTextShadow(dl, ImVec2(x0 + padX, py1 + 4.0f), IM_COL32(195, 210, 225, 245), footer);
}

static void RenderKillFeed(ImDrawList* dl, const OverlaySettings& cfg, const FrameSnapshot& snap, const aim::AimAnalyzer& analyzer) {
    if (!cfg.showKillFeed) {
        return;
    }
    const auto& feed = analyzer.KillFeed();
    if (feed.empty()) {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    ImFont* font = ImGui::GetFont();
    const float fontSize = font ? (font->FontSize * 1.18f) : 17.5f;
    const float padX = 9.0f;
    const float padY = 4.0f;
    const int32_t watchedID = snap.targetPlayer ? snap.targetPlayer->id : (cfg.hasSelectedTarget ? cfg.selectedTargetID : -1);
    // Place below native BF2142 top-left chat / green server disconnect lines
    float y = cfg.showHUD ? 225.0f : 180.0f;
    const float x0 = 10.0f;

    for (const auto& entry : feed) {
        const float age = std::chrono::duration<float>(now - entry.time).count();
        if (age > 10.0f) {
            continue;
        }
        float alpha = 1.0f;
        if (age > 8.0f) {
            alpha = std::max(0.0f, 1.0f - (age - 8.0f) / 2.0f);
        }
        const int aBg = static_cast<int>(212.0f * alpha);
        const int aTxt = static_cast<int>(255.0f * alpha);
        const int aAcc = static_cast<int>(245.0f * alpha);
        const int aShd = static_cast<int>(220.0f * alpha);
        if (aTxt <= 4) {
            continue;
        }

        const bool isTargetEntry = entry.involvesTarget ||
                                   (watchedID >= 0 && (entry.killerID == watchedID || entry.victimID == watchedID));

        char line[192] = {};
        const char* approx = entry.inferredFromAim ? "~" : "";
        if (entry.distance > 0.5f) {
            std::snprintf(line, sizeof(line), "%s%s -> %s (%s%.0fm)",
                          isTargetEntry ? "[TARGET] " : "",
                          entry.killerName.c_str(), entry.victimName.c_str(), approx, entry.distance);
        } else {
            std::snprintf(line, sizeof(line), "%s%s -> %s",
                          isTargetEntry ? "[TARGET] " : "",
                          entry.killerName.c_str(), entry.victimName.c_str());
        }

        const ImVec2 sz = font ? font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, line) : ImGui::CalcTextSize(line);
        const float pillW = sz.x + padX * 2.0f + 4.0f;
        const float pillH = sz.y + padY * 2.0f;

        ImU32 bgCol = IM_COL32(18, 20, 26, aBg);
        ImU32 accCol = (entry.killerTeam == 1) ? IM_COL32(80, 175, 255, aAcc) : IM_COL32(255, 105, 80, aAcc);
        ImU32 borderCol = IM_COL32(65, 78, 96, aBg);
        ImU32 txtCol = IM_COL32(228, 234, 242, aTxt);

        if (isTargetEntry) {
            bgCol = IM_COL32(46, 36, 16, aBg);
            accCol = IM_COL32(255, 205, 55, aAcc);
            borderCol = IM_COL32(225, 175, 55, aBg);
            txtCol = IM_COL32(255, 235, 125, aTxt);
        }

        dl->AddRectFilled(ImVec2(x0, y), ImVec2(x0 + pillW, y + pillH), bgCol, 3.0f);
        dl->AddRectFilled(ImVec2(x0, y), ImVec2(x0 + 3.0f, y + pillH), accCol, 2.0f);
        dl->AddRect(ImVec2(x0, y), ImVec2(x0 + pillW, y + pillH), borderCol, 3.0f, 0, 1.0f);

        const ImVec2 txtPos(x0 + padX + 2.0f, y + padY);
        dl->AddText(font, fontSize, ImVec2(txtPos.x + 1.0f, txtPos.y + 1.0f), IM_COL32(0, 0, 0, aShd), line);
        dl->AddText(font, fontSize, txtPos, txtCol, line);
        y += pillH + 4.0f;
    }
}

static const char* BindActionLabel(BindAction act) {
    switch (act) {
        case BindAction::MenuToggle:      return "Settings Menu";
        case BindAction::Scoreboard:      return "Scoreboard (Camera Switch)";
        case BindAction::PrevTarget:      return "Previous Alive Player";
        case BindAction::NextTarget:      return "Next Alive Player";
        case BindAction::TelemetryToggle: return "Aim Telemetry Graph";
        case BindAction::EspCycle:        return "ESP Mode Cycle";
        case BindAction::RadarCycle:      return "Radar Mode Cycle";
        case BindAction::PovToggle:       return "First-Person POV (Eye-Cam)";
        case BindAction::PovOffsetDec:    return "POV Forward Offset (-)";
        case BindAction::PovOffsetInc:    return "POV Forward Offset (+)";
        case BindAction::LaserCycle:      return "Target Laser Cycle";
        case BindAction::LaserLenDec:     return "Laser Length (-10m)";
        case BindAction::LaserLenInc:     return "Laser Length (+10m)";
        case BindAction::ResetAimStats:   return "Reset Aim Stats (aim_log)";
        case BindAction::HudToggle:       return "Toggle Top HUD Bar";
        case BindAction::ExportToggle:    return "Match Export (Start / Stop)";
        case BindAction::UnloadDll:       return "Safely Unload DLL";
#ifndef DEMO_ONLY_BUILD
        case BindAction::DiagToggle:      return "Live Matrix Diagnostics";
        case BindAction::QuickDump:       return "Quick Dump to dump.txt";
#endif
        default:                          return "Unknown";
    }
}

static const char* BindActionIniKey(BindAction act) {
    switch (act) {
        case BindAction::MenuToggle:      return "MenuToggle";
        case BindAction::Scoreboard:      return "Scoreboard";
        case BindAction::PrevTarget:      return "PrevTarget";
        case BindAction::NextTarget:      return "NextTarget";
        case BindAction::TelemetryToggle: return "TelemetryToggle";
        case BindAction::EspCycle:        return "EspCycle";
        case BindAction::RadarCycle:      return "RadarCycle";
        case BindAction::PovToggle:       return "PovToggle";
        case BindAction::PovOffsetDec:    return "PovOffsetDec";
        case BindAction::PovOffsetInc:    return "PovOffsetInc";
        case BindAction::LaserCycle:      return "LaserCycle";
        case BindAction::LaserLenDec:     return "LaserLenDec";
        case BindAction::LaserLenInc:     return "LaserLenInc";
        case BindAction::ResetAimStats:   return "ResetAimStats";
        case BindAction::HudToggle:       return "HudToggle";
        case BindAction::ExportToggle:    return "ExportToggle";
        case BindAction::UnloadDll:       return "UnloadDll";
#ifndef DEMO_ONLY_BUILD
        case BindAction::DiagToggle:      return "DiagToggle";
        case BindAction::QuickDump:       return "QuickDump";
#endif
        default:                          return "";
    }
}

void RenderPlaybackBar(OverlaySettings& cfg, const FrameSnapshot& snap, UIActionOutputs& out) {
    const bool allowBar = snap.inActiveDemoMatch || (snap.demoState.demoPaused && snap.hasLoadedWorld);
    if (!allowBar) {
        return;
    }
    const bool hoverZone = (snap.mouseY >= snap.screenH - 64.0f) &&
                           (snap.mouseX >= snap.screenW * 0.22f) &&
                           (snap.mouseX <= snap.screenW * 0.78f);
    if (!cfg.showMenu && !cfg.scoreboardOpen && !hoverZone) {
        return;
    }
    out.bottomBarActive = true;

    ImGui::SetNextWindowPos(ImVec2(snap.screenW * 0.5f, snap.screenH - 12.0f), ImGuiCond_Always, ImVec2(0.5f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.88f);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing;
    if (ImGui::Begin("##DemoPlaybackBar", nullptr, flags)) {
        const float curSpeed = snap.demoState.playbackSpeed;
        const bool isPaused = snap.demoState.demoPaused;

        ImGui::TextColored(ImVec4(0.55f, 0.86f, 1.0f, 1.0f), "DEMO");
        ImGui::SameLine();

        struct SpeedPreset { const char* label; float val; };
        static constexpr SpeedPreset kPresets[] = {
            {"5%", 0.05f}, {"25%", 0.25f}, {"50%", 0.50f},
            {"100%", 1.00f}, {"150%", 1.50f}, {"300%", 3.00f},
            {"1000%", 10.00f}
        };
        for (const auto& sp : kPresets) {
            const bool active = !isPaused && snap.demoState.hasPlaybackSpeed &&
                                (std::fabs(curSpeed - sp.val) < 0.025f);
            if (active) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.56f, 0.78f, 0.95f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.24f, 0.66f, 0.88f, 1.0f));
            }
            if (ImGui::SmallButton(sp.label)) {
                out.requestSetSpeed = true;
                out.desiredSpeed = sp.val;
            }
            if (active) {
                ImGui::PopStyleColor(2);
            }
            ImGui::SameLine();
        }

        ImGui::TextDisabled("|");
        ImGui::SameLine();

        if (isPaused) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.48f, 0.14f, 0.95f));
        }
        if (ImGui::SmallButton(isPaused ? "Resume" : "Stop")) {
            out.requestTogglePause = true;
        }
        if (isPaused) {
            ImGui::PopStyleColor();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Restart")) {
            out.requestRestartDemo = true;
        }
    }
    ImGui::End();
}

void RenderSettingsMenu(OverlaySettings& cfg, const FrameSnapshot& snap, UIActionOutputs& out) {
    if (!cfg.showMenu) {
        cfg.rebindingAction = -1;
        return;
    }

    ImGui::SetNextWindowPos(ImVec2(snap.screenW * 0.5f, snap.screenH * 0.5f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(540.0f, 520.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.95f);

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
    bool open = cfg.showMenu;
    if (ImGui::Begin("BF2142 Demo Analyzer — Settings###SettingsMenu", &open, flags)) {
        if (ImGui::BeginTabBar("SettingsTabs")) {
            // ================= TAB 1: GENERAL =================
            if (ImGui::BeginTabItem("General")) {
                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.55f, 0.86f, 1.0f, 1.0f), "Quick Presets");
                if (ImGui::Button("Clean")) {
                    cfg.radarMode = 2; // Intel
                    cfg.espMode = 3;   // Off
                    cfg.laserMode = 2; // Off
                    cfg.showTelemetry = false;
                    cfg.showKillFeed = true;
                    cfg.showHUD = true;
                    cfg.radarOpacity = 0.78f;
                    cfg.hudOpacity = 0.78f;
                    cfg.settingsDirty = true;
                    cfg.SetStatus("Preset: Clean");
                }
                ImGui::SameLine();
                if (ImGui::Button("Intel Review")) {
                    cfg.radarMode = 2; // Intel
                    cfg.espMode = 0;   // Skeleton
                    cfg.laserMode = 2; // Off
                    cfg.showTelemetry = false;
                    cfg.showKillFeed = true;
                    cfg.showHUD = true;
                    cfg.radarOpacity = 0.85f;
                    cfg.settingsDirty = true;
                    cfg.SetStatus("Preset: Intel Review");
                }
                ImGui::SameLine();
                if (ImGui::Button("Aim Debug")) {
                    cfg.radarMode = 1; // View
                    cfg.espMode = 2;   // Both
                    cfg.laserMode = 0; // Beam
                    cfg.showTelemetry = true;
                    cfg.showKillFeed = true;
                    cfg.showHUD = true;
                    cfg.settingsDirty = true;
                    cfg.SetStatus("Preset: Aim Debug");
                }

                ImGui::Separator();
                ImGui::TextColored(ImVec4(0.55f, 0.86f, 1.0f, 1.0f), "Overlays & Analysis");

                static const char* kEspItems[] = {"Skeleton", "Box", "Both", "Off"};
                if (ImGui::Combo("ESP Mode", &cfg.espMode, kEspItems, 4)) {
                    cfg.settingsDirty = true;
                }
                static const char* kRadarItems[] = {"All", "View", "Intel (Legit)", "Off"};
                if (ImGui::Combo("Radar Mode", &cfg.radarMode, kRadarItems, 4)) {
                    cfg.settingsDirty = true;
                }
                static const char* kLaserItems[] = {"Target Beam", "Target Dot", "Off"};
                if (ImGui::Combo("Target Laser", &cfg.laserMode, kLaserItems, 3)) {
                    cfg.settingsDirty = true;
                }
                if (cfg.laserMode < 2) {
                    if (ImGui::SliderFloat("Laser Length (m)", &cfg.laserLength, 20.0f, 300.0f, "%.0f m")) {
                        cfg.settingsDirty = true;
                    }
                }

                bool povToggle = cfg.povEnabled;
                if (ImGui::Checkbox("First-Person POV (Eye-Cam)", &povToggle)) {
                    out.requestTogglePOV = true;
                }
                if (ImGui::SliderFloat("POV Forward Offset", &cfg.povForwardOffset, 0.00f, 4.00f, "+%.2f m")) {
                    cfg.settingsDirty = true;
                }

                if (ImGui::Checkbox("Aim Telemetry Graph", &cfg.showTelemetry)) cfg.settingsDirty = true;
                ImGui::SameLine(230.0f);
                if (ImGui::Checkbox("Global Kill Feed", &cfg.showKillFeed)) cfg.settingsDirty = true;
                if (ImGui::Checkbox("Top HUD Bar", &cfg.showHUD)) cfg.settingsDirty = true;

                ImGui::Separator();
                ImGui::TextColored(ImVec4(0.55f, 0.86f, 1.0f, 1.0f), "Appearance");
                if (ImGui::SliderFloat("Radar Opacity", &cfg.radarOpacity, 0.25f, 1.00f, "%.2f")) cfg.settingsDirty = true;
                if (ImGui::SliderFloat("Radar Size", &cfg.radarScale, 0.70f, 1.50f, "%.2fx")) cfg.settingsDirty = true;
                if (ImGui::SliderFloat("HUD Opacity", &cfg.hudOpacity, 0.25f, 1.00f, "%.2f")) cfg.settingsDirty = true;
                if (ImGui::SliderFloat("ESP FOV Scale", &cfg.fovScale, 0.50f, 2.00f, "%.2fx")) cfg.settingsDirty = true;

                ImGui::Spacing();
                if (ImGui::Button("Reset Aim Stats")) {
                    out.requestResetAnalyzer = true;
                }
                ImGui::SameLine();
                if (ImGui::Button("Reset Radar Position")) {
                    cfg.radarHasCustomPos = false;
                    cfg.radarPosX = 0.0f;
                    cfg.radarPosY = 0.0f;
                    cfg.settingsDirty = true;
                    cfg.SetStatus("Radar position reset");
                }

                ImGui::Separator();
                ImGui::TextColored(ImVec4(0.55f, 0.86f, 1.0f, 1.0f), "Match Telemetry Export (export_match.json)");
                {
                    const std::string expKey = KeyNameFromVK(cfg.KeyFor(BindAction::ExportToggle));
                    char btnLabel[64] = {};
                    if (cfg.exportRecording) {
                        std::snprintf(btnLabel, sizeof(btnLabel), "Stop Match Export [%s]", expKey.c_str());
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.20f, 0.18f, 0.95f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88f, 0.28f, 0.24f, 1.0f));
                    } else {
                        std::snprintf(btnLabel, sizeof(btnLabel), "Start Match Export [%s]", expKey.c_str());
                    }
                    if (ImGui::Button(btnLabel)) {
                        out.requestToggleExport = true;
                    }
                    if (cfg.exportRecording) {
                        ImGui::PopStyleColor(2);
                        ImGui::SameLine();
                        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.40f, 1.0f),
                                           "REC: %zu ticks | %.1fs | %zu events",
                                           cfg.exportTickCount, cfg.exportDurationSec, cfg.exportEventCount);
                    } else if (!cfg.lastExportStatus.empty()) {
                        ImGui::SameLine();
                        ImGui::TextColored(ImVec4(0.45f, 1.0f, 0.65f, 1.0f), "%s", cfg.lastExportStatus.c_str());
                    }
                }
                ImGui::EndTabItem();
            }

            // ================= TAB 2: CONTROLS =================
            if (ImGui::BeginTabItem("Controls")) {
                ImGui::TextDisabled("Click any hotkey button, then press a new key (Esc cancels). Saved to demoanal.ini.");
                if (ImGui::Button("Reset Default Keybinds")) {
                    cfg.ResetDefaultKeybinds();
                    cfg.rebindingAction = -1;
                    cfg.settingsDirty = true;
                    cfg.SetStatus("Keybinds reset to defaults");
                }
                ImGui::Separator();

                if (ImGui::BeginTable("KeybindsTbl", 2, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                                      ImVec2(0.0f, -4.0f))) {
                    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableSetupColumn("Hotkey", ImGuiTableColumnFlags_WidthFixed, 145.0f);
                    ImGui::TableHeadersRow();

                    for (size_t i = 0; i < kBindActionCount; ++i) {
                        const auto act = static_cast<BindAction>(i);
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextUnformatted(BindActionLabel(act));

                        ImGui::TableSetColumnIndex(1);
                        ImGui::PushID(static_cast<int>(i));
                        const bool capturing = (cfg.rebindingAction == static_cast<int>(i));
                        if (capturing) {
                            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.78f, 0.45f, 0.12f, 0.95f));
                            if (ImGui::Button("Press a key...", ImVec2(135.0f, 0.0f))) {
                                cfg.rebindingAction = -1;
                            }
                            ImGui::PopStyleColor();
                        } else {
                            const std::string kName = KeyNameFromVK(cfg.keybinds[i]);
                            if (ImGui::Button(kName.c_str(), ImVec2(135.0f, 0.0f))) {
                                cfg.rebindingAction = static_cast<int>(i);
                            }
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndTable();
                }
                ImGui::EndTabItem();
            }

#ifndef DEMO_ONLY_BUILD
            // ================= TAB 3: DIAGNOSTICS =================
            if (ImGui::BeginTabItem("Diagnostics")) {
                ImGui::Spacing();
                ImGui::Text("Level: %s | Texture: %s",
                            snap.minimapLevelName.empty() ? "<none>" : snap.minimapLevelName.c_str(),
                            snap.minimapTex ? "LOADED" : "FALLBACK");
                ImGui::Text("Bounds: X[%.0f..%.0f] Z[%.0f..%.0f] (%s)",
                            snap.minimapBounds.minX, snap.minimapBounds.maxX,
                            snap.minimapBounds.minZ, snap.minimapBounds.maxZ,
                            snap.minimapBounds.fromHeightdata ? "Heightdata.con" : "default");
                ImGui::Text("DemoActive: %s | Paused: %s | InMenu: %s | SimRate: %d%% (%.2fx)",
                            snap.demoState.demoActive ? "YES" : "NO",
                            snap.demoState.demoPaused ? "YES" : "NO",
                            snap.demoState.inMenu ? "YES" : "NO",
                            snap.demoState.simRatePct,
                            snap.demoState.playbackSpeed);
                ImGui::Text("MainMenu*: 0x%08X | BF2Menu*: 0x%08X (+0x4E=%d, st=%d)",
                            static_cast<unsigned>(snap.demoState.mainMenuPtr),
                            static_cast<unsigned>(snap.demoState.bf2MenuPtr),
                            snap.demoState.bf2MenuActive ? 1 : 0,
                            snap.demoState.bf2MenuState);
                ImGui::Text("TimeMgr*: 0x%08X | SimRateAddr(+0x08): 0x%08X",
                            static_cast<unsigned>(snap.demoState.timeMgrPtr),
                            static_cast<unsigned>(snap.demoState.simRateAddr));
                if (snap.lastSpeedWrite.attempted) {
                    ImGui::Text("Last Speed Write: [0x%08X] %d%% -> req %d%% -> readback %d%% (%s)",
                                static_cast<unsigned>(snap.lastSpeedWrite.addr),
                                snap.lastSpeedWrite.beforePct,
                                snap.lastSpeedWrite.requestedPct,
                                snap.lastSpeedWrite.afterPct,
                                snap.lastSpeedWrite.verified ? "OK" : "MISMATCH");
                }
                ImGui::Text("SpottedEvent hits: %u | Minimap ticks: %u",
                            snap.spottedEventHits, snap.hudMinimapTickCount);
                ImGui::Separator();

                if (ImGui::Checkbox("Open Live Matrix & Object Probe Window [F10]", &cfg.diagOpen)) {
                    // toggled directly
                }
                if (ImGui::Button("Dump Full Snapshot to dump.txt [F2]")) {
                    out.requestDumpDiagnostics = true;
                }
                if (!cfg.lastDumpStatus.empty()) {
                    ImGui::Spacing();
                    ImGui::TextColored(ImVec4(0.45f, 1.0f, 0.65f, 1.0f), "%s", cfg.lastDumpStatus.c_str());
                }
                ImGui::EndTabItem();
            }
#endif
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
    if (!open) {
        cfg.showMenu = false;
        cfg.rebindingAction = -1;
    }
}

void RenderScoreboardWindow(
    OverlaySettings& cfg,
    const FrameSnapshot& snap,
    int32_t& outPickedTargetID,
    bool& outUserSwitchedTarget,
    bool& outRequestCloseScoreboard) {
    if (!cfg.scoreboardOpen) {
        return;
    }

    std::vector<game::PlayerInfo> team1, team2;
    for (const auto& p : snap.players.allPlayers) {
        if (p.team == 1) team1.push_back(p);
        else team2.push_back(p);
    }

    auto cmp = [](const game::PlayerInfo& a, const game::PlayerInfo& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.kills != b.kills) return a.kills > b.kills;
        return a.id < b.id;
    };
    std::stable_sort(team1.begin(), team1.end(), cmp);
    std::stable_sort(team2.begin(), team2.end(), cmp);

    cfg.flatOrder.clear();
    cfg.flatOrder.reserve(team1.size() + team2.size());
    for (const auto& p : team1) cfg.flatOrder.push_back(p.id);
    for (const auto& p : team2) cfg.flatOrder.push_back(p.id);

    if (!cfg.flatOrder.empty() && cfg.scoreboardCursorIdx >= static_cast<int>(cfg.flatOrder.size())) {
        cfg.scoreboardCursorIdx = static_cast<int>(cfg.flatOrder.size()) - 1;
    }
    const int32_t cursorID = (!cfg.flatOrder.empty() && cfg.scoreboardCursorIdx >= 0)
                                 ? cfg.flatOrder[cfg.scoreboardCursorIdx]
                                 : -1;

    ImGui::SetNextWindowPos(ImVec2(snap.screenW * 0.5f, snap.screenH * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(snap.screenW - 60.0f, 880.0f), std::min(snap.screenH - 80.0f, 520.0f)), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.94f);

    char title[128];
    std::snprintf(title, sizeof(title),
                  "SCOREBOARD (%zu players) — Click / Double-Click or Up/Down + Enter | [Tab/Esc] Close###Scoreboard",
                  snap.players.allPlayers.size());

    bool open = cfg.scoreboardOpen;
    if (ImGui::Begin(title, &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        auto renderTeamTable = [&](const char* tblId, const char* hdr, const ImVec4& hdrCol,
                                   const std::vector<game::PlayerInfo>& list, int flatOffset, float tableHeight) {
            ImGui::TextColored(hdrCol, "%s (%zu)", hdr, list.size());
            if (ImGui::BeginTable(tblId, 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                                  ImVec2(0.0f, tableHeight))) {
                ImGui::TableSetupColumn("ID", ImGuiTableColumnFlags_WidthFixed, 34.0f);
                ImGui::TableSetupColumn("ST", ImGuiTableColumnFlags_WidthFixed, 44.0f);
                ImGui::TableSetupColumn("NICKNAME", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("K/D", ImGuiTableColumnFlags_WidthFixed, 64.0f);
                ImGui::TableSetupColumn("SCR", ImGuiTableColumnFlags_WidthFixed, 44.0f);
                ImGui::TableHeadersRow();

                for (size_t idx = 0; idx < list.size(); ++idx) {
                    const auto& p = list[idx];
                    ImGui::TableNextRow();
                    const bool isTarget = cfg.hasSelectedTarget && (p.id == cfg.selectedTargetID);
                    const bool isCursor = (p.id == cursorID);

                    if (isTarget) {
                        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, IM_COL32(80, 66, 18, 200));
                    } else if (isCursor) {
                        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, IM_COL32(30, 66, 82, 180));
                    }

                    ImGui::PushID(p.id);
                    ImGui::TableSetColumnIndex(0);
                    char selLabel[32];
                    std::snprintf(selLabel, sizeof(selLabel), "%d##row", p.id);
                    const bool activated = ImGui::Selectable(
                        selLabel,
                        isTarget || isCursor,
                        ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick);
                    const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
                    const bool dblClicked = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
                    if (activated || clicked || dblClicked) {
                        outPickedTargetID = p.id;
                        outUserSwitchedTarget = true;
                        cfg.scoreboardCursorIdx = flatOffset + static_cast<int>(idx);
                        if (dblClicked) {
                            outRequestCloseScoreboard = true;
                        }
                    }

                    ImGui::TableSetColumnIndex(1);
                    if (!p.isAlive) {
                        ImGui::TextColored(ImVec4(0.55f, 0.57f, 0.60f, 1.0f), "DEAD");
                    } else if (p.inVehicle) {
                        ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.30f, 1.0f), "VEH");
                    } else {
                        ImGui::TextColored(ImVec4(0.32f, 0.95f, 0.48f, 1.0f), "LIVE");
                    }

                    ImGui::TableSetColumnIndex(2);
                    std::string disp = isTarget ? ("> " + p.name) : p.name;
                    disp = TruncateUTF8(disp, 26);
                    if (isTarget) {
                        ImGui::TextColored(ImVec4(1.0f, 0.94f, 0.35f, 1.0f), "%s", disp.c_str());
                    } else if (!p.isAlive) {
                        ImGui::TextColored(ImVec4(0.62f, 0.64f, 0.68f, 1.0f), "%s", disp.c_str());
                    } else {
                        ImGui::TextColored(hdrCol, "%s", disp.c_str());
                    }

                    ImGui::TableSetColumnIndex(3);
                    ImGui::Text("%d/%d", p.kills, p.deaths);

                    ImGui::TableSetColumnIndex(4);
                    ImGui::Text("%d", p.score);
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
        };

        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float colGap = 10.0f;
        const float paneW = std::max(120.0f, (avail.x - colGap) * 0.5f);
        const float paneH = std::max(120.0f, avail.y - 24.0f);
        const float tblH = std::max(80.0f, paneH - ImGui::GetTextLineHeightWithSpacing() - 4.0f);

        if (ImGui::BeginChild("Team1Pane", ImVec2(paneW, paneH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            renderTeamTable("T1", "TEAM 1 (EU / PAC)", ImVec4(0.45f, 0.82f, 1.0f, 1.0f), team1, 0, tblH);
        }
        ImGui::EndChild();

        ImGui::SameLine(0.0f, colGap);

        if (ImGui::BeginChild("Team2Pane", ImVec2(paneW, paneH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            renderTeamTable("T2", "TEAM 2", ImVec4(1.0f, 0.56f, 0.42f, 1.0f), team2, static_cast<int>(team1.size()), tblH);
        }
        ImGui::EndChild();

        ImGui::TextDisabled("Tip: Single-click switches Target & camera immediately; Double-click or Enter confirms & closes.");
    }
    ImGui::End();
    if (!open) {
        outRequestCloseScoreboard = true;
    }
}

#ifndef DEMO_ONLY_BUILD
void RenderDiagnosticWindow(OverlaySettings& cfg, const FrameSnapshot& snap) {
    if (!cfg.diagOpen) {
        return;
    }

    ImGui::SetNextWindowPos(ImVec2(20.0f, 95.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(760.0f, 540.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.95f);

    if (ImGui::Begin("BF2142 Live Memory & Matrix Diagnostics [F10]###DiagWin", &cfg.diagOpen)) {
        if (ImGui::Button("Dump to dump.txt [F2]")) {
            std::string path;
            if (WriteDiagnosticDumpFile(cfg, snap, path)) {
                cfg.lastDumpStatus = "Saved snapshot to: " + path;
                cfg.SetStatus("Dumped to dump.txt");
            } else {
                cfg.lastDumpStatus = "ERROR: Failed to write dump.txt";
            }
        }
        ImGui::SameLine();
        if (!cfg.lastDumpStatus.empty()) {
            ImGui::TextColored(ImVec4(0.45f, 1.0f, 0.65f, 1.0f), "%s", cfg.lastDumpStatus.c_str());
        } else {
            ImGui::TextDisabled("Compare native Follow/FreeCam matrix (POV OFF) vs POV matrix (POV ON)");
        }
        ImGui::Separator();

        std::string dumpText = BuildDiagnosticDumpText(cfg, snap);
        ImGui::BeginChild("DiagScroll", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar);
        ImGui::TextUnformatted(dumpText.c_str());
        ImGui::EndChild();
    }
    ImGui::End();
}
#endif

} // namespace

std::string TruncateUTF8(const std::string& s, size_t maxChars) {
    if (maxChars == 0) return {};
    size_t charCount = 0;
    size_t bytePos = 0;
    size_t cutPos = 0;
    while (bytePos < s.size()) {
        if (charCount == maxChars - 1) {
            cutPos = bytePos;
        }
        const uint8_t c = static_cast<uint8_t>(s[bytePos]);
        size_t step = 1;
        if ((c & 0x80) == 0) step = 1;
        else if ((c & 0xE0) == 0xC0) step = 2;
        else if ((c & 0xF0) == 0xE0) step = 3;
        else if ((c & 0xF8) == 0xF0) step = 4;
        if (bytePos + step > s.size()) break;
        bytePos += step;
        ++charCount;
    }
    if (charCount <= maxChars) {
        return s;
    }
    if (maxChars == 1) {
        return "...";
    }
    return s.substr(0, cutPos) + "...";
}

#ifndef DEMO_ONLY_BUILD
static void AppendFloatRangeProbe(
    std::ostringstream& oss,
    uintptr_t baseAddr,
    uint32_t startOff,
    uint32_t endOff,
    float minVal,
    float maxVal) {
    if (baseAddr == 0 || endOff <= startOff) {
        return;
    }
    char buf[128];
    int col = 0;
    int found = 0;
    for (uint32_t off = startOff; off + 4 <= endOff; off += 4) {
        float v = 0.0f;
        if (!safemem::SafeRead<float>(baseAddr + off, v)) {
            continue;
        }
        if (!std::isfinite(v) || v < minVal || v > maxVal) {
            continue;
        }
        if (col == 0) {
            oss << "      ";
        }
        std::snprintf(buf, sizeof(buf), "+0x%03X=%7.4f  ", static_cast<unsigned>(off), v);
        oss << buf;
        ++col;
        ++found;
        if (col >= 5) {
            oss << "\n";
            col = 0;
        }
    }
    if (col > 0) {
        oss << "\n";
    }
    if (found == 0) {
        oss << "      (none)\n";
    }
}

static bool ContainsRadarKeywordICase(const std::string& name) {
    if (name.empty()) {
        return false;
    }
    const std::string lower = ToLowerAscii(name);
    // Exclude noisy unlock/container templates so deployed gadgets aren't crowded out of the F2 cap
    if (lower.rfind("unlock", 0) == 0 || lower.rfind("container_empty", 0) == 0) {
        return false;
    }
    static const char* kKeywords[] = {
        "uav", "drone", "recon", "radar", "scan", "sensor",
        "ids", "comm", "emp", "orbital", "sat", "beacon", "sonar"
    };
    for (const char* kw : kKeywords) {
        if (lower.find(kw) != std::string::npos) {
            return true;
        }
    }
    return false;
}

static bool IsNoisyStaticNearCamName(const std::string& name) {
    if (name.empty()) {
        return false;
    }
    const std::string lower = ToLowerAscii(name);
    return lower.rfind("wall_", 0) == 0 ||
           lower.rfind("residential_", 0) == 0 ||
           lower.rfind("scraper_", 0) == 0 ||
           lower.rfind("container_", 0) == 0;
}

static void AppendRadarAndSpotProbe(std::ostringstream& oss, const FrameSnapshot& snap, bool extendedObjScan) {
    char buf[320];
    const uintptr_t base = snap.bf2142Base;
    oss << "\n=== UAV / RADIAL RADAR / SPOTTED PROBE ===\n";
    if (base == 0) {
        oss << "  bf2142Base == 0 (unavailable)\n";
        return;
    }

    // 1. UAVManager singleton at BF2142.exe + 0x667410 (0x00A67410)
    const uintptr_t uavMgrAddr = base + 0x667410;
    uint8_t uavGuard = 0;
    safemem::SafeRead<uint8_t>(base + 0x667444, uavGuard);
    std::snprintf(buf, sizeof(buf), "  [UAVManager @ 0x%08X | initGuard=%u]\n",
                  static_cast<unsigned>(uavMgrAddr), static_cast<unsigned>(uavGuard));
    oss << buf;

    for (int teamIdx = 1; teamIdx <= 2; ++teamIdx) {
        uintptr_t entryPtr = 0;
        const uint32_t entryOff = (teamIdx == 1) ? 0x08u : 0x0Cu;
        if (!safemem::SafeRead<uintptr_t>(uavMgrAddr + entryOff, entryPtr) ||
            !safemem::IsReadableRange(entryPtr, 0x18)) {
            std::snprintf(buf, sizeof(buf), "    Team %d Entry (+0x%02X): 0x%08X (null/unreadable)\n",
                          teamIdx, static_cast<unsigned>(entryOff), static_cast<unsigned>(entryPtr));
            oss << buf;
            continue;
        }
        uintptr_t listHead = 0;
        uint32_t activeCount = 0;
        int32_t owningTeam = 0;
        safemem::SafeRead<uintptr_t>(entryPtr + 0x08, listHead);
        safemem::SafeRead<uint32_t>(entryPtr + 0x0C, activeCount);
        safemem::SafeRead<int32_t>(entryPtr + 0x10, owningTeam);
        std::snprintf(buf, sizeof(buf), "    Team %d Entry (0x%08X): activeCount=%u owningTeam=%d listHead=0x%08X\n",
                      teamIdx, static_cast<unsigned>(entryPtr), activeCount, owningTeam, static_cast<unsigned>(listHead));
        oss << buf;

        if (activeCount > 0 && activeCount <= 32 && safemem::IsReadableRange(listHead, 0x0C)) {
            uintptr_t node = 0;
            safemem::SafeRead<uintptr_t>(listHead, node);
            for (uint32_t k = 0; k < activeCount && k < 16 && node != 0 && node != listHead; ++k) {
                uintptr_t nextNode = 0;
                uintptr_t uavObj = 0;
                if (!safemem::SafeRead<uintptr_t>(node, nextNode) ||
                    !safemem::SafeRead<uintptr_t>(node + 0x08, uavObj)) {
                    break;
                }
                uintptr_t tmpl = 0;
                uint32_t vehType = 0;
                float uavRad = 0.0f;
                if (safemem::IsReadableRange(uavObj, 0x30) &&
                    safemem::SafeRead<uintptr_t>(uavObj + 0x24, tmpl) &&
                    safemem::IsReadableRange(tmpl, 0x2A8)) {
                    safemem::SafeRead<uint32_t>(tmpl + 0x29C, vehType);
                    safemem::SafeRead<float>(tmpl + 0x2A0, uavRad);
                }
                math3d::Vec3 pos{};
                const bool hasPos = ReadObjectWorldPosSafe(uavObj, pos);
                const uint32_t objTeam = ReadObjectTeamSafe(base, uavObj);
                std::snprintf(buf, sizeof(buf),
                              "      UAV[%u]: obj=0x%08X tmpl=0x%08X type=%u radius=%.1fm team=%u pos=(%.1f, %.1f, %.1f) [ok=%d]\n",
                              k, static_cast<unsigned>(uavObj), static_cast<unsigned>(tmpl),
                              vehType, uavRad, objTeam, pos.x, pos.y, pos.z, hasPos ? 1 : 0);
                oss << buf;
                node = nextNode;
            }
        }
    }

    // 2. Live ObjectManager std::map (+0xA8) scan for UAVVehicle (tmpl+0x29C==7) & AbilityComponentTemplate radialRadar (+0x21)
    uintptr_t objMgr = 0;
    safemem::SafeRead<uintptr_t>(base + 0x685220, objMgr);
    uintptr_t mapHead = 0;
    uint32_t mapSize = 0;
    if (safemem::IsReadableRange(objMgr, 0xB8)) {
        safemem::SafeRead<uintptr_t>(objMgr + 0xAC, mapHead);
        safemem::SafeRead<uint32_t>(objMgr + 0xB0, mapSize);
    }
    std::snprintf(buf, sizeof(buf), "  [ObjectManager @ 0x%08X | mapHead=0x%08X mapSize=%u]\n",
                  static_cast<unsigned>(objMgr), static_cast<unsigned>(mapHead), mapSize);
    oss << buf;

    if (safemem::IsReadableRange(mapHead, 0x18) && mapSize > 0 && mapSize < 65536) {
        uintptr_t root = 0;
        safemem::SafeRead<uintptr_t>(mapHead + 0x04, root);
        std::vector<uintptr_t> stack;
        stack.reserve(64);
        if (root != 0 && root != mapHead) {
            stack.push_back(root);
        }
        int visited = 0;
        int foundUav = 0;
        int foundRadial = 0;
        struct TmplRadarCache {
            bool isUav = false;
            UavFaction uavFaction = UavFaction::None;
            uint32_t vehType29C = 0;
            float uavRadius = 50.0f;
            bool hasAbility = false;
            bool isRadial = false;
            int32_t radarRadius = 0;
            bool nameMatched = false;
            std::string name;
        };
        struct ExtendedObjHit {
            uintptr_t obj = 0;
            uintptr_t tmpl = 0;
            std::string name;
            math3d::Vec3 pos{};
            bool hasPos = false;
            float camDist = 0.0f;
            uint32_t objFlags = 0;
            uint32_t team = 0;
            uint32_t vehType29C = 0;
            float uavRad2A0 = 0.0f;
            bool hasAbility = false;
            bool isRadial = false;
            int32_t radarRadius = 0;
        };
        std::unordered_map<uintptr_t, TmplRadarCache> tmplCache;
        tmplCache.reserve(512);
        std::unordered_map<uintptr_t, int> highAltPerTmpl;
        std::vector<ExtendedObjHit> nameHits;
        std::vector<ExtendedObjHit> highAltHits;
        std::vector<ExtendedObjHit> nearCamHits;
        const bool hasValidCamPos = extendedObjScan && math3d::IsValidVec3(snap.cam.pos);
        if (extendedObjScan) {
            nameHits.reserve(64);
            highAltHits.reserve(256);
            highAltPerTmpl.reserve(256);
            nearCamHits.reserve(64);
        }

        uint32_t euTeam = 2;
        uint32_t pacTeam = 1;
        InferFactionTeams(snap.players, euTeam, pacTeam);

        const int maxNodes = static_cast<int>(std::min<uint32_t>(mapSize + 64u, 32768u));
        while (!stack.empty() && visited < maxNodes) {
            const uintptr_t n = stack.back();
            stack.pop_back();
            if (n == 0 || n == mapHead || !safemem::IsReadableRange(n, 0x18)) {
                continue;
            }
            uint8_t isNil = 1;
            safemem::SafeRead<uint8_t>(n + 0x15, isNil);
            if (isNil != 0) {
                continue;
            }
            ++visited;

            uintptr_t left = 0, right = 0, obj = 0;
            safemem::SafeRead<uintptr_t>(n + 0x00, left);
            safemem::SafeRead<uintptr_t>(n + 0x08, right);
            safemem::SafeRead<uintptr_t>(n + 0x10, obj);
            if (right != 0 && right != mapHead) stack.push_back(right);
            if (left != 0 && left != mapHead) stack.push_back(left);

            if (!safemem::IsReadableRange(obj, 0x30)) {
                continue;
            }
            uint32_t objFlagsFull = 0;
            safemem::SafeRead<uint32_t>(obj + game::offsets::kObjectFlags, objFlagsFull);
            if ((objFlagsFull & game::offsets::kObjectFlagDead) != 0) {
                continue;
            }
            uintptr_t tmpl = 0;
            if (!safemem::SafeRead<uintptr_t>(obj + 0x24, tmpl) || tmpl < safemem::kMinUserAddr) {
                continue;
            }

            // Cache per ObjectTemplate* so static/unrelated templates are skipped in O(1)
            auto it = tmplCache.find(tmpl);
            if (it == tmplCache.end()) {
                TmplRadarCache info{};
                if (safemem::IsReadableRange(tmpl, 0x48)) {
                    info.name = ReadObjectTemplateNameSafe(tmpl);
                    info.uavFaction = ClassifyCommanderUavTemplateName(info.name);
                    if (info.uavFaction != UavFaction::None) {
                        info.isUav = true;
                    }
                    if (extendedObjScan) {
                        info.nameMatched = ContainsRadarKeywordICase(info.name);
                    }
                    uint32_t vehType = 0;
                    if (safemem::IsReadableRange(tmpl, 0x2A8) &&
                        safemem::SafeRead<uint32_t>(tmpl + 0x29C, vehType)) {
                        info.vehType29C = vehType;
                        float rawRad = 0.0f;
                        if (safemem::SafeRead<float>(tmpl + 0x2A0, rawRad) &&
                            std::isfinite(rawRad) && rawRad > 1.0f && rawRad <= 250.0f) {
                            info.uavRadius = rawRad;
                        }
                        if (vehType == 7) {
                            info.isUav = true;
                        }
                    }
                    bool radialRadar = false;
                    int32_t radarRadius = 0;
                    if (ReadObjectAbilityRadarSafe(base, tmpl, radialRadar, radarRadius)) {
                        info.hasAbility = true;
                        info.isRadial = radialRadar;
                        info.radarRadius = radarRadius;
                    }
                }
                it = tmplCache.emplace(tmpl, std::move(info)).first;
            }
            const TmplRadarCache& tInfo = it->second;

            if (tInfo.isUav) {
                ++foundUav;
                if (foundUav <= 8) {
                    math3d::Vec3 pos{};
                    const bool hasPos = ReadObjectWorldPosSafe(obj, pos);
                    uint32_t team = ReadObjectTeamSafe(base, obj);
                    const bool inferred = (team == 0 && tInfo.uavFaction != UavFaction::None);
                    if (team == 0) {
                        if (tInfo.uavFaction == UavFaction::EU) team = euTeam;
                        else if (tInfo.uavFaction == UavFaction::PAC) team = pacTeam;
                    }
                    std::snprintf(buf, sizeof(buf),
                                  "    [ObjMgr UAV] obj=0x%08X tmpl=0x%08X name=\"%s\" team=%u%s radius=%.1fm pos=(%.1f, %.1f, %.1f) [ok=%d]\n",
                                  static_cast<unsigned>(obj), static_cast<unsigned>(tmpl),
                                  tInfo.name.empty() ? "<unnamed>" : tInfo.name.c_str(),
                                  team, inferred ? "(inferred)" : "",
                                  tInfo.uavRadius, pos.x, pos.y, pos.z, hasPos ? 1 : 0);
                    oss << buf;
                }
            }

            if (tInfo.isRadial) {
                ++foundRadial;
                if (foundRadial <= 16) {
                    math3d::Vec3 pos{};
                    const bool hasPos = ReadObjectWorldPosSafe(obj, pos);
                    const uint32_t team = ReadObjectTeamSafe(base, obj);
                    std::snprintf(buf, sizeof(buf),
                                  "    [RadialRadar] obj=0x%08X tmpl=0x%08X team=%u radarRadius=%dm pos=(%.1f, %.1f, %.1f) [ok=%d]\n",
                                  static_cast<unsigned>(obj), static_cast<unsigned>(tmpl),
                                  team, tInfo.radarRadius, pos.x, pos.y, pos.z, hasPos ? 1 : 0);
                    oss << buf;
                }
            }

            if (extendedObjScan) {
                const bool wantName = tInfo.nameMatched && nameHits.size() < 60;
                math3d::Vec3 pos{};
                bool hasPos = false;
                if (wantName) {
                    hasPos = ReadObjectWorldPosSafe(obj, pos);
                    ExtendedObjHit h{};
                    h.obj = obj;
                    h.tmpl = tmpl;
                    h.name = tInfo.name;
                    h.pos = pos;
                    h.hasPos = hasPos;
                    h.objFlags = objFlagsFull;
                    h.team = ReadObjectTeamSafe(base, obj);
                    h.vehType29C = tInfo.vehType29C;
                    h.uavRad2A0 = tInfo.uavRadius;
                    h.hasAbility = tInfo.hasAbility;
                    h.isRadial = tInfo.isRadial;
                    h.radarRadius = tInfo.radarRadius;
                    nameHits.push_back(std::move(h));
                }

                // High-altitude / airborne candidate check (worldPos.y > 35.0f), capped at 2 per template
                // so repeated static roof/cliff props can never crowd out a flying UAV/drone.
                if (highAltHits.size() < 1024 && highAltPerTmpl[tmpl] < 2) {
                    if (!hasPos) {
                        hasPos = ReadObjectWorldPosSafe(obj, pos);
                    }
                    if (hasPos && pos.y > 35.0f) {
                        ++highAltPerTmpl[tmpl];
                        ExtendedObjHit h{};
                        h.obj = obj;
                        h.tmpl = tmpl;
                        h.name = tInfo.name;
                        h.pos = pos;
                        h.hasPos = true;
                        h.objFlags = objFlagsFull;
                        h.team = ReadObjectTeamSafe(base, obj);
                        h.vehType29C = tInfo.vehType29C;
                        h.uavRad2A0 = tInfo.uavRadius;
                        h.hasAbility = tInfo.hasAbility;
                        h.isRadial = tInfo.isRadial;
                        h.radarRadius = tInfo.radarRadius;
                        highAltHits.push_back(std::move(h));
                    }
                }

                // Near-camera objects (< 15m from ActiveCamera), skipping noisy static map props
                if (hasValidCamPos && nearCamHits.size() < 256 &&
                    (objFlagsFull & 0x8000u) == 0 && !IsNoisyStaticNearCamName(tInfo.name)) {
                    if (!hasPos) {
                        hasPos = ReadObjectWorldPosSafe(obj, pos);
                    }
                    if (hasPos) {
                        const float dist = math3d::Vec3Dist(pos, snap.cam.pos);
                        if (dist < 15.0f) {
                            ExtendedObjHit h{};
                            h.obj = obj;
                            h.tmpl = tmpl;
                            h.name = tInfo.name;
                            h.pos = pos;
                            h.hasPos = true;
                            h.camDist = dist;
                            h.objFlags = objFlagsFull;
                            h.team = ReadObjectTeamSafe(base, obj);
                            h.vehType29C = tInfo.vehType29C;
                            h.uavRad2A0 = tInfo.uavRadius;
                            h.hasAbility = tInfo.hasAbility;
                            h.isRadial = tInfo.isRadial;
                            h.radarRadius = tInfo.radarRadius;
                            nearCamHits.push_back(std::move(h));
                        }
                    }
                }
            }
        }
        std::snprintf(buf, sizeof(buf), "    Scanned %d/%u ObjMgr nodes (%zu unique templates) -> UAV=%d, RadialRadar=%d\n",
                      visited, mapSize, tmplCache.size(), foundUav, foundRadial);
        oss << buf;

        if (extendedObjScan) {
            oss << "  [F2 Candidate Scan — Keyword Template Matches (uav/drone/recon/radar/scan/sensor/ids/comm/emp/orbital/sat/beacon/sonar)]\n";
            if (nameHits.empty()) {
                oss << "    (none)\n";
            } else {
                for (const auto& h : nameHits) {
                    std::snprintf(buf, sizeof(buf),
                                  "    [KW] obj=0x%08X tmpl=0x%08X name=\"%s\" pos=(%.1f, %.1f, %.1f) flags=0x%04X team=%u t29C=%u r2A0=%.1f abil=%d/%d(%dm)\n",
                                  static_cast<unsigned>(h.obj), static_cast<unsigned>(h.tmpl),
                                  h.name.empty() ? "<unnamed>" : h.name.c_str(),
                                  h.pos.x, h.pos.y, h.pos.z,
                                  static_cast<unsigned>(h.objFlags & 0xFFFFu), h.team,
                                  h.vehType29C, std::isfinite(h.uavRad2A0) ? h.uavRad2A0 : -1.0f,
                                  h.hasAbility ? 1 : 0, h.isRadial ? 1 : 0, h.radarRadius);
                    oss << buf;
                }
            }

            // Sort high-altitude objects highest-first and cap at 2 per template / 40 lines total
            std::sort(highAltHits.begin(), highAltHits.end(),
                      [](const ExtendedObjHit& a, const ExtendedObjHit& b) { return a.pos.y > b.pos.y; });
            std::snprintf(buf, sizeof(buf),
                          "  [F2 Candidate Scan — High-Altitude Objects (pos.y > 35.0m, %zu raw, top 40 shown, max 2/template)]\n",
                          highAltHits.size());
            oss << buf;
            if (highAltHits.empty()) {
                oss << "    (none)\n";
            } else {
                std::unordered_map<uintptr_t, int> perTmplCount;
                int printed = 0;
                for (const auto& h : highAltHits) {
                    if (printed >= 40) break;
                    int& cnt = perTmplCount[h.tmpl];
                    if (cnt >= 2) continue;
                    ++cnt;
                    ++printed;
                    std::snprintf(buf, sizeof(buf),
                                  "    [ALT] obj=0x%08X tmpl=0x%08X name=\"%s\" pos=(%.1f, %.1f, %.1f) flags=0x%04X team=%u t29C=%u r2A0=%.1f abil=%d/%d(%dm)\n",
                                  static_cast<unsigned>(h.obj), static_cast<unsigned>(h.tmpl),
                                  h.name.empty() ? "<unnamed>" : h.name.c_str(),
                                  h.pos.x, h.pos.y, h.pos.z,
                                  static_cast<unsigned>(h.objFlags & 0xFFFFu), h.team,
                                  h.vehType29C, std::isfinite(h.uavRad2A0) ? h.uavRad2A0 : -1.0f,
                                  h.hasAbility ? 1 : 0, h.isRadial ? 1 : 0, h.radarRadius);
                    oss << buf;
                }
            }

            // Sort near-camera objects closest-first (up to 25 lines)
            std::sort(nearCamHits.begin(), nearCamHits.end(),
                      [](const ExtendedObjHit& a, const ExtendedObjHit& b) { return a.camDist < b.camDist; });
            std::snprintf(buf, sizeof(buf),
                          "  [F2 Near-Camera Objects (< 15m from ActiveCamera, %zu found, top 25 shown)]\n",
                          nearCamHits.size());
            oss << buf;
            if (nearCamHits.empty()) {
                oss << "    (none)\n";
            } else {
                const size_t limit = std::min<size_t>(nearCamHits.size(), 25u);
                for (size_t i = 0; i < limit; ++i) {
                    const auto& h = nearCamHits[i];
                    std::snprintf(buf, sizeof(buf),
                                  "    [NEAR %4.1fm] obj=0x%08X tmpl=0x%08X name=\"%s\" pos=(%.1f, %.1f, %.1f) flags=0x%04X team=%u t29C=%u r2A0=%.1f abil=%d/%d(%dm)\n",
                                  h.camDist,
                                  static_cast<unsigned>(h.obj), static_cast<unsigned>(h.tmpl),
                                  h.name.empty() ? "<unnamed>" : h.name.c_str(),
                                  h.pos.x, h.pos.y, h.pos.z,
                                  static_cast<unsigned>(h.objFlags & 0xFFFFu), h.team,
                                  h.vehType29C, std::isfinite(h.uavRad2A0) ? h.uavRad2A0 : -1.0f,
                                  h.hasAbility ? 1 : 0, h.isRadial ? 1 : 0, h.radarRadius);
                    oss << buf;
                }
            }
        }
    }

    // 3. SpottedEvent::execute (0x0050E910) hit counter & HudMinimap + 0xA94 list
    uintptr_t hudMgr = 0;
    safemem::SafeRead<uintptr_t>(base + 0x743878, hudMgr);
    std::snprintf(buf, sizeof(buf),
                  "  [SpottedEvent & HudMinimap]\n"
                  "    SpottedEvent::execute(0x50E910) hits=%u | lastTeam=%u | lastHudEvtId=0x%X\n"
                  "    g_HudManager(0xB43878)=0x%08X | HudMinimap*=0x%08X | minimapTicks=%u\n",
                  snap.spottedEventHits, snap.spottedLastTeam, snap.spottedLastHudEventId,
                  static_cast<unsigned>(hudMgr), static_cast<unsigned>(snap.hudMinimapPtr), snap.hudMinimapTickCount);
    oss << buf;

    if (snap.hudMinimapPtr != 0 && safemem::IsReadableRange(snap.hudMinimapPtr + 0xA94, 0x10)) {
        uintptr_t listHead = 0;
        uint32_t entryCount = 0;
        safemem::SafeRead<uintptr_t>(snap.hudMinimapPtr + 0xA98, listHead);
        safemem::SafeRead<uint32_t>(snap.hudMinimapPtr + 0xA9C, entryCount);
        std::snprintf(buf, sizeof(buf), "    HudMinimap+0xA94 spottedList: count=%u head=0x%08X\n",
                      entryCount, static_cast<unsigned>(listHead));
        oss << buf;
        if (entryCount > 0 && entryCount <= 128 && safemem::IsReadableRange(listHead, 0x0C)) {
            uintptr_t node = 0;
            safemem::SafeRead<uintptr_t>(listHead, node);
            for (uint32_t k = 0; k < entryCount && k < 8 && node != 0 && node != listHead; ++k) {
                uintptr_t nextNode = 0;
                if (!safemem::SafeRead<uintptr_t>(node, nextNode) || !safemem::IsReadableRange(node + 0x08, 0x34)) {
                    break;
                }
                const uintptr_t item = node + 0x08;
                uint32_t targetId = 0, cat = 0;
                float remSec = 0.0f, wx = 0.0f, wz = 0.0f;
                safemem::SafeRead<uint32_t>(item + 0x04, targetId);
                safemem::SafeRead<uint32_t>(item + 0x10, cat);
                safemem::SafeRead<float>(item + 0x14, remSec);
                safemem::SafeRead<float>(item + 0x2C, wx);
                safemem::SafeRead<float>(item + 0x30, wz);
                std::snprintf(buf, sizeof(buf),
                              "      Spot[%u]: objId=%u cat=%u rem=%.2fs xz=(%.1f, %.1f)\n",
                              k, targetId, cat, remSec, wx, wz);
                oss << buf;
                node = nextNode;
            }
        }
    }
}

std::string BuildDiagnosticDumpText(const OverlaySettings& cfg, const FrameSnapshot& snap, bool extendedObjScan) {
    std::ostringstream oss;
    char buf[1024];

    std::snprintf(buf, sizeof(buf),
                  "=== CAMERA & DEMO CONTROLLER ===\n"
                  "  Game*:          0x%08X | DemoRecorder*: 0x%08X | DemoActive: %s | Paused: %s | InMenu: %s\n"
                  "  MainMenu*:      0x%08X | BF2Menu*: 0x%08X (+0x4E=%d, state=%d)\n"
                  "  TimeManager*:   0x%08X | SimRate(+0x08) @ 0x%08X: %d%% (%.2fx)\n"
                  "  ReplayCamera*:  0x%08X | CameraMode(+0x10): %d (%s) | FollowedID(+0x08): %d\n"
                  "  FreeCamera*:    0x%08X | FreeCam->vt[0x78]() Mat4*: 0x%08X (offset +0x%X)\n"
                  "  Renderer*:      0x%08X | ActiveCamera*: 0x%08X | vFOV: %.2f deg\n"
                  "  POV Enabled:    %s | POV Active: %s | POV Forward Offset: +%.2fm\n",
                  static_cast<unsigned>(snap.demoState.gamePtr),
                  static_cast<unsigned>(snap.demoState.demoRecorderPtr),
                  snap.demoState.demoActive ? "YES" : "NO",
                  snap.demoState.demoPaused ? "YES" : "NO",
                  snap.demoState.inMenu ? "YES" : "NO",
                  static_cast<unsigned>(snap.demoState.mainMenuPtr),
                  static_cast<unsigned>(snap.demoState.bf2MenuPtr),
                  snap.demoState.bf2MenuActive ? 1 : 0,
                  snap.demoState.bf2MenuState,
                  static_cast<unsigned>(snap.demoState.timeMgrPtr),
                  static_cast<unsigned>(snap.demoState.simRateAddr),
                  snap.demoState.simRatePct,
                  snap.demoState.playbackSpeed,
                  static_cast<unsigned>(snap.demoState.replayCamPtr),
                  snap.demoState.cameraMode,
                  snap.demoState.cameraMode == 0 ? "FreeCam" : "FollowPlayer",
                  snap.demoState.followedPlayerID,
                  static_cast<unsigned>(snap.demoState.freeCamPtr),
                  static_cast<unsigned>(snap.demoState.freeCamMatAddr),
                  snap.demoState.freeCamMatAddr >= snap.demoState.freeCamPtr
                      ? static_cast<unsigned>(snap.demoState.freeCamMatAddr - snap.demoState.freeCamPtr)
                      : 0u,
                  static_cast<unsigned>(snap.renderer),
                  static_cast<unsigned>(snap.activeCam),
                  snap.cam.GetVerticalFovDeg(),
                  cfg.povEnabled ? "YES" : "NO",
                  cfg.povActive ? "YES" : "NO",
                  cfg.povForwardOffset);
    oss << buf;
    if (snap.lastSpeedWrite.attempted) {
        std::snprintf(buf, sizeof(buf),
                      "  Last Speed Set: addr=0x%08X before=%d%% req=%d%% after=%d%% (%s)\n",
                      static_cast<unsigned>(snap.lastSpeedWrite.addr),
                      snap.lastSpeedWrite.beforePct,
                      snap.lastSpeedWrite.requestedPct,
                      snap.lastSpeedWrite.afterPct,
                      snap.lastSpeedWrite.verified ? "OK" : "MISMATCH");
        oss << buf;
    }
    std::snprintf(buf, sizeof(buf),
                  "  Minimap Level:  \"%s\" | Tex: %s | Bounds: X[%.0f..%.0f] Z[%.0f..%.0f] (%s)\n",
                  snap.minimapLevelName.empty() ? "<none>" : snap.minimapLevelName.c_str(),
                  snap.minimapTex ? "LOADED" : "FALLBACK",
                  snap.minimapBounds.minX, snap.minimapBounds.maxX,
                  snap.minimapBounds.minZ, snap.minimapBounds.maxZ,
                  snap.minimapBounds.fromHeightdata ? "Heightdata.con" : "default");
    oss << buf;

    AppendRadarAndSpotProbe(oss, snap, extendedObjScan);

    if (snap.demoState.freeCamPtr != 0) {
        oss << "\n  [MultiPlayerFreeCamera Raw Floats +0x80..+0x100]\n";
        AppendRawFloatDump(oss, snap.demoState.freeCamPtr, 0x80, 0x100, snap.demoState.freeCamMatAddr);
    }

    if (snap.demoState.replayCamPtr != 0) {
        oss << "\n  [ReplayCamera Stored FreeCam Matrix +0x18..+0x58]\n";
        AppendRawFloatDump(oss, snap.demoState.replayCamPtr, 0x18, 0x58, snap.demoState.replayCamPtr + 0x18);
    }

    if (snap.activeCam != 0) {
        const float p00 = snap.cam.projMatrix.m[0][0];
        const float p11 = snap.cam.projMatrix.m[1][1];
        const float vFov = snap.cam.GetVerticalFovDeg();
        const float hFov = (std::fabs(p00) > 1e-4f)
                               ? (2.0f * std::atan(1.0f / std::fabs(p00)) * 57.2957795f)
                               : 0.0f;
        std::snprintf(buf, sizeof(buf),
                      "\n  [Zoom / FOV Probe — ActiveCamera (0x%08X)]\n"
                      "    ProjMatrix: P00=%.5f | P11=%.5f | hFOV=%.2f deg | vFOV=%.2f deg\n",
                      static_cast<unsigned>(snap.activeCam), p00, p11, hFov, vFov);
        oss << buf;
        oss << "    ActiveCamera non-matrix floats (+0x00..+0x40 in 0.05..3.00):\n";
        AppendFloatRangeProbe(oss, snap.activeCam, 0x00, 0x40, 0.05f, 3.0f);
        oss << "    ActiveCamera non-matrix floats (+0xC0..+0x140 in 0.05..3.00):\n";
        AppendFloatRangeProbe(oss, snap.activeCam, 0xC0, 0x140, 0.05f, 3.0f);

        oss << "\n  [ActiveCamera WorldMatrix +0x40..+0x80 & ViewMatrix +0x80..+0xC0]\n";
        AppendRawFloatDump(oss, snap.activeCam, 0x40, 0xC0, snap.activeCam + 0x40);
    }

    oss << "\n=== PLAYERS (Target + up to 3 Alive Players) ===\n";
    std::vector<const game::PlayerInfo*> sample;
    if (snap.targetPlayer) {
        sample.push_back(snap.targetPlayer);
    }
    for (const auto& p : snap.players.alivePlayers) {
        if (sample.size() >= 4) break;
        if (snap.targetPlayer && p.id == snap.targetPlayer->id) continue;
        sample.push_back(&p);
    }

    for (size_t idx = 0; idx < sample.size(); ++idx) {
        const auto& p = *sample[idx];
        const bool isTgt = (snap.targetPlayer && p.id == snap.targetPlayer->id);
        const unsigned matOff = (p.activeMatAddr >= p.soldierPtr && p.soldierPtr != 0)
                                    ? static_cast<unsigned>(p.activeMatAddr - p.soldierPtr)
                                    : 0u;
        std::snprintf(buf, sizeof(buf),
                      "\n  #%zu %s[%d] %s (Team %u, Alive=%d, InVeh=%d)\n"
                      "    CPlayer*:   0x%08X | CSoldier*: 0x%08X | RootPCO*: 0x%08X\n"
                      "    ActiveMat*: 0x%08X (CSoldier+0x%X)\n"
                      "    WorldPos:   (%.2f, %.2f, %.2f) [hasWorld=%d]\n"
                      "    EyePos:     (%.2f, %.2f, %.2f) | RawEye: (%.2f, %.2f, %.2f) [hasPose=%d]\n"
                      "    LookDir:    (%.3f, %.3f, %.3f)\n",
                      idx + 1,
                      isTgt ? "[TARGET] " : "",
                      p.id, p.name.c_str(), p.team,
                      p.isAlive ? 1 : 0, p.inVehicle ? 1 : 0,
                      static_cast<unsigned>(p.addr),
                      static_cast<unsigned>(p.soldierPtr),
                      static_cast<unsigned>(p.controlledPtr),
                      static_cast<unsigned>(p.activeMatAddr), matOff,
                      p.worldPos.x, p.worldPos.y, p.worldPos.z, p.hasWorldPos ? 1 : 0,
                      p.eyePos.x, p.eyePos.y, p.eyePos.z,
                      p.rawEyePos.x, p.rawEyePos.y, p.rawEyePos.z, p.hasPose ? 1 : 0,
                      p.lookDir.x, p.lookDir.y, p.lookDir.z);
        oss << buf;

        if (isTgt && p.addr != 0) {
            oss << "    [Zoom / ADS Probe — Target CPlayer (+0x00..+0x1C0 floats in 0.05..1.50)]\n";
            AppendFloatRangeProbe(oss, p.addr, 0x00, 0x1C0, 0.05f, 1.50f);
            uint32_t viewMatObj = 0;
            if (safemem::SafeRead<uint32_t>(p.addr + game::offsets::kPlayerViewMatrix, viewMatObj) &&
                safemem::IsReadableRange(viewMatObj, 0x140)) {
                std::snprintf(buf, sizeof(buf),
                              "    [Zoom / ADS Probe — Target CPlayer+0x84 ViewMatObj (0x%08X) floats in 0.05..1.50]\n",
                              static_cast<unsigned>(viewMatObj));
                oss << buf;
                AppendFloatRangeProbe(oss, viewMatObj, 0x00, 0xC0, 0.05f, 1.50f);
                AppendFloatRangeProbe(oss, viewMatObj, 0x100, 0x140, 0.05f, 1.50f);
            }
        }
        if (p.soldierPtr != 0) {
            oss << "    [CSoldier Raw Floats +0x80..+0x110]\n";
            AppendRawFloatDump(oss, p.soldierPtr, 0x80, 0x110, p.activeMatAddr);
            if (idx < 2) {
                AppendSoldierSkeletonProbe(oss, p.soldierPtr);
            }
        }
        if (p.inVehicle && p.controlledPtr != 0 && p.controlledPtr != p.soldierPtr) {
            oss << "    [Vehicle RootPCO Raw Floats +0x80..+0x110]\n";
            AppendRawFloatDump(oss, p.controlledPtr, 0x80, 0x110, p.activeMatAddr);
        }
        if (isTgt && !snap.targetBoneDiag.empty()) {
            oss << "    [Resolved Bone Hierarchy (SkeletonComp+0x08 & BoneNameTable 0x00B639D8)]\n";
            for (const auto& b : snap.targetBoneDiag) {
                std::snprintf(buf, sizeof(buf),
                              "      [%2d] parent=%2d effParent=%2d %-6s %-22s local=(%6.2f,%6.2f,%6.2f)\n",
                              b.index, static_cast<int>(b.parentIdx), static_cast<int>(b.effectiveParent),
                              b.isCore ? "[CORE]" : "[skip]",
                              b.name.empty() ? "<unnamed>" : b.name.c_str(),
                              b.localPos.x, b.localPos.y, b.localPos.z);
                oss << buf;
            }
        }
    }

    return oss.str();
}

bool WriteDiagnosticDumpFile(const OverlaySettings& cfg, const FrameSnapshot& snap, std::string& outPath) {
    outPath = safemem::GetPathNextToDll("dump.txt");
    FILE* f = std::fopen(outPath.c_str(), "a");
    if (!f) {
        return false;
    }
    std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
    localtime_s(&tmBuf, &now);
    char ts[32] = {};
    std::strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tmBuf);

    std::string body = BuildDiagnosticDumpText(cfg, snap, true);
    std::fprintf(f, "\n====================================================================\n");
    std::fprintf(f, "[%s] BF2142 INTERNAL DIAGNOSTIC SNAPSHOT\n", ts);
    std::fprintf(f, "====================================================================\n%s\n", body.c_str());
    std::fflush(f);
    std::fclose(f);
    return true;
}
#endif

static void RenderMenuHUDBar(ImDrawList* dl, const OverlaySettings& cfg, bool isPausedInDemo) {
    if (!cfg.showHUD) {
        return;
    }
    const std::string menuKey = KeyNameFromVK(cfg.KeyFor(BindAction::MenuToggle));
    char left[96] = {};
#ifdef DEMO_ONLY_BUILD
    const char* stateLabel = isPausedInDemo ? "Paused" : "Replay inactive";
#else
    const char* stateLabel = isPausedInDemo ? "Paused" : "Menu";
#endif
    std::snprintf(left, sizeof(left), "%s | [%s] Menu", stateLabel, menuKey.c_str());

    static const char* kBrand = "demoanal by pauk";
    const ImVec2 szLeft = ImGui::CalcTextSize(left);
    const ImVec2 szBrand = ImGui::CalcTextSize(kBrand);
    const float padX = 9.0f;
    const float padY = 5.0f;
    const float rowH = ImGui::GetTextLineHeight() + 2.0f;
    const float x0 = 10.0f;
    const float y0 = 10.0f;
    const float hudW = std::max(szLeft.x + 16.0f + szBrand.x, 220.0f) + padX * 2.0f;
    const float hudH = padY * 2.0f + rowH;
    const float hAlpha = math3d::ClampF32(cfg.hudOpacity, 0.25f, 1.0f);

    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + hudW, y0 + hudH),
                      IM_COL32(14, 18, 24, static_cast<int>(210.0f * hAlpha)), 4.0f);
    dl->AddRect(ImVec2(x0, y0), ImVec2(x0 + hudW, y0 + hudH),
                IM_COL32(65, 84, 108, static_cast<int>(215.0f * hAlpha)), 4.0f, 0, 1.0f);

    const ImU32 stateCol = isPausedInDemo ? IM_COL32(255, 200, 90, 255) : IM_COL32(210, 218, 228, 255);
    AddTextShadow(dl, ImVec2(x0 + padX, y0 + padY), stateCol, left);
    AddTextShadow(dl, ImVec2(x0 + hudW - padX - szBrand.x, y0 + padY),
                  IM_COL32(115, 215, 255, static_cast<int>(225.0f * hAlpha)), kBrand);
}

void OverlaySettings::ResetDefaultKeybinds() {
    keybinds[static_cast<size_t>(BindAction::MenuToggle)]      = VK_F1;
    keybinds[static_cast<size_t>(BindAction::Scoreboard)]      = VK_TAB;
    keybinds[static_cast<size_t>(BindAction::PrevTarget)]      = VK_PRIOR;
    keybinds[static_cast<size_t>(BindAction::NextTarget)]      = VK_NEXT;
    keybinds[static_cast<size_t>(BindAction::TelemetryToggle)] = VK_F3;
    keybinds[static_cast<size_t>(BindAction::EspCycle)]        = VK_F4;
    keybinds[static_cast<size_t>(BindAction::RadarCycle)]      = VK_F5;
    keybinds[static_cast<size_t>(BindAction::PovToggle)]       = VK_F6;
    keybinds[static_cast<size_t>(BindAction::PovOffsetDec)]    = VK_OEM_4; // [
    keybinds[static_cast<size_t>(BindAction::PovOffsetInc)]    = VK_OEM_6; // ]
    keybinds[static_cast<size_t>(BindAction::LaserCycle)]      = VK_F7;
    keybinds[static_cast<size_t>(BindAction::LaserLenDec)]     = VK_F8;
    keybinds[static_cast<size_t>(BindAction::LaserLenInc)]     = VK_F9;
    keybinds[static_cast<size_t>(BindAction::ResetAimStats)]   = VK_F11;
    keybinds[static_cast<size_t>(BindAction::HudToggle)]       = VK_INSERT;
    keybinds[static_cast<size_t>(BindAction::ExportToggle)]    = VK_F12;
    keybinds[static_cast<size_t>(BindAction::UnloadDll)]       = VK_END;
#ifndef DEMO_ONLY_BUILD
    keybinds[static_cast<size_t>(BindAction::DiagToggle)]      = VK_F10;
    keybinds[static_cast<size_t>(BindAction::QuickDump)]       = VK_F2;
#endif
}

std::string KeyNameFromVK(uint32_t vk) {
    if (vk == 0) return "None";
    if (vk >= VK_F1 && vk <= VK_F12) {
        return "F" + std::to_string(vk - VK_F1 + 1);
    }
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) {
        return std::string(1, static_cast<char>(vk));
    }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
        return "Num" + std::to_string(vk - VK_NUMPAD0);
    }
    switch (vk) {
        case VK_TAB:      return "Tab";
        case VK_RETURN:   return "Enter";
        case VK_ESCAPE:   return "Esc";
        case VK_SPACE:    return "Space";
        case VK_PRIOR:    return "PgUp";
        case VK_NEXT:     return "PgDn";
        case VK_END:      return "End";
        case VK_HOME:     return "Home";
        case VK_INSERT:   return "Ins";
        case VK_DELETE:   return "Del";
        case VK_BACK:     return "Bksp";
        case VK_LEFT:     return "Left";
        case VK_RIGHT:    return "Right";
        case VK_UP:       return "Up";
        case VK_DOWN:     return "Down";
        case VK_OEM_4:    return "[";
        case VK_OEM_6:    return "]";
        case VK_OEM_3:    return "~";
        case VK_OEM_MINUS:return "-";
        case VK_OEM_PLUS: return "=";
        case VK_OEM_1:    return ";";
        case VK_OEM_7:    return "'";
        case VK_OEM_COMMA:return ",";
        case VK_OEM_PERIOD:return ".";
        case VK_OEM_2:    return "/";
        case VK_OEM_5:    return "\\";
        case VK_SHIFT:    return "Shift";
        case VK_CONTROL:  return "Ctrl";
        case VK_MENU:     return "Alt";
        default: {
            char b[16];
            std::snprintf(b, sizeof(b), "VK_0x%02X", static_cast<unsigned>(vk));
            return std::string(b);
        }
    }
}

bool SaveSettingsToIni(const OverlaySettings& cfg) {
    const std::string path = safemem::GetPathNextToDll("demoanal.ini");
    std::ofstream f(path, std::ios::trunc);
    if (!f.is_open()) {
        return false;
    }
    f << "[General]\n";
    f << "ShowHUD=" << (cfg.showHUD ? 1 : 0) << "\n";
    f << "ShowKillFeed=" << (cfg.showKillFeed ? 1 : 0) << "\n";
    f << "ShowTelemetry=" << (cfg.showTelemetry ? 1 : 0) << "\n";
    f << "EspMode=" << cfg.espMode << "\n";
    f << "RadarMode=" << cfg.radarMode << "\n";
    f << "LaserMode=" << cfg.laserMode << "\n";
    f << "LaserLength=" << cfg.laserLength << "\n";
    f << "PovForwardOffset=" << cfg.povForwardOffset << "\n";
    f << "FovScale=" << cfg.fovScale << "\n";
    f << "HudOpacity=" << cfg.hudOpacity << "\n";

    f << "\n[Radar]\n";
    f << "RadarOpacity=" << cfg.radarOpacity << "\n";
    f << "RadarScale=" << cfg.radarScale << "\n";
    f << "HasCustomPos=" << (cfg.radarHasCustomPos ? 1 : 0) << "\n";
    f << "PosX=" << cfg.radarPosX << "\n";
    f << "PosY=" << cfg.radarPosY << "\n";

    f << "\n[Keybinds]\n";
    for (size_t i = 0; i < kBindActionCount; ++i) {
        const char* k = BindActionIniKey(static_cast<BindAction>(i));
        if (k && k[0]) {
            f << k << "=" << cfg.keybinds[i] << "\n";
        }
    }
    f.flush();
    return static_cast<bool>(f);
}

bool LoadSettingsFromIni(OverlaySettings& cfg) {
    const std::string path = safemem::GetPathNextToDll("demoanal.ini");
    std::ifstream f(path);
    if (!f.is_open()) {
        return false;
    }
    std::string section;
    std::string line;
    auto trim = [](std::string s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.erase(s.begin());
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
        return s;
    };

    while (std::getline(f, line)) {
        line = trim(line);
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line.front() == '[' && line.back() == ']') {
            section = line.substr(1, line.size() - 2);
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(line.substr(0, eq));
        const std::string val = trim(line.substr(eq + 1));
        if (key.empty() || val.empty()) continue;

        auto parseInt = [&](int& dst, int lo, int hi) {
            int v = 0;
            if (std::sscanf(val.c_str(), "%d", &v) == 1) dst = std::clamp(v, lo, hi);
        };
        auto parseBool = [&](bool& dst) {
            int v = 0;
            if (std::sscanf(val.c_str(), "%d", &v) == 1) dst = (v != 0);
        };
        auto parseFloat = [&](float& dst, float lo, float hi) {
            float v = 0.0f;
            if (std::sscanf(val.c_str(), "%f", &v) == 1 && std::isfinite(v)) dst = math3d::ClampF32(v, lo, hi);
        };

        if (section == "General") {
            if (key == "ShowHUD") parseBool(cfg.showHUD);
            else if (key == "ShowKillFeed") parseBool(cfg.showKillFeed);
            else if (key == "ShowTelemetry") parseBool(cfg.showTelemetry);
            else if (key == "EspMode") parseInt(cfg.espMode, 0, 3);
            else if (key == "RadarMode") parseInt(cfg.radarMode, 0, 3);
            else if (key == "LaserMode") parseInt(cfg.laserMode, 0, 2);
            else if (key == "LaserLength") parseFloat(cfg.laserLength, 20.0f, 300.0f);
            else if (key == "PovForwardOffset") parseFloat(cfg.povForwardOffset, 0.0f, 4.0f);
            else if (key == "FovScale") parseFloat(cfg.fovScale, 0.4f, 2.5f);
            else if (key == "HudOpacity") parseFloat(cfg.hudOpacity, 0.25f, 1.0f);
        } else if (section == "Radar") {
            if (key == "RadarOpacity") parseFloat(cfg.radarOpacity, 0.25f, 1.0f);
            else if (key == "RadarScale") parseFloat(cfg.radarScale, 0.70f, 1.50f);
            else if (key == "HasCustomPos") parseBool(cfg.radarHasCustomPos);
            else if (key == "PosX") parseFloat(cfg.radarPosX, 0.0f, 8192.0f);
            else if (key == "PosY") parseFloat(cfg.radarPosY, 0.0f, 8192.0f);
        } else if (section == "Keybinds") {
            unsigned vk = 0;
            if (std::sscanf(val.c_str(), "%u", &vk) == 1 && vk > 0 && vk < 256) {
                for (size_t i = 0; i < kBindActionCount; ++i) {
                    if (key == BindActionIniKey(static_cast<BindAction>(i))) {
                        cfg.keybinds[i] = static_cast<uint32_t>(vk);
                        break;
                    }
                }
            }
        }
    }
    return true;
}

void QueryActiveUAVs(
    uintptr_t bf2142Base,
    const game::PlayerListResult& players,
    std::vector<ActiveUavZone>& out) {
    ReadActiveUAVs(bf2142Base, players, out);
}

void RenderAll(
    OverlaySettings& cfg,
    const FrameSnapshot& snap,
    const aim::AimAnalyzer& analyzer,
    UIActionOutputs& outActions) {
    outActions = UIActionOutputs{};

    ImDrawList* bg = ImGui::GetBackgroundDrawList();

    // Outside an active demo match (e.g. BF2142 main menu, loading screen, or non-demo in DEMO_ONLY_BUILD):
    // suppress all in-game overlays (ESP, radar, Intel Spot, kill feed, lasers, POV, telemetry) and show
    // only the sleek top-left HUD bar + Settings Menu (F1) (plus playback bar if paused inside a loaded demo).
    if (!snap.inActiveDemoMatch) {
        const bool pausedInDemo = snap.demoState.demoPaused && snap.hasLoadedWorld && !snap.demoState.inMenu;
        RenderMenuHUDBar(bg, cfg, pausedInDemo);
        if (pausedInDemo) {
            RenderPlaybackBar(cfg, snap, outActions);
        }
        RenderSettingsMenu(cfg, snap, outActions);
#ifndef DEMO_ONLY_BUILD
        RenderDiagnosticWindow(cfg, snap);
#endif
        return;
    }

    RenderESP(bg, cfg, snap);

    const bool povScopedReticle = cfg.povActive && snap.targetPlayer &&
                                  snap.targetPlayer->isAlive && snap.targetPlayer->zoomFactor < 0.75f;

    if (cfg.povActive) {
        // Hide distracting target laser/markers in active POV and draw scope reticle or clean crosshair
        if (povScopedReticle) {
            RenderPOVScopeReticle(bg, snap.screenW, snap.screenH, snap.targetPlayer->zoomFactor);
        } else {
            RenderPOVCrosshair(bg, snap.screenW, snap.screenH);
        }
    } else {
        RenderLasers(bg, cfg, snap);
    }

    RenderHUD(bg, cfg, snap, analyzer);
    if (!povScopedReticle) {
        RenderTargetZoomBadge(bg, snap);
    }
    RenderKillFeed(bg, cfg, snap, analyzer);
    RenderAimTelemetry(bg, cfg, snap, analyzer);

    // Render Radar before Scoreboard/Settings so ##DraggableRadarWin never overlaps or steals clicks
    // from top-right [X] close buttons.
    RenderRadar(bg, cfg, snap);
    RenderPlaybackBar(cfg, snap, outActions);
    RenderSettingsMenu(cfg, snap, outActions);
    RenderScoreboardWindow(cfg, snap,
                           outActions.pickedTargetID,
                           outActions.userSwitchedTarget,
                           outActions.requestCloseScoreboard);
#ifndef DEMO_ONLY_BUILD
    RenderDiagnosticWindow(cfg, snap);
#endif
}

} // namespace ui

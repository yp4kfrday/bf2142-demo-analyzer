#include "overlay_ui.h"
#include "safe_mem.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <sstream>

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

        ImU32 mainCol = isAlly ? IM_COL32(65, 185, 255, 245) : IM_COL32(255, 70, 70, 250);
        if (isClosestAimEnemy) {
            mainCol = IM_COL32(255, 205, 45, 255);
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

void DrawRadarContents(
    ImDrawList* dl,
    const OverlaySettings& cfg,
    const FrameSnapshot& snap,
    float rx0, float ry0, float radarSize, float scale,
    bool hoveredOrDragging) {
    const float rx1 = rx0 + radarSize;
    const float ry1 = ry0 + radarSize;
    const float rcx = rx0 + radarSize * 0.5f;
    const float rcy = ry0 + radarSize * 0.5f;

    // Background & grid
    dl->AddRectFilled(ImVec2(rx0, ry0), ImVec2(rx1, ry1), IM_COL32(14, 18, 24, 215), 3.0f);
    dl->AddLine(ImVec2(rx0 + 1.0f, rcy), ImVec2(rx1 - 1.0f, rcy), IM_COL32(42, 54, 70, 200), 1.0f);
    dl->AddLine(ImVec2(rcx, ry0 + 1.0f), ImVec2(rcx, ry1 - 1.0f), IM_COL32(42, 54, 70, 200), 1.0f);

    // 90 deg FOV guide lines
    const float coneLen = radarSize * 0.42f * 0.70710678f;
    dl->AddLine(ImVec2(rcx, rcy), ImVec2(rcx - coneLen, rcy - coneLen), IM_COL32(130, 115, 45, 190), 1.0f);
    dl->AddLine(ImVec2(rcx, rcy), ImVec2(rcx + coneLen, rcy - coneLen), IM_COL32(130, 115, 45, 190), 1.0f);

    const ImU32 borderCol = hoveredOrDragging ? IM_COL32(255, 220, 80, 250) : IM_COL32(68, 86, 110, 235);
    dl->AddRect(ImVec2(rx0, ry0), ImVec2(rx1, ry1), borderCol, 3.0f, 0, 1.0f);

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
    if (hasCenter) {
        constexpr float kRadarRange = 160.0f;
        constexpr float kViewRange = 100.0f;
        const float cosHalfCone = std::cos(55.0f * kPi / 180.0f);
        const float pad = dotR + 3.0f;
        const float usableHalf = radarSize * 0.5f - pad;

        const bool drawEnemyCones = snap.demoState.demoActive;
        const bool hasTargetForAimCheck = drawEnemyCones && snap.targetPlayer && snap.targetPlayer->isAlive &&
                                          (snap.targetPlayer->hasPose || snap.targetPlayer->hasWorldPos);
        const math3d::Vec3 targetAimPt = hasTargetForAimCheck
                                             ? (snap.targetPlayer->hasPose ? snap.targetPlayer->eyePos : snap.targetPlayer->worldPos)
                                             : math3d::Vec3{};

        dl->PushClipRect(ImVec2(rx0 + 1.0f, ry0 + 1.0f), ImVec2(rx1 - 1.0f, ry1 - 1.0f), true);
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
            }

            // Radial clamping preserves true bearing angle when outside radar range
            float normX = localRight / kRadarRange;
            float normY = localFwd / kRadarRange;
            const float maxAbs = std::max(std::fabs(normX), std::fabs(normY));
            if (maxAbs > 1.0f) {
                normX /= maxAbs;
                normY /= maxAbs;
            }

            const float px = rcx + normX * usableHalf;
            const float py = rcy - normY * usableHalf;

            bool aimingAtTarget = false;
            if (drawEnemyCones && !isAlly && p.hasPose) {
                const float eLen = std::hypot(p.lookDir.x, p.lookDir.z);
                if (eLen > 1e-4f) {
                    const float eFwdX = p.lookDir.x / eLen;
                    const float eFwdZ = p.lookDir.z / eLen;
                    const float dirRight = eFwdX * rightX + eFwdZ * rightZ;
                    const float dirFwd = eFwdX * fwdX + eFwdZ * fwdZ;
                    const float sx = dirRight;
                    const float sy = -dirFwd;

                    if (hasTargetForAimCheck) {
                        const math3d::Vec3 toTarget{
                            targetAimPt.x - p.eyePos.x,
                            targetAimPt.y - p.eyePos.y,
                            targetAimPt.z - p.eyePos.z
                        };
                        const float dist3D = math3d::Vec3Len(toTarget);
                        if (dist3D > 0.5f && dist3D <= 250.0f &&
                            math3d::AngleBetweenDeg(p.lookDir, toTarget) < 10.0f) {
                            aimingAtTarget = true;
                        }
                    }

                    // Subtle FOV cone + crisp look-direction tick
                    const float coneR = (aimingAtTarget ? 22.0f : 14.0f) * scale;
                    const float tickR = (aimingAtTarget ? 15.0f : 10.0f) * scale;
                    constexpr float kCosHalf = 0.93969262f; // cos(20 deg)
                    constexpr float kSinHalf = 0.34202014f; // sin(20 deg)
                    const ImVec2 p0(px, py);
                    const ImVec2 pL(px + (sx * kCosHalf - sy * kSinHalf) * coneR,
                                    py + (sx * kSinHalf + sy * kCosHalf) * coneR);
                    const ImVec2 pR(px + (sx * kCosHalf + sy * kSinHalf) * coneR,
                                    py + (-sx * kSinHalf + sy * kCosHalf) * coneR);
                    const ImVec2 pTip(px + sx * tickR, py + sy * tickR);

                    const ImU32 coneCol = aimingAtTarget ? IM_COL32(255, 205, 55, 88) : IM_COL32(255, 95, 75, 42);
                    const ImU32 tickCol = aimingAtTarget ? IM_COL32(255, 225, 75, 245) : IM_COL32(255, 130, 105, 195);
                    dl->AddTriangleFilled(p0, pL, pR, coneCol);
                    dl->AddLine(p0, pTip, tickCol, aimingAtTarget ? 1.5f : 1.1f);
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

    const char* tag = cfg.scoreboardOpen
                          ? ((cfg.radarMode == 1) ? "VIEW [Drag]" : "ALL [Drag]")
                          : ((cfg.radarMode == 1) ? "VIEW" : "ALL");
    AddTextShadow(dl, ImVec2(rx0 + 6.0f, ry0 + 4.0f),
                  hoveredOrDragging ? IM_COL32(255, 230, 110, 250) : IM_COL32(155, 175, 195, 230),
                  tag);
}

void RenderRadar(ImDrawList* bgDl, OverlaySettings& cfg, const FrameSnapshot& snap) {
    if (cfg.radarMode >= 2) {
        return;
    }

    const float scale = math3d::ClampF32(snap.screenH / 720.0f, 0.8f, 2.2f);
    const float radarSize = std::round(190.0f * scale);
    const float margin = std::round(10.0f * scale);
    if (snap.screenW < radarSize + margin * 2.0f || snap.screenH < radarSize + margin * 2.0f) {
        return;
    }

    // Default position sits to the left of BF2142's native top-right minimap (~235px * scale)
    const float nativeMinimapReserve = std::round(235.0f * scale);
    float rx0 = snap.screenW - nativeMinimapReserve - radarSize - margin;
    float ry0 = margin;
    if (rx0 < margin) {
        rx0 = snap.screenW - radarSize - margin;
    }

    if (cfg.radarHasCustomPos) {
        rx0 = cfg.radarPosX;
        ry0 = cfg.radarPosY;
    }
    rx0 = math3d::ClampF32(rx0, 2.0f, std::max(2.0f, snap.screenW - radarSize - 2.0f));
    ry0 = math3d::ClampF32(ry0, 2.0f, std::max(2.0f, snap.screenH - radarSize - 2.0f));

    if (!cfg.scoreboardOpen) {
        DrawRadarContents(bgDl, cfg, snap, rx0, ry0, radarSize, scale, false);
        return;
    }

    // When Scoreboard (Tab) is open, wrap radar in an interactive frameless drag zone
    if (ImGui::IsMouseHoveringRect(ImVec2(rx0, ry0), ImVec2(rx0 + radarSize, ry0 + radarSize), false) &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        ImGui::SetNextWindowFocus();
    }
    ImGui::SetNextWindowPos(ImVec2(rx0, ry0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(radarSize, radarSize), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                   ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBackground |
                                   ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("##DraggableRadarWin", nullptr, flags)) {
        ImGui::InvisibleButton("##RadarDragHandle", ImVec2(radarSize, radarSize));
        const bool hovered = ImGui::IsItemHovered();
        const bool activeDrag = ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f);
        if (activeDrag) {
            const ImVec2 delta = ImGui::GetIO().MouseDelta;
            rx0 = math3d::ClampF32(rx0 + delta.x, 2.0f, std::max(2.0f, snap.screenW - radarSize - 2.0f));
            ry0 = math3d::ClampF32(ry0 + delta.y, 2.0f, std::max(2.0f, snap.screenH - radarSize - 2.0f));
            cfg.radarPosX = rx0;
            cfg.radarPosY = ry0;
            cfg.radarHasCustomPos = true;
        }
        DrawRadarContents(ImGui::GetWindowDrawList(), cfg, snap, rx0, ry0, radarSize, scale, hovered || activeDrag);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

void RenderHUD(ImDrawList* dl, const OverlaySettings& cfg, const FrameSnapshot& snap, const aim::AimAnalyzer& analyzer) {
    if (!cfg.showHUD) {
        return;
    }

    char camTag[32] = "Off";
    if (cfg.povEnabled) {
        std::snprintf(camTag, sizeof(camTag), cfg.povActive ? "POV(+%.2fm)" : "POV-WAIT(+%.2fm)", cfg.povForwardOffset);
    } else if (snap.demoState.demoActive) {
        std::snprintf(camTag, sizeof(camTag), "%s", (snap.demoState.cameraMode != 0) ? "Follow" : "Free");
    }

    char line1[256] = {};
    ImU32 line1Col = IM_COL32(255, 255, 255, 255);
    if (snap.targetPlayer) {
        const auto& tp = *snap.targetPlayer;
        const char* st = "LIVE";
        if (!tp.isAlive || !tp.hasPose) {
            st = "WAITING RESPAWN";
            line1Col = IM_COL32(255, 165, 100, 255);
        } else if (tp.inVehicle) {
            st = "VEH";
            line1Col = IM_COL32(255, 220, 110, 255);
        }
        char zoomStr[32] = "HIP";
        if (tp.isAlive && tp.zoomFactor >= 0.05f && tp.zoomFactor < 0.95f) {
            const float mag = 1.0f / tp.zoomFactor;
            std::snprintf(zoomStr, sizeof(zoomStr), "%s %.1fx", (mag >= 3.0f) ? "SCOPE" : "ADS", mag);
            if (!tp.inVehicle) {
                line1Col = (mag >= 3.0f) ? IM_COL32(255, 190, 75, 255) : IM_COL32(110, 240, 255, 255);
            }
        }
        std::snprintf(line1, sizeof(line1), "[%d] %s T%u %s | %d/%d | %s | Cam:%s",
                      tp.id, tp.name.c_str(), tp.team, st, tp.kills, tp.deaths, zoomStr, camTag);
    } else if (cfg.hasSelectedTarget && !cfg.selectedTargetName.empty()) {
        line1Col = IM_COL32(255, 165, 100, 255);
        std::snprintf(line1, sizeof(line1), "[%d] %s [WAITING RESPAWN] | Cam:%s",
                      cfg.selectedTargetID, cfg.selectedTargetName.c_str(), camTag);
    } else {
        std::snprintf(line1, sizeof(line1), "Target: None | Cam:%s", camTag);
    }

    const bool showAim = snap.targetPlayer && snap.targetPlayer->isAlive && snap.targetPlayer->hasPose &&
                         snap.closestEnemy && snap.minAngle <= 12.0f && snap.closestDist <= 120.0f;

    char line2[256] = {};
    ImU32 aimCol = IM_COL32(195, 210, 225, 255);
    if (showAim) {
        if (snap.minAngle <= 1.5f) aimCol = IM_COL32(255, 75, 75, 255);
        else if (snap.minAngle <= 5.0f) aimCol = IM_COL32(255, 230, 50, 255);

        char statsBuf[96] = {};
        if (analyzer.SnapCount() > 0 || analyzer.LockCount() > 0) {
            std::snprintf(statsBuf, sizeof(statsBuf), " | Snaps:%d Locks:%d", analyzer.SnapCount(), analyzer.LockCount());
        }
        char lockBuf[48] = {};
        if (analyzer.IsLocking() && (analyzer.CurrentLockDuration() >= 0.1f || snap.minAngle <= 1.5f)) {
            std::snprintf(lockBuf, sizeof(lockBuf), " [LOCK %.1fs]", analyzer.CurrentLockDuration());
        }
        std::snprintf(line2, sizeof(line2), "Aim -> %s %.1f deg (%.0fm)%s%s",
                      snap.closestEnemy->name.c_str(), snap.minAngle, snap.closestDist, statsBuf, lockBuf);
    }

    static const char* kLaserNames[] = {"Beam", "Dot", "Off"};
    static const char* kRadarNames[] = {"All", "View", "Off"};
    const char* lName = (cfg.laserMode >= 0 && cfg.laserMode < 3) ? kLaserNames[cfg.laserMode] : "Off";
    const char* rName = (cfg.radarMode >= 0 && cfg.radarMode < 3) ? kRadarNames[cfg.radarMode] : "Off";

    char povStr[32] = "OFF";
    if (cfg.povEnabled) {
        std::snprintf(povStr, sizeof(povStr), "ON(+%.2fm)", cfg.povForwardOffset);
    }

    static const char* kEspNames[] = {"Skeleton", "Box", "Both", "Off"};
    const char* espName = (cfg.espMode >= 0 && cfg.espMode < 4) ? kEspNames[cfg.espMode] : "Off";

    char line3[256] = {};
#ifdef DEMO_ONLY_BUILD
    std::snprintf(line3, sizeof(line3), "ESP:%s[F4] | POV:%s | Laser:%s(%.0fm) | Radar:%s | Telem:%s[F3] | [F1] Справка",
                  espName, povStr, lName, cfg.laserLength, rName, cfg.showTelemetry ? "ON" : "OFF");
#else
    std::snprintf(line3, sizeof(line3), "ESP:%s[F4] | POV:%s | Laser:%s(%.0fm) | Radar:%s | Telem:%s[F3] | [F1] Справка [F10] Diag",
                  espName, povStr, lName, cfg.laserLength, rName, cfg.showTelemetry ? "ON" : "OFF");
#endif

    if (!cfg.statusMsg.empty() && std::chrono::steady_clock::now() < cfg.statusUntil) {
        std::string tmp = std::string(line3) + " [" + cfg.statusMsg + "]";
        std::snprintf(line3, sizeof(line3), "%s", tmp.c_str());
    }

    static const char* kWatermark = "demoanal by pauk";
    const ImVec2 szBrand = ImGui::CalcTextSize(kWatermark);
    const ImVec2 sz1 = ImGui::CalcTextSize(line1);
    const ImVec2 sz2 = showAim ? ImGui::CalcTextSize(line2) : ImVec2(0, 0);
    const ImVec2 sz3 = ImGui::CalcTextSize(line3);
    const float row1W = sz1.x + 18.0f + szBrand.x;
    const float maxW = std::max({row1W, sz2.x, sz3.x, 250.0f});
    const float rowH = ImGui::GetTextLineHeight() + 3.0f;
    const int numRows = showAim ? 3 : 2;
    const float padX = 8.0f;
    const float padY = 6.0f;
    const float x0 = 10.0f;
    const float y0 = 10.0f;
    const float hudW = maxW + padX * 2.0f;
    const float hudH = padY * 2.0f + rowH * numRows;

    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + hudW, y0 + hudH), IM_COL32(18, 22, 28, 220), 4.0f);
    dl->AddRect(ImVec2(x0, y0), ImVec2(x0 + hudW, y0 + hudH), IM_COL32(65, 82, 105, 235), 4.0f, 0, 1.0f);

    float yCur = y0 + padY;
    AddTextShadow(dl, ImVec2(x0 + padX, yCur), line1Col, line1);
    AddTextShadow(dl, ImVec2(x0 + hudW - padX - szBrand.x, yCur), IM_COL32(115, 215, 255, 240), kWatermark);
    yCur += rowH;
    if (showAim) {
        AddTextShadow(dl, ImVec2(x0 + padX, yCur), aimCol, line2);
        yCur += rowH;
    }
    AddTextShadow(dl, ImVec2(x0 + padX, yCur), IM_COL32(165, 185, 205, 255), line3);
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

static void RenderKillFeed(ImDrawList* dl, const OverlaySettings& cfg, const aim::AimAnalyzer& analyzer) {
    const auto& feed = analyzer.KillFeed();
    if (feed.empty()) {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    const float rowH = ImGui::GetTextLineHeight() + 6.0f;
    // Place below native BF2142 top-left chat / green server disconnect lines
    float y = cfg.showHUD ? 225.0f : 180.0f;
    const float x0 = 10.0f;

    for (const auto& entry : feed) {
        const float age = std::chrono::duration<float>(now - entry.time).count();
        if (age > 6.5f) {
            continue;
        }
        float alpha = 1.0f;
        if (age > 5.0f) {
            alpha = std::max(0.0f, 1.0f - (age - 5.0f) / 1.5f);
        }
        const int aBg = static_cast<int>(205.0f * alpha);
        const int aTxt = static_cast<int>(255.0f * alpha);
        const int aAcc = static_cast<int>(240.0f * alpha);
        if (aTxt <= 4) {
            continue;
        }

        char line[192] = {};
        const char* approx = entry.inferredFromAim ? "~" : "";
        if (entry.distance > 0.5f) {
            std::snprintf(line, sizeof(line), "KILL  %s -> %s (%s%.0fm)",
                          entry.killerName.c_str(), entry.victimName.c_str(), approx, entry.distance);
        } else {
            std::snprintf(line, sizeof(line), "KILL  %s -> %s",
                          entry.killerName.c_str(), entry.victimName.c_str());
        }

        const ImVec2 sz = ImGui::CalcTextSize(line);
        const float padX = 8.0f;
        const float pillW = sz.x + padX * 2.0f + 4.0f;
        const float pillH = rowH;

        dl->AddRectFilled(ImVec2(x0, y), ImVec2(x0 + pillW, y + pillH), IM_COL32(22, 18, 22, aBg), 3.0f);
        dl->AddRectFilled(ImVec2(x0, y), ImVec2(x0 + 3.0f, y + pillH), IM_COL32(255, 95, 75, aAcc), 2.0f);
        dl->AddRect(ImVec2(x0, y), ImVec2(x0 + pillW, y + pillH), IM_COL32(120, 65, 65, aBg), 3.0f, 0, 1.0f);

        AddTextShadow(dl, ImVec2(x0 + padX + 2.0f, y + 3.0f), IM_COL32(255, 225, 130, aTxt), line);
        y += pillH + 3.0f;
    }
}

void RenderHelpCard(OverlaySettings& cfg, float screenW, float screenH) {
    if (!cfg.showHelp) {
        return;
    }
    ImGui::SetNextWindowPos(ImVec2(screenW * 0.5f, screenH * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowBgAlpha(0.94f);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize |
                                   ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("Горячие клавиши — BF2142 Internal Analyzer###HelpCard", &cfg.showHelp, flags)) {
        struct Row { const char* key; const char* desc; };
        static const Row kRows[] = {
            {"Tab",         "Интерактивная таблица игроков и переключение камеры"},
            {"PgUp / PgDn", "Следующий / предыдущий живой игрок"},
            {"F3",          "Телеметрия аима: график угла/скорости и сводка Вкл/Выкл"},
            {"F4",          "ESP режим (Скелет -> Бокс -> Оба -> Выкл)"},
            {"F5",          "Радар (Все -> Обзор -> Выкл; перетаскивание мышью в Tab)"},
            {"F6",          "Вид от 1-го лица (POV / Eye-Cam) Вкл/Выкл"},
            {"[ / ]",       "Смещение POV вперёд (0.00..4.00м: пехота/техника)"},
            {"F7",          "Лазер цели (Луч -> Точка -> Выкл)"},
            {"F8 / F9",     "Длина лазера (-/+ 10м)"},
#ifndef DEMO_ONLY_BUILD
            {"F10",         "Окно живой диагностики матриц (кнопка или [F2] -> dump.txt)"},
            {"F2",          "Быстрый дамп матриц и скелета в dump.txt"},
#endif
            {"F11",         "Сброс статистики Aim-анализатора (aim_log.txt)"},
            {"= / -",       "Подстройка множителя масштаба FOV"},
            {"Insert",      "Скрыть / показать верхний HUD"},
            {"F1",          "Показать / скрыть эту справку"},
            {"End",         "Безопасная выгрузка DLL из процесса игры"}
        };
        if (ImGui::BeginTable("HelpTbl", 2, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX)) {
            ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 110.0f);
            ImGui::TableSetupColumn("Desc", ImGuiTableColumnFlags_WidthStretch);
            for (const auto& r : kRows) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.32f, 1.0f), "%s", r.key);
                ImGui::TableSetColumnIndex(1);
                ImGui::TextUnformatted(r.desc);
            }
            ImGui::EndTable();
        }
    }
    ImGui::End();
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

std::string BuildDiagnosticDumpText(const OverlaySettings& cfg, const FrameSnapshot& snap) {
    std::ostringstream oss;
    char buf[512];

    std::snprintf(buf, sizeof(buf),
                  "=== CAMERA & DEMO CONTROLLER ===\n"
                  "  Game*:          0x%08X | DemoRecorder*: 0x%08X | DemoActive: %s\n"
                  "  ReplayCamera*:  0x%08X | CameraMode(+0x10): %d (%s) | FollowedID(+0x08): %d\n"
                  "  FreeCamera*:    0x%08X | FreeCam->vt[0x78]() Mat4*: 0x%08X (offset +0x%X)\n"
                  "  Renderer*:      0x%08X | ActiveCamera*: 0x%08X | vFOV: %.2f deg\n"
                  "  POV Enabled:    %s | POV Active: %s | POV Forward Offset: +%.2fm\n",
                  static_cast<unsigned>(snap.demoState.gamePtr),
                  static_cast<unsigned>(snap.demoState.demoRecorderPtr),
                  snap.demoState.demoActive ? "YES" : "NO",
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

    std::string body = BuildDiagnosticDumpText(cfg, snap);
    std::fprintf(f, "\n====================================================================\n");
    std::fprintf(f, "[%s] BF2142 INTERNAL DIAGNOSTIC SNAPSHOT\n", ts);
    std::fprintf(f, "====================================================================\n%s\n", body.c_str());
    std::fflush(f);
    std::fclose(f);
    return true;
}
#endif

#ifdef DEMO_ONLY_BUILD
static void RenderDemoOnlyLockedBanner(ImDrawList* dl) {
    static const char* kStatus = "Replay inactive";
    static const char* kBrand = "demoanal by pauk";
    static const char* kSub = "[F1] Help | [End] Unload";

    const ImVec2 szStatus = ImGui::CalcTextSize(kStatus);
    const ImVec2 szBrand = ImGui::CalcTextSize(kBrand);
    const ImVec2 szSub = ImGui::CalcTextSize(kSub);
    const float row1W = szStatus.x + 18.0f + szBrand.x;
    const float maxW = std::max({row1W, szSub.x, 220.0f});
    const float rowH = ImGui::GetTextLineHeight() + 3.0f;
    const float padX = 8.0f;
    const float padY = 6.0f;
    const float x0 = 10.0f;
    const float y0 = 10.0f;
    const float hudW = maxW + padX * 2.0f;
    const float hudH = padY * 2.0f + rowH * 2.0f;

    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + hudW, y0 + hudH), IM_COL32(18, 22, 28, 220), 4.0f);
    dl->AddRect(ImVec2(x0, y0), ImVec2(x0 + hudW, y0 + hudH), IM_COL32(65, 82, 105, 235), 4.0f, 0, 1.0f);

    AddTextShadow(dl, ImVec2(x0 + padX, y0 + padY), IM_COL32(215, 220, 230, 255), kStatus);
    AddTextShadow(dl, ImVec2(x0 + hudW - padX - szBrand.x, y0 + padY), IM_COL32(115, 215, 255, 240), kBrand);
    AddTextShadow(dl, ImVec2(x0 + padX, y0 + padY + rowH), IM_COL32(155, 175, 195, 255), kSub);
}
#endif

void RenderAll(
    OverlaySettings& cfg,
    const FrameSnapshot& snap,
    const aim::AimAnalyzer& analyzer,
    int32_t& outPickedTargetID,
    bool& outUserSwitchedTarget,
    bool& outRequestCloseScoreboard) {
    outPickedTargetID = -1;
    outUserSwitchedTarget = false;
    outRequestCloseScoreboard = false;

    ImDrawList* bg = ImGui::GetBackgroundDrawList();

#ifdef DEMO_ONLY_BUILD
    if (!snap.demoState.demoActive) {
        RenderDemoOnlyLockedBanner(bg);
        RenderHelpCard(cfg, snap.screenW, snap.screenH);
        return;
    }
#endif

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
    RenderKillFeed(bg, cfg, analyzer);
    RenderAimTelemetry(bg, cfg, snap, analyzer);

    RenderHelpCard(cfg, snap.screenW, snap.screenH);
    RenderScoreboardWindow(cfg, snap, outPickedTargetID, outUserSwitchedTarget, outRequestCloseScoreboard);
    RenderRadar(bg, cfg, snap);
#ifndef DEMO_ONLY_BUILD
    RenderDiagnosticWindow(cfg, snap);
#endif
}

} // namespace ui

#include "game_state.h"
#include "safe_mem.h"

#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace game {

namespace {

bool IsDefaultDeadPos(const math3d::Vec3& v) {
    const bool isZero = std::fabs(v.x) < 0.05f && std::fabs(v.y) < 0.05f && std::fabs(v.z) < 0.05f;
    const bool isOrigin1 = std::fabs(v.x) < 0.05f && std::fabs(v.y - 1.0f) < 0.05f && std::fabs(v.z) < 0.05f;
    return isZero || isOrigin1;
}

bool IsValidWorldPos(const math3d::Vec3& p) {
    if (!math3d::IsValidVec3(p) || IsDefaultDeadPos(p)) {
        return false;
    }
    // Reject unit rotation vectors around origin
    if (std::fabs(p.x) <= 1.05f && std::fabs(p.y) <= 1.05f && std::fabs(p.z) <= 1.05f) {
        return false;
    }
    return true;
}

std::string ReadPlayerName(uintptr_t playerPtr) {
    std::string s = safemem::SafeReadStdString(playerPtr + offsets::kPlayerNameB);
    if (!s.empty()) {
        return s;
    }
    s = safemem::SafeReadStdString(playerPtr + offsets::kPlayerNameA);
    if (!s.empty()) {
        return s;
    }
    return "<unknown>";
}

// Mirrors BF2142.exe 0x006F1D70: walks parent chain to the root world CObject*
uintptr_t GetRootWorldObject(uintptr_t obj) {
    uintptr_t cur = obj;
    for (int depth = 0; depth < 8 && safemem::IsReadableRange(cur, 0x40); ++depth) {
        uint8_t flags17 = 0;
        if (!safemem::SafeRead<uint8_t>(cur + offsets::kObjectRootFlags17, flags17)) {
            break;
        }
        if ((flags17 & 0x01) != 0) {
            return cur;
        }
        uintptr_t cachedRoot = 0;
        if (safemem::SafeRead<uintptr_t>(cur + offsets::kObjectCachedRoot1C, cachedRoot) &&
            safemem::IsReadableRange(cachedRoot, 0x40)) {
            return cachedRoot;
        }
        uintptr_t parent = 0;
        if (!safemem::SafeRead<uintptr_t>(cur + offsets::kObjectParent34, parent) ||
            !safemem::IsReadableRange(parent, 0x40) || parent == cur) {
            break;
        }
        cur = parent;
    }
    return obj;
}

void TraverseClassManager(uintptr_t classMgr, std::unordered_map<std::string, uintptr_t>& outMap) {
    uint32_t head = 0, size = 0;
    if (!safemem::SafeRead<uint32_t>(classMgr + offsets::kClassMgrHead, head) ||
        !safemem::SafeRead<uint32_t>(classMgr + offsets::kClassMgrSize, size)) {
        return;
    }
    if (!safemem::IsReadableRange(head, 0x10) || size == 0 || size > 512) {
        return;
    }
    uint32_t root = 0;
    if (!safemem::SafeRead<uint32_t>(head + offsets::kMapRoot, root) || root == head) {
        return;
    }

    std::vector<uint32_t> stack;
    std::unordered_set<uint32_t> visited;
    stack.push_back(root);

    while (!stack.empty() && visited.size() < 256) {
        uint32_t node = stack.back();
        stack.pop_back();
        if (!safemem::IsReadableRange(node, 0x30) || node == head || visited.count(node)) {
            continue;
        }
        visited.insert(node);

        uint32_t left = 0, right = 0, valPtr = 0;
        safemem::SafeRead<uint32_t>(node + offsets::kMapLeft, left);
        safemem::SafeRead<uint32_t>(node + offsets::kMapRight, right);
        safemem::SafeRead<uint32_t>(node + offsets::kMapValPtr, valPtr);

        std::string key = safemem::SafeReadStdString(node + offsets::kMapKeyB);
        if (key.empty()) {
            key = safemem::SafeReadStdString(node + offsets::kMapKeyA);
        }
        if (!key.empty() && safemem::IsValidUserRange(valPtr, 4)) {
            outMap[key] = valPtr;
        }
        if (left != head && safemem::IsValidUserRange(left, 0x30)) stack.push_back(left);
        if (right != head && safemem::IsValidUserRange(right, 0x30)) stack.push_back(right);
    }
}

} // namespace

bool GameReader::RefreshModules() {
    bf2142Base_ = reinterpret_cast<uintptr_t>(GetModuleHandleA("BF2142.exe"));
    if (bf2142Base_ == 0) {
        bf2142Base_ = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    }
    rendBase_ = reinterpret_cast<uintptr_t>(GetModuleHandleA("RendDX9.dll"));
    return bf2142Base_ != 0 && rendBase_ != 0;
}

void GameReader::ResolveManagers(uintptr_t& outClassMgr, uintptr_t& outPlayerMgr, uintptr_t& outRenderer) {
    outClassMgr = 0;
    outPlayerMgr = 0;
    outRenderer = 0;
    if (!RefreshModules()) {
        return;
    }

    uint32_t cm = 0, pm = 0, rend = 0;
    safemem::SafeRead<uint32_t>(bf2142Base_ + offsets::kClassManagerStatic, cm);
    safemem::SafeRead<uint32_t>(bf2142Base_ + offsets::kPlayerManagerStatic, pm);
    safemem::SafeRead<uint32_t>(rendBase_ + offsets::kRendererStatic, rend);

    outClassMgr = cm;
    outPlayerMgr = pm;
    outRenderer = rend;

    if ((!safemem::IsReadableRange(outPlayerMgr, 0x20) || !safemem::IsReadableRange(outRenderer, 0x100)) &&
        safemem::IsReadableRange(outClassMgr, 0x40)) {
        std::unordered_map<std::string, uintptr_t> classes;
        TraverseClassManager(outClassMgr, classes);
        if (!safemem::IsReadableRange(outPlayerMgr, 0x20)) {
            auto it = classes.find("PlayerManager");
            if (it != classes.end()) outPlayerMgr = it->second;
        }
        if (!safemem::IsReadableRange(outRenderer, 0x100)) {
            auto it = classes.find("Renderer");
            if (it != classes.end()) outRenderer = it->second;
        }
    }
}

uintptr_t GameReader::ReadCamera(uintptr_t renderer, math3d::CameraData& outCam) {
    outCam = math3d::CameraData{};
    if (!safemem::IsReadableRange(renderer, 0x100)) {
        return 0;
    }
    uint32_t activeCam = 0;
    if (!safemem::SafeRead<uint32_t>(renderer + offsets::kRendererActiveCam, activeCam) ||
        !safemem::IsReadableRange(activeCam, 0x180)) {
        return 0;
    }

    math3d::Vec3 pos{};
    if (safemem::SafeRead<math3d::Vec3>(activeCam + offsets::kCamPos, pos) && math3d::IsValidVec3(pos)) {
        outCam.pos = pos;
    }
    math3d::Mat4 vm{};
    if (safemem::SafeRead<math3d::Mat4>(activeCam + offsets::kCamViewMat, vm) && math3d::IsValidMat4(vm)) {
        outCam.viewMatrix = vm;
    }
    math3d::Mat4 pm{};
    if (safemem::SafeRead<math3d::Mat4>(activeCam + offsets::kCamProjMat, pm) && math3d::IsValidProjMat4(pm)) {
        outCam.projMatrix = pm;
        outCam.hasValidProj = true;
    }
    float f = 0.0f;
    if (safemem::SafeRead<float>(activeCam + offsets::kCamVpWidth, f) && math3d::IsFinite(f)) outCam.vpWidth = f;
    if (safemem::SafeRead<float>(activeCam + offsets::kCamVpHeight, f) && math3d::IsFinite(f)) outCam.vpHeight = f;
    if (safemem::SafeRead<float>(activeCam + offsets::kCamFov1C, f) && math3d::IsFinite(f)) outCam.fovRad1C = f;
    if (safemem::SafeRead<float>(activeCam + offsets::kCamFovRad24, f) && math3d::IsFinite(f)) outCam.fovRad24 = f;
    if (safemem::SafeRead<float>(activeCam + offsets::kCamAspect34, f) && math3d::IsFinite(f)) outCam.aspect34 = f;

    return activeCam;
}

bool GameReader::ResolveObjectWorldMatrix(uintptr_t objAddr, math3d::Mat4& outMat, uintptr_t& outMatAddr) {
    outMat = math3d::Mat4{};
    outMatAddr = 0;
    if (!safemem::IsReadableRange(objAddr, 0xE0)) {
        return false;
    }

    // 1) Engine-authoritative virtual call: CObject::getTransformation() (vt[0x78], verified at 0x005F908A)
    uintptr_t vtMatPtr = 0;
    if (safemem::SafeVCallPtr0(objAddr, offsets::kVtObjGetTransform, vtMatPtr) &&
        safemem::IsReadableRange(vtMatPtr, sizeof(math3d::Mat4))) {
        math3d::Mat4 m{};
        if (safemem::SafeRead<math3d::Mat4>(vtMatPtr, m) && math3d::IsPlausibleRigidWorldMat(m)) {
            outMat = m;
            outMatAddr = vtMatPtr;
            return true;
        }
    }

    // 2) Safe structural fallback: check +0xA0 (verified in BF2142 dump.txt!), +0x88, and +0x98
    // validating homogeneous column [0, 0, 0, 1] and orthonormal rows so we NEVER read a shifted (Y, Z, 1.0f) slice!
    for (uint32_t off : {offsets::kObjectWorldMatA0, offsets::kObjectWorldMat88, offsets::kObjectWorldMat98}) {
        math3d::Mat4 m{};
        if (safemem::SafeRead<math3d::Mat4>(objAddr + off, m) && math3d::IsPlausibleRigidWorldMat(m)) {
            outMat = m;
            outMatAddr = objAddr + off;
            return true;
        }
    }
    return false;
}

namespace {

bool ContainsSubstrCI(const std::string& haystack, const char* needle) {
    if (!needle || !needle[0]) return false;
    const size_t nLen = std::strlen(needle);
    if (nLen > haystack.size()) return false;
    for (size_t i = 0; i + nLen <= haystack.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < nLen; ++j) {
            const char a = static_cast<char>(std::tolower(static_cast<unsigned char>(haystack[i + j])));
            const char b = static_cast<char>(std::tolower(static_cast<unsigned char>(needle[j])));
            if (a != b) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

// Filters out finger, facial, weapon/kit attachment, IK, twist/roll, and mesh helper bones
// so only clean anatomical skeleton joints (head, neck, spine, pelvis, arms, legs, feet) are drawn.
bool IsExcludedClutterBoneName(const std::string& name) {
    static const char* kExcluded[] = {
        "mesh", "finger", "thumb", "index", "middle", "ring", "pinky", "carp", "metacarp",
        "weapon", "gun", "rifle", "pistol", "camera", "cam", "ik", "effect", "locator", "attach",
        "pouch", "holster", "bag", "backpack", "flap", "strap", "skirt", "coat", "visor", "helmet",
        "eye", "jaw", "tongue", "brow", "lip", "cheek", "lid", "nostril", "mouth", "ear", "chin", "nose",
        "twist", "roll", "ullna", "ulna", "aux", "dummy", "prop", "toe"
    };
    for (const char* pat : kExcluded) {
        if (ContainsSubstrCI(name, pat)) {
            return true;
        }
    }
    return false;
}

math3d::Vec3 TransformLocalPoint(const math3d::Vec3& localPt, const math3d::Mat4& worldMat) {
    return {
        localPt.x * worldMat.m[0][0] + localPt.y * worldMat.m[1][0] + localPt.z * worldMat.m[2][0] + worldMat.m[3][0],
        localPt.x * worldMat.m[0][1] + localPt.y * worldMat.m[1][1] + localPt.z * worldMat.m[2][1] + worldMat.m[3][1],
        localPt.x * worldMat.m[0][2] + localPt.y * worldMat.m[1][2] + localPt.z * worldMat.m[2][2] + worldMat.m[3][2]
    };
}

} // namespace

const GameReader::CachedSkelTopology* GameReader::GetOrBuildSkeletonTopology(uintptr_t boneInfosPtr, int32_t boneCount) {
    if (boneCount < 8 || boneCount > 128 || !safemem::IsReadableRange(boneInfosPtr, static_cast<size_t>(boneCount) * offsets::kBoneInfoStride)) {
        return nullptr;
    }

    auto it = skelTopoCache_.find(boneInfosPtr);
    if (it != skelTopoCache_.end() && it->second.boneCount == boneCount) {
        // Rebuild if names weren't loaded yet on an earlier frame
        if (it->second.hasNames) {
            return &it->second;
        }
    }

    uint32_t nameVecBeg = 0, nameVecEnd = 0;
    uint32_t nameTableCount = 0;
    if (bf2142Base_ != 0 &&
        safemem::SafeRead<uint32_t>(bf2142Base_ + offsets::kBoneNameTableVecBeg, nameVecBeg) &&
        safemem::SafeRead<uint32_t>(bf2142Base_ + offsets::kBoneNameTableVecEnd, nameVecEnd) &&
        nameVecEnd > nameVecBeg &&
        safemem::IsReadableRange(nameVecBeg, 0x1C)) {
        const uint32_t diff = nameVecEnd - nameVecBeg;
        if (diff <= 4096 * offsets::kBoneNameStdStrSize) {
            nameTableCount = diff / offsets::kBoneNameStdStrSize;
        }
    }

    CachedSkelTopology topo{};
    topo.boneCount = boneCount;
    topo.rawParent.assign(boneCount, -1);
    topo.effectiveParent.assign(boneCount, -1);
    topo.isCore.assign(boneCount, 0);
    topo.names.resize(boneCount);

    int namedCount = 0;
    for (int32_t i = 0; i < boneCount; ++i) {
        const uintptr_t entryAddr = boneInfosPtr + static_cast<uintptr_t>(i) * offsets::kBoneInfoStride;
        uint16_t nameId = 0xFFFF;
        int16_t parentIdx = -1;
        safemem::SafeRead<uint16_t>(entryAddr + offsets::kBoneInfoNameId, nameId);
        safemem::SafeRead<int16_t>(entryAddr + offsets::kBoneInfoParentIdx, parentIdx);
        if (parentIdx < -1 || parentIdx >= boneCount || parentIdx == i) {
            parentIdx = -1;
        }
        topo.rawParent[i] = parentIdx;

        if (nameId < nameTableCount) {
            std::string bName = safemem::SafeReadStdString(
                nameVecBeg + static_cast<uintptr_t>(nameId) * offsets::kBoneNameStdStrSize, 48);
            if (!bName.empty()) {
                topo.names[i] = bName;
                ++namedCount;
            }
        }
    }

    topo.hasNames = (namedCount >= boneCount / 2);

    for (int32_t i = 0; i < boneCount; ++i) {
        const std::string& nm = topo.names[i];
        if (topo.hasNames) {
            if (!nm.empty() && !IsExcludedClutterBoneName(nm)) {
                topo.isCore[i] = 1;
                if (topo.headBoneIdx < 0 && (nm == "head" || ContainsSubstrCI(nm, "head"))) {
                    topo.headBoneIdx = i;
                }
                if (topo.neckBoneIdx < 0 && (nm == "neck" || ContainsSubstrCI(nm, "neck"))) {
                    topo.neckBoneIdx = i;
                }
            }
        } else {
            // Fallback when BoneNameTable is unavailable: keep primary lower-indexed skeleton joints
            topo.isCore[i] = (i < 56) ? 1 : 0;
        }
    }

    // Bridge each core bone to its nearest core ancestor (cleanly skipping twist/roll/ullna helper joints)
    for (int32_t i = 0; i < boneCount; ++i) {
        if (!topo.isCore[i]) {
            continue;
        }
        int16_t p = topo.rawParent[i];
        int hops = 0;
        while (p >= 0 && p < boneCount && !topo.isCore[p] && hops < 16) {
            p = topo.rawParent[p];
            ++hops;
        }
        topo.effectiveParent[i] = (p >= 0 && p < boneCount && topo.isCore[p]) ? p : -1;
    }

    if (skelTopoCache_.size() > 16) {
        skelTopoCache_.clear();
    }
    auto res = skelTopoCache_.insert_or_assign(boneInfosPtr, std::move(topo));
    return &res.first->second;
}

bool GameReader::ReadSoldierSkeleton(uintptr_t soldierPtr, const math3d::Mat4& soldierWorldMat, PlayerInfo& ioInfo) {
    if (!safemem::IsReadableRange(soldierPtr, offsets::kSoldierSkeletonComp + 8)) {
        return false;
    }
    uint32_t skelComp = 0;
    if (!safemem::SafeRead<uint32_t>(soldierPtr + offsets::kSoldierSkeletonComp, skelComp) ||
        !safemem::IsReadableRange(skelComp, 0x20)) {
        return false;
    }

    uint32_t boneInfosPtr = 0, boneMatsPtr = 0;
    int32_t boneCount = 0;
    if (!safemem::SafeRead<uint32_t>(skelComp + offsets::kSkelBoneInfosPtr, boneInfosPtr) ||
        !safemem::SafeRead<uint32_t>(skelComp + offsets::kSkelBoneMatsPtr, boneMatsPtr) ||
        !safemem::SafeRead<int32_t>(skelComp + offsets::kSkelBoneCount, boneCount)) {
        return false;
    }
    if (boneCount < 8 || boneCount > 128) {
        return false;
    }

    const CachedSkelTopology* topo = GetOrBuildSkeletonTopology(boneInfosPtr, boneCount);
    if (!topo) {
        return false;
    }

    math3d::Mat4 localMats[128];
    const size_t totalBytes = static_cast<size_t>(boneCount) * sizeof(math3d::Mat4);
    if (!safemem::SafeReadBytes(boneMatsPtr, localMats, totalBytes)) {
        return false;
    }

    math3d::Vec3 worldBones[128]{};
    uint8_t boneValid[128]{};

    ioInfo.skelSegments.clear();
    ioInfo.skelPoints.clear();
    ioInfo.skelSegments.reserve(32);
    ioInfo.skelPoints.reserve(32);

    float minWorldY = 1e9f;
    float maxWorldY = -1e9f;
    int highestIdx = -1;

    for (int32_t i = 0; i < boneCount; ++i) {
        if (!topo->isCore[i]) {
            continue;
        }
        const math3d::Mat4& bm = localMats[i];
        const math3d::Vec3 lp{bm.m[3][0], bm.m[3][1], bm.m[3][2]};
        if (!math3d::IsFinite(lp.x) || !math3d::IsFinite(lp.y) || !math3d::IsFinite(lp.z)) {
            continue;
        }
        if (std::fabs(lp.x) > 3.2f || std::fabs(lp.y) > 3.2f || std::fabs(lp.z) > 3.2f) {
            continue;
        }
        // Skip unanimated auxiliary bones parked at exact local origin (0,0,0) such as B[6] in dump.txt
        if (topo->rawParent[i] >= 0 &&
            std::fabs(lp.x) < 1e-4f && std::fabs(lp.y) < 1e-4f && std::fabs(lp.z) < 1e-4f) {
            continue;
        }
        // Verify homogeneous W ~ 1.0f
        if (std::fabs(bm.m[3][3] - 1.0f) > 0.1f) {
            continue;
        }

        const math3d::Vec3 wp = TransformLocalPoint(lp, soldierWorldMat);
        if (!math3d::IsValidVec3(wp)) {
            continue;
        }

        worldBones[i] = wp;
        boneValid[i] = 1;
        ioInfo.skelPoints.push_back(wp);

        if (wp.y < minWorldY) minWorldY = wp.y;
        if (wp.y > maxWorldY) {
            maxWorldY = wp.y;
            highestIdx = i;
        }
    }

    if (ioInfo.skelPoints.size() < 6) {
        ioInfo.skelPoints.clear();
        return false;
    }

    for (int32_t i = 0; i < boneCount; ++i) {
        if (!boneValid[i]) {
            continue;
        }
        const int16_t p = topo->effectiveParent[i];
        if (p < 0 || p >= boneCount || !boneValid[p]) {
            continue;
        }
        const float segLen = math3d::Vec3Dist(worldBones[i], worldBones[p]);
        // Filter micro-joints (< 3cm, e.g. fallback finger bones) and impossible (> 1.25m) stretches
        const float minSeg = topo->hasNames ? 0.015f : 0.06f;
        if (segLen >= minSeg && segLen <= 1.25f) {
            ioInfo.skelSegments.push_back({worldBones[p], worldBones[i]});
        }
    }

    if (ioInfo.skelSegments.size() < 4) {
        ioInfo.skelSegments.clear();
        ioInfo.skelPoints.clear();
        return false;
    }

    ioInfo.hasSkeleton = true;
    if (topo->headBoneIdx >= 0 && topo->headBoneIdx < boneCount && boneValid[topo->headBoneIdx]) {
        ioInfo.skelHeadPos = worldBones[topo->headBoneIdx];
        ioInfo.hasSkelHead = true;
    } else if (highestIdx >= 0) {
        ioInfo.skelHeadPos = worldBones[highestIdx];
        ioInfo.hasSkelHead = true;
    }

    // Update feetPos & headPos accurately from live world-space bones (handles standing/crouching/prone!)
    ioInfo.feetPos = {ioInfo.worldPos.x, minWorldY - 0.06f, ioInfo.worldPos.z};
    if (ioInfo.hasSkelHead) {
        const float topY = std::max(maxWorldY, ioInfo.skelHeadPos.y) + 0.13f;
        ioInfo.headPos = {ioInfo.skelHeadPos.x, topY, ioInfo.skelHeadPos.z};
    } else {
        ioInfo.headPos = {ioInfo.worldPos.x, maxWorldY + 0.12f, ioInfo.worldPos.z};
    }
    return true;
}

#ifndef DEMO_ONLY_BUILD
bool GameReader::InspectSoldierBones(uintptr_t soldierPtr, std::vector<BoneDiagEntry>& outEntries) {
    outEntries.clear();
    if (!RefreshModules() || !safemem::IsReadableRange(soldierPtr, offsets::kSoldierSkeletonComp + 8)) {
        return false;
    }
    uint32_t skelComp = 0;
    if (!safemem::SafeRead<uint32_t>(soldierPtr + offsets::kSoldierSkeletonComp, skelComp) ||
        !safemem::IsReadableRange(skelComp, 0x20)) {
        return false;
    }
    uint32_t boneInfosPtr = 0, boneMatsPtr = 0;
    int32_t boneCount = 0;
    if (!safemem::SafeRead<uint32_t>(skelComp + offsets::kSkelBoneInfosPtr, boneInfosPtr) ||
        !safemem::SafeRead<uint32_t>(skelComp + offsets::kSkelBoneMatsPtr, boneMatsPtr) ||
        !safemem::SafeRead<int32_t>(skelComp + offsets::kSkelBoneCount, boneCount) ||
        boneCount <= 0 || boneCount > 128) {
        return false;
    }

    const CachedSkelTopology* topo = GetOrBuildSkeletonTopology(boneInfosPtr, boneCount);
    if (!topo) {
        return false;
    }

    math3d::Mat4 localMats[128];
    if (!safemem::SafeReadBytes(boneMatsPtr, localMats, static_cast<size_t>(boneCount) * sizeof(math3d::Mat4))) {
        return false;
    }

    outEntries.reserve(boneCount);
    for (int32_t i = 0; i < boneCount; ++i) {
        BoneDiagEntry e{};
        e.index = i;
        e.parentIdx = topo->rawParent[i];
        e.effectiveParent = topo->effectiveParent[i];
        e.isCore = (topo->isCore[i] != 0);
        e.name = topo->names[i];
        e.localPos = {localMats[i].m[3][0], localMats[i].m[3][1], localMats[i].m[3][2]};
        outEntries.push_back(std::move(e));
    }
    return true;
}
#endif

DemoState GameReader::ReadDemoState() {
    DemoState st{};
    if (!RefreshModules()) {
        return st;
    }

    // Verified BF2142.exe v1.51 main-loop menu check (0x0040C20B..0x0040C228):
    //   1) *(BF2142.exe + 0x60F7A8) != 0 -> MainMenu / Front-End Swiff UI is open
    //   2) *(BF2142.exe + 0x72D148) -> +0x4E != 0 -> BF2Menu::isMenuActive() (vt[+0x154])
    uintptr_t mainMenu = 0;
    if (safemem::SafeRead<uintptr_t>(bf2142Base_ + offsets::kMainMenuStatic, mainMenu) &&
        mainMenu >= safemem::kMinUserAddr && mainMenu < safemem::kMaxUserAddr) {
        st.mainMenuPtr = mainMenu;
    }
    uintptr_t bf2Menu = 0;
    if (safemem::SafeRead<uintptr_t>(bf2142Base_ + offsets::kBF2MenuStatic, bf2Menu) &&
        safemem::IsReadableRange(bf2Menu, 0x280)) {
        st.bf2MenuPtr = bf2Menu;
        uint8_t active4E = 0;
        if (safemem::SafeRead<uint8_t>(bf2Menu + offsets::kBF2MenuActiveFlag, active4E)) {
            st.bf2MenuActive = (active4E != 0);
        }
        safemem::SafeRead<int32_t>(bf2Menu + offsets::kBF2MenuState270, st.bf2MenuState);
    }
    st.inMenu = (st.mainMenuPtr != 0) || st.bf2MenuActive;

    uint32_t gamePtr = 0;
    if (!safemem::SafeRead<uint32_t>(bf2142Base_ + offsets::kGameStatic, gamePtr) ||
        !safemem::IsReadableRange(gamePtr, 0x160)) {
        return st;
    }
    st.gamePtr = gamePtr;

    uint32_t demoRec = 0;
    if (!safemem::SafeRead<uint32_t>(gamePtr + offsets::kGameDemoRecorder, demoRec) ||
        !safemem::IsReadableRange(demoRec, 0x100)) {
        return st;
    }
    st.demoRecorderPtr = demoRec;

    uint32_t activeFlag = 0;
    uint8_t stoppedFlag = 1;
    if (!safemem::SafeRead<uint32_t>(demoRec + offsets::kDemoRecActiveFlag, activeFlag) ||
        !safemem::SafeRead<uint8_t>(demoRec + offsets::kDemoRecStoppedFlag, stoppedFlag) ||
        activeFlag == 0) {
        return st;
    }

    uintptr_t timeMgr = 0;
    if (safemem::SafeRead<uintptr_t>(bf2142Base_ + offsets::kTimeManagerStatic, timeMgr) &&
        safemem::IsReadableRange(timeMgr, 0x24)) {
        st.timeMgrPtr = timeMgr;
        st.simRateAddr = timeMgr + offsets::kTimeMgrSimRatePct;
        int32_t pct = 100;
        if (safemem::SafeRead<int32_t>(st.simRateAddr, pct) && pct >= 1 && pct <= 1000) {
            st.simRatePct = pct;
            st.playbackSpeed = static_cast<float>(pct) / 100.0f;
            st.hasPlaybackSpeed = true;
        }
    }

    if (stoppedFlag != 0) {
        st.demoPaused = true;
        return st;
    }

    uint32_t replayCam = 0;
    if (!safemem::SafeRead<uint32_t>(demoRec + offsets::kDemoRecReplayCam, replayCam) ||
        !safemem::IsReadableRange(replayCam, 0x80)) {
        return st;
    }
    st.replayCamPtr = replayCam;
    st.demoActive = true;

    safemem::SafeRead<int32_t>(replayCam + offsets::kReplayCamMode, st.cameraMode);
    if (!safemem::SafeRead<int32_t>(replayCam + offsets::kReplayCamFollowedID, st.followedPlayerID)) {
        st.followedPlayerID = -1;
    }

    uint32_t fcWrap = 0;
    if (safemem::SafeRead<uint32_t>(replayCam + offsets::kReplayCamFreeCamPtr, fcWrap) &&
        safemem::IsReadableRange(fcWrap, 0x08)) {
        uint32_t fcObj = 0;
        if (safemem::SafeRead<uint32_t>(fcWrap + offsets::kObjPtrTarget, fcObj) &&
            safemem::IsReadableRange(fcObj, 0xE0)) {
            st.freeCamPtr = fcObj;
            math3d::Mat4 fcMat{};
            ResolveObjectWorldMatrix(fcObj, fcMat, st.freeCamMatAddr);
        }
    }
    return st;
}

static bool ReadAliveObjectFromWrapper(
    uintptr_t wrapperAddr,
    uintptr_t& outObj,
    uint8_t& outFlags,
    math3d::Vec3& outPos,
    uintptr_t& outMatAddr,
    math3d::Mat4& outMat) {
    outObj = 0;
    outFlags = 0;
    outPos = {};
    outMatAddr = 0;
    outMat = {};

    uint32_t wrapper = 0;
    if (!safemem::SafeRead<uint32_t>(wrapperAddr, wrapper) || !safemem::IsReadableRange(wrapper, 0x08)) {
        return false;
    }
    uint32_t obj = 0;
    if (!safemem::SafeRead<uint32_t>(wrapper + offsets::kObjPtrTarget, obj) || !safemem::IsReadableRange(obj, 0xE0)) {
        return false;
    }
    outObj = obj;

    uint8_t fl = 0;
    if (!safemem::SafeRead<uint8_t>(obj + offsets::kObjectFlags, fl) || (fl & offsets::kObjectFlagDead) != 0) {
        outFlags = fl;
        return false;
    }
    outFlags = fl;

    uintptr_t rootObj = GetRootWorldObject(obj);
    if (!GameReader::ResolveObjectWorldMatrix(rootObj, outMat, outMatAddr)) {
        return false;
    }
    math3d::Vec3 pos{outMat.m[3][0], outMat.m[3][1], outMat.m[3][2]};
    if (!IsValidWorldPos(pos)) {
        return false;
    }
    outPos = pos;
    return true;
}

PlayerListResult GameReader::ReadPlayers(uintptr_t playerMgr, const math3d::Vec3& camPos) {
    PlayerListResult res{};
    if (!safemem::IsReadableRange(playerMgr, 0x20)) {
        if (++badMgrFrames_ > 60) {
            nameCache_.clear();
            badMgrFrames_ = 0;
        }
        return res;
    }

    uint32_t listHead = 0, playerCount = 0;
    if (!safemem::SafeRead<uint32_t>(playerMgr + offsets::kPlayerMgrListHead, listHead) ||
        !safemem::SafeRead<uint32_t>(playerMgr + offsets::kPlayerMgrCount, playerCount) ||
        !safemem::IsReadableRange(listHead, 0x10) || playerCount == 0 || playerCount > 64) {
        return res;
    }

    res.listHead = listHead;
    res.playerCount = playerCount;
    res.validList = true;
    badMgrFrames_ = 0;

    uint32_t curr = 0;
    if (!safemem::SafeRead<uint32_t>(listHead, curr)) {
        return res;
    }

    std::unordered_set<uint32_t> visitedNodes;
    std::unordered_set<uint32_t> visitedPlayers;
    std::unordered_set<int32_t> visitedIDs;

    for (uint32_t i = 0; i < playerCount && safemem::IsReadableRange(curr, 0x10) && curr != listHead && !visitedNodes.count(curr); ++i) {
        visitedNodes.insert(curr);

        uint32_t playerPtr = 0;
        if (safemem::SafeRead<uint32_t>(curr + offsets::kListNodePlayer, playerPtr) &&
            safemem::IsReadableRange(playerPtr, 0x120) &&
            !visitedPlayers.count(playerPtr)) {
            visitedPlayers.insert(playerPtr);

            int32_t pidVal = -1;
            if (!safemem::SafeRead<int32_t>(playerPtr + offsets::kPlayerID, pidVal) || pidVal < 0 || pidVal > 4096) {
                uint32_t next = 0;
                if (!safemem::SafeRead<uint32_t>(curr, next)) break;
                curr = next;
                continue;
            }
            if (visitedIDs.count(pidVal)) {
                uint32_t next = 0;
                if (!safemem::SafeRead<uint32_t>(curr, next)) break;
                curr = next;
                continue;
            }
            visitedIDs.insert(pidVal);

            const uint64_t cacheKey = (static_cast<uint64_t>(playerPtr) << 32) | static_cast<uint32_t>(pidVal);
            std::string name;
            auto itName = nameCache_.find(cacheKey);
            if (itName != nameCache_.end() && !itName->second.empty() && itName->second != "<unknown>") {
                name = itName->second;
            } else {
                name = ReadPlayerName(playerPtr);
                if (!name.empty() && name != "<unknown>") {
                    if (nameCache_.size() > 256) nameCache_.clear();
                    nameCache_[cacheKey] = name;
                }
            }

            uint32_t team = 0;
            safemem::SafeRead<uint32_t>(playerPtr + offsets::kPlayerTeam, team);

            uint8_t aliveD5 = 0;
            const bool hasD5 = safemem::SafeRead<uint8_t>(playerPtr + offsets::kPlayerAliveD5, aliveD5);

            float zoomFactor = 1.0f;
            float rawZoom = 1.0f;
            if (safemem::SafeRead<float>(playerPtr + offsets::kPlayerZoomFactor, rawZoom) &&
                std::isfinite(rawZoom) && rawZoom >= 0.05f && rawZoom <= 1.05f) {
                zoomFactor = rawZoom;
            }

            int32_t scoreVal = 0, killsVal = 0, deathsVal = 0;
            bool hasScore = false;
            uint32_t scorePtr = 0;
            if (safemem::SafeRead<uint32_t>(playerPtr + offsets::kPlayerScorePtr, scorePtr) &&
                safemem::IsReadableRange(scorePtr, 0x20)) {
                if (safemem::SafeRead<int32_t>(scorePtr + offsets::kScoreTotal, scoreVal) &&
                    safemem::SafeRead<int32_t>(scorePtr + offsets::kScoreDeaths, deathsVal) &&
                    safemem::SafeRead<int32_t>(scorePtr + offsets::kScoreKills, killsVal)) {
                    hasScore = true;
                }
            }

            // Read CViewMatrix (+0x84) for LookDir & EyePos
            math3d::Vec3 eyePos{}, lookDir{}, rawEyePos{}, rawLookDir{};
            bool hasPose = false, hasRawEye = false, hasRawLook = false;
            uint32_t vmPtr = 0;
            if (safemem::SafeRead<uint32_t>(playerPtr + offsets::kPlayerViewMatrix, vmPtr) &&
                safemem::IsReadableRange(vmPtr, 0x110)) {
                math3d::Vec3 ld{}, ep{};
                const bool okD = safemem::SafeRead<math3d::Vec3>(vmPtr + offsets::kViewMatLookDir, ld);
                const bool okE = safemem::SafeRead<math3d::Vec3>(vmPtr + offsets::kViewMatEyePos, ep);
                if (okE && math3d::IsValidVec3(ep)) {
                    rawEyePos = ep;
                    hasRawEye = true;
                }
                if (okD && math3d::IsValidVec3(ld)) {
                    rawLookDir = ld;
                    hasRawLook = true;
                }
                const float lookLen = math3d::Vec3Len(ld);
                if (okD && okE && math3d::IsValidVec3(ep) && math3d::IsValidVec3(ld) &&
                    !IsDefaultDeadPos(ep) && lookLen > 0.5f) {
                    eyePos = ep;
                    lookDir = math3d::Vec3Normalize(ld);
                    hasPose = true;
                }
            }

            // 1) Read CSoldier (CPlayer + 0x80 -> +0x04)
            uintptr_t soldierPtr = 0, soldierMatAddr = 0;
            uint8_t soldierFlags = 0;
            math3d::Vec3 soldierPos{};
            math3d::Mat4 soldierWorldMat{};
            const bool hasSoldier = ReadAliveObjectFromWrapper(
                playerPtr + offsets::kPlayerSoldierWrap, soldierPtr, soldierFlags, soldierPos, soldierMatAddr, soldierWorldMat);

            // 2) Read active controlled object via engine vtable CPlayer::getControlledObject() (vt[0x4C])
            //    with fallback to CPlayer + 0x88 -> +0x04
            uintptr_t activeRootObj = 0, pcoMatAddr = 0;
            math3d::Vec3 pcoPos{};
            math3d::Mat4 pcoWorldMat{};
            bool hasPco = false;

            uintptr_t vtPco = 0;
            if (safemem::SafeVCallPtr0(playerPtr, offsets::kVtPlayerGetPCO, vtPco) &&
                safemem::IsReadableRange(vtPco, 0xE0)) {
                uint8_t fl = 0;
                if (safemem::SafeRead<uint8_t>(vtPco + offsets::kObjectFlags, fl) && (fl & offsets::kObjectFlagDead) == 0) {
                    activeRootObj = GetRootWorldObject(vtPco);
                    if (ResolveObjectWorldMatrix(activeRootObj, pcoWorldMat, pcoMatAddr)) {
                        math3d::Vec3 cand{pcoWorldMat.m[3][0], pcoWorldMat.m[3][1], pcoWorldMat.m[3][2]};
                        if (IsValidWorldPos(cand)) {
                            pcoPos = cand;
                            hasPco = true;
                        }
                    }
                }
            }
            if (!hasPco) {
                uint8_t pcoFlags = 0;
                hasPco = ReadAliveObjectFromWrapper(
                    playerPtr + offsets::kPlayerControlWrap, activeRootObj, pcoFlags, pcoPos, pcoMatAddr, pcoWorldMat);
            }

            // Accurate InVehicle detection:
            // Either player has no foot soldier pawn (!hasSoldier && hasPco),
            // OR active root PCO from vt[0x4C] is a distinct root object from CSoldier!
            bool inVeh = false;
            if (hasPco && activeRootObj != 0) {
                if (!hasSoldier) {
                    inVeh = true;
                } else if (soldierPtr != 0 && GetRootWorldObject(soldierPtr) != activeRootObj) {
                    inVeh = true;
                }
            }

            math3d::Vec3 worldPos{};
            math3d::Vec3 bodyForward{};
            bool hasBodyForward = false;
            uintptr_t activeMatAddr = 0;
            bool hasWorldPos = false;
            const math3d::Mat4* activeWorldMat = nullptr;
            if (inVeh && hasPco) {
                worldPos = pcoPos;
                activeMatAddr = pcoMatAddr;
                activeWorldMat = &pcoWorldMat;
                hasWorldPos = true;
            } else if (hasSoldier) {
                worldPos = soldierPos;
                activeMatAddr = soldierMatAddr;
                activeWorldMat = &soldierWorldMat;
                hasWorldPos = true;
            } else if (hasPco) {
                worldPos = pcoPos;
                activeMatAddr = pcoMatAddr;
                activeWorldMat = &pcoWorldMat;
                hasWorldPos = true;
            }

            if (activeWorldMat) {
                const math3d::Vec3 rawFwd{activeWorldMat->m[2][0], activeWorldMat->m[2][1], activeWorldMat->m[2][2]};
                const float fLen = math3d::Vec3Len(rawFwd);
                if (math3d::IsValidVec3(rawFwd) && fLen > 0.5f && fLen < 1.5f) {
                    bodyForward = {rawFwd.x / fLen, rawFwd.y / fLen, rawFwd.z / fLen};
                    hasBodyForward = true;
                }
            }

            // In BattleRecorder demos, CViewMatrix (+0x84) often freezes on stale spawn coords/lookDir
            // for non-followed players while their CSoldier/PCO WorldMatrix stays live.
            // Reject stale CViewMatrix pose when EyePos drifts far from live WorldPos.
            if (hasPose && hasWorldPos) {
                const float maxEyeDrift = inVeh ? 12.0f : 4.5f;
                if (math3d::Vec3Dist(eyePos, worldPos) > maxEyeDrift) {
                    hasPose = false;
                    lookDir = {};
                }
            }

            bool isAlive = false;
            if (hasD5) {
                isAlive = (aliveD5 != 0) && (hasWorldPos || hasPose);
            } else {
                isAlive = hasWorldPos || hasPose;
            }

            // Verified in dump.txt: CSoldier WorldPos (+0xD0) is at torso/center height, NOT ground/feet!
            // Standing: EyePos.y - WorldPos.y ≈ +0.47m, foot bone B[10].y ≈ -1.00m.
            math3d::Vec3 feetPos{}, headPos{};
            if (hasWorldPos) {
                if (inVeh) {
                    feetPos = {worldPos.x, worldPos.y - 0.80f, worldPos.z};
                    headPos = {worldPos.x, worldPos.y + 1.50f, worldPos.z};
                } else {
                    feetPos = {worldPos.x, worldPos.y - 1.00f, worldPos.z};
                    headPos = {worldPos.x, worldPos.y + 0.62f, worldPos.z};
                    if (hasPose) {
                        const float dx = std::fabs(eyePos.x - worldPos.x);
                        const float dz = std::fabs(eyePos.z - worldPos.z);
                        const float dyFromFeet = eyePos.y - feetPos.y;
                        if (dx < 1.5f && dz < 1.5f && dyFromFeet >= 0.20f && dyFromFeet <= 1.90f) {
                            headPos = {worldPos.x, eyePos.y + 0.15f, worldPos.z};
                        }
                    }
                }
                if (!hasPose) {
                    eyePos = {headPos.x, headPos.y - 0.15f, headPos.z};
                }
            } else if (hasPose) {
                worldPos = {eyePos.x, eyePos.y - 0.47f, eyePos.z};
                feetPos = {eyePos.x, eyePos.y - 1.47f, eyePos.z};
                headPos = {eyePos.x, eyePos.y + 0.15f, eyePos.z};
                hasWorldPos = true;
            }

            float dist = 0.0f;
            if (isAlive && (hasWorldPos || hasPose)) {
                dist = math3d::Vec3Dist(worldPos, camPos);
            }

            PlayerInfo info{};
            info.addr = playerPtr;
            info.id = pidVal;
            info.name = std::move(name);
            info.team = team;
            info.isAlive = isAlive;
            info.inVehicle = inVeh;
            info.hasScore = hasScore;
            info.score = scoreVal;
            info.kills = killsVal;
            info.deaths = deathsVal;
            info.soldierPtr = soldierPtr;
            info.controlledPtr = activeRootObj;
            info.activeMatAddr = activeMatAddr;
            info.soldierFlags = soldierFlags;
            info.aliveD5 = aliveD5;
            info.worldPos = worldPos;
            info.hasWorldPos = hasWorldPos;
            info.feetPos = feetPos;
            info.headPos = headPos;
            info.eyePos = eyePos;
            info.lookDir = lookDir;
            info.bodyForward = bodyForward;
            info.hasBodyForward = hasBodyForward;
            info.rawEyePos = rawEyePos;
            info.rawLookDir = rawLookDir;
            info.hasRawEye = hasRawEye;
            info.hasRawLook = hasRawLook;
            info.hasPose = hasPose;
            info.distance = dist;
            info.zoomFactor = zoomFactor;

            // Populate live world-space skeleton & refine stance-accurate head/feet bounds when available
            if (info.isAlive && !info.inVehicle && hasSoldier && soldierPtr != 0) {
                if (ReadSoldierSkeleton(soldierPtr, soldierWorldMat, info) && !info.hasPose) {
                    info.eyePos = {info.headPos.x, info.headPos.y - 0.13f, info.headPos.z};
                }
            }

            res.allPlayers.push_back(std::move(info));
            if (res.allPlayers.back().isAlive) {
                res.alivePlayers.push_back(res.allPlayers.back());
            }
        }

        uint32_t next = 0;
        if (!safemem::SafeRead<uint32_t>(curr, next)) {
            break;
        }
        curr = next;
    }

    return res;
}

int32_t GameReader::DesiredDemoCamMode(int32_t currentMode, bool keepFreeCam, bool& outShouldWrite) {
    if (keepFreeCam) {
        if (currentMode != 0) {
            outShouldWrite = true;
            return 0;
        }
        outShouldWrite = false;
        return 0;
    }
    if (currentMode == 0) {
        outShouldWrite = true;
        return 1;
    }
    outShouldWrite = false;
    return currentMode;
}

float GameReader::StepPOVOffset(float cur, int dir) {
    if (dir > 0) {
        cur += (cur >= 1.0f - 1e-4f) ? 0.25f : 0.05f;
    } else if (dir < 0) {
        cur -= (cur > 1.0f + 1e-4f) ? 0.25f : 0.05f;
    }
    cur = math3d::ClampF32(cur, 0.0f, 4.0f);
    return std::round(cur * 100.0f) / 100.0f;
}

bool GameReader::SetDemoCameraMode(int32_t mode) {
    DemoState st = ReadDemoState();
    if (!st.demoActive || !safemem::IsWritableRange(st.replayCamPtr + offsets::kReplayCamMode, 4)) {
        return false;
    }
    return safemem::SafeWrite<int32_t>(st.replayCamPtr + offsets::kReplayCamMode, mode);
}

bool GameReader::SetDemoFollowPlayer(int32_t playerID, bool keepFreeCam) {
    DemoState st = ReadDemoState();
    if (!st.demoActive || !safemem::IsWritableRange(st.replayCamPtr + offsets::kReplayCamFollowedID, 12)) {
        return false;
    }
    if (!safemem::SafeWrite<int32_t>(st.replayCamPtr + offsets::kReplayCamFollowedID, playerID)) {
        return false;
    }
    bool writeMode = false;
    const int32_t nextMode = DesiredDemoCamMode(st.cameraMode, keepFreeCam, writeMode);
    if (writeMode) {
        return safemem::SafeWrite<int32_t>(st.replayCamPtr + offsets::kReplayCamMode, nextMode);
    }
    return true;
}

static uintptr_t ResolvePlaybackSpeedAddr(uintptr_t bf2142Base) {
    if (bf2142Base == 0) {
        return 0;
    }
    // Verified BF2142.exe v1.51:
    // TimeManager* = [BF2142.exe + 0x67D060] (0x00A7D060)
    // TimeManager + 0x08 = int32_t simulationRate percent (default 100 = 0x64 = 1.00x).
    // Used by Game::setSimulationRate (0x004B3B90), Game::getSimulationRate (0x004B3360),
    // and TimeManager::update (0x0065C150: scaledTicks = deltaTicks * simRatePct / 100).
    uintptr_t timeMgr = 0;
    if (!safemem::SafeRead<uintptr_t>(bf2142Base + offsets::kTimeManagerStatic, timeMgr) ||
        !safemem::IsReadableRange(timeMgr, 0x24)) {
        return 0;
    }
    return timeMgr + offsets::kTimeMgrSimRatePct;
}

static uintptr_t ResolveDemoControlInterface(uintptr_t bf2142Base) {
    if (bf2142Base == 0) {
        return 0;
    }
    // Verified BF2142.exe v1.51 (0x00402EA0):
    // Game* = [0x00A1B5D8]; Game->vt[0x0C](*(uint32_t*)0x00918C34) -> IDemoControl*
    uintptr_t gamePtr = 0;
    uint32_t iid = 0;
    uintptr_t vt = 0;
    uintptr_t fnQI = 0;
    if (!safemem::SafeRead<uintptr_t>(bf2142Base + offsets::kGameStatic, gamePtr) ||
        !safemem::IsReadableRange(gamePtr, 0x10) ||
        !safemem::SafeRead<uint32_t>(bf2142Base + offsets::kDemoControlIidAddr, iid) || iid == 0 ||
        !safemem::SafeRead<uintptr_t>(gamePtr, vt) ||
        !safemem::SafeRead<uintptr_t>(vt + 0x0C, fnQI) ||
        !safemem::IsExecutableAddr(fnQI)) {
        return 0;
    }
    using FnQueryIface = uintptr_t(__thiscall*)(void*, uint32_t);
    const uintptr_t ctrl = reinterpret_cast<FnQueryIface>(fnQI)(reinterpret_cast<void*>(gamePtr), iid);
    return safemem::IsReadableRange(ctrl, 0x10) ? ctrl : 0;
}

bool GameReader::ReadDemoPlaybackSpeed(float& outSpeed) const {
    const uintptr_t addr = ResolvePlaybackSpeedAddr(bf2142Base_);
    if (addr == 0) {
        return false;
    }
    int32_t pct = 100;
    if (!safemem::SafeRead<int32_t>(addr, pct) || pct < 1 || pct > 1000) {
        return false;
    }
    outSpeed = static_cast<float>(pct) / 100.0f;
    return true;
}

bool GameReader::SetDemoPlaybackSpeed(float speed) {
    if (!std::isfinite(speed)) {
        return false;
    }
    DemoState st = ReadDemoState();
    if (!st.demoActive && !st.demoPaused) {
        return false;
    }
    const uintptr_t addr = ResolvePlaybackSpeedAddr(bf2142Base_);
    if (addr == 0 || !safemem::IsWritableRange(addr, sizeof(int32_t))) {
        return false;
    }

    const float clamped = math3d::ClampF32(speed, 0.05f, 10.0f);
    const int32_t desiredPct = std::clamp(static_cast<int32_t>(std::lround(clamped * 100.0f)), 5, 1000);

    int32_t beforePct = 0;
    const bool hadBefore = safemem::SafeRead<int32_t>(addr, beforePct);
    const bool wrote = safemem::SafeWrite<int32_t>(addr, desiredPct);
    int32_t afterPct = 0;
    const bool readBack = wrote && safemem::SafeRead<int32_t>(addr, afterPct);
    const bool verified = readBack && (afterPct == desiredPct);

#ifndef DEMO_ONLY_BUILD
    lastSpeedWrite_.addr = addr;
    lastSpeedWrite_.beforePct = hadBefore ? beforePct : -1;
    lastSpeedWrite_.requestedPct = desiredPct;
    lastSpeedWrite_.afterPct = readBack ? afterPct : -1;
    lastSpeedWrite_.attempted = true;
    lastSpeedWrite_.verified = verified;
#else
    (void)hadBefore;
#endif

    if (verified) {
        playbackSpeedModified_ = true;
        return true;
    }
    return false;
}

void GameReader::RestoreDemoPlaybackSpeed() {
    if (!playbackSpeedModified_) {
        return;
    }
    const uintptr_t addr = ResolvePlaybackSpeedAddr(bf2142Base_);
    if (addr != 0 && safemem::IsWritableRange(addr, sizeof(int32_t))) {
        safemem::SafeWrite<int32_t>(addr, 100);
    }
    playbackSpeedModified_ = false;
}

bool GameReader::RestartDemoPlayback() {
    const uintptr_t ctrl = ResolveDemoControlInterface(bf2142Base_);
    if (ctrl == 0) {
        return false;
    }
    uintptr_t vt = 0, fnRestart = 0;
    if (!safemem::SafeRead<uintptr_t>(ctrl, vt) ||
        !safemem::SafeRead<uintptr_t>(vt + offsets::kVtDemoCtrlRestart, fnRestart) ||
        !safemem::IsExecutableAddr(fnRestart)) {
        return false;
    }
    using FnVoid0 = void(__thiscall*)(void*);
    reinterpret_cast<FnVoid0>(fnRestart)(reinterpret_cast<void*>(ctrl));
    return true;
}

bool GameReader::ToggleDemoPause() {
    const uintptr_t ctrl = ResolveDemoControlInterface(bf2142Base_);
    if (ctrl == 0) {
        return false;
    }
    uintptr_t vt = 0, fnToggle = 0;
    if (!safemem::SafeRead<uintptr_t>(ctrl, vt) ||
        !safemem::SafeRead<uintptr_t>(vt + offsets::kVtDemoCtrlTogglePse, fnToggle) ||
        !safemem::IsExecutableAddr(fnToggle)) {
        return false;
    }
    using FnVoid0 = void(__thiscall*)(void*);
    reinterpret_cast<FnVoid0>(fnToggle)(reinterpret_cast<void*>(ctrl));
    return true;
}

bool GameReader::ApplyFirstPersonPOV(const DemoState& st, uintptr_t activeCam, const PlayerInfo& target, float forwardOffset) {
    if (!st.demoActive || !safemem::IsWritableRange(st.replayCamPtr, 0x60)) {
        return false;
    }
    if (!target.isAlive || !target.hasPose) {
        return false;
    }

    const math3d::Vec3 fwd = math3d::Vec3Normalize(target.lookDir);
    if (fwd.x == 0.0f && fwd.y == 0.0f && fwd.z == 0.0f) {
        return false;
    }

    const math3d::Vec3 povPos{
        target.eyePos.x + fwd.x * forwardOffset,
        target.eyePos.y + fwd.y * forwardOffset,
        target.eyePos.z + fwd.z * forwardOffset
    };

    math3d::Mat4 worldMat{}, viewMat{};
    if (!math3d::BuildCameraMatrices(povPos, fwd, worldMat, viewMat)) {
        return false;
    }

    // Keep FollowedPlayerID pinned to target while keeping ReplayCamera in FreeCam (0)
    if (st.followedPlayerID != target.id) {
        safemem::SafeWrite<int32_t>(st.replayCamPtr + offsets::kReplayCamFollowedID, target.id);
    }
    if (st.cameraMode != 0) {
        if (!safemem::SafeWrite<int32_t>(st.replayCamPtr + offsets::kReplayCamMode, 0)) {
            return false;
        }
    }

    // 1) Update ReplayCamera's stored FreeCam matrix (+0x18)
    safemem::SafeWrite<math3d::Mat4>(st.replayCamPtr + offsets::kReplayCamMatrix, worldMat);

    // 2) Apply via engine's own MultiPlayerFreeCamera->setTransformation(&worldMat) (vt[0x80], verified at 0x005FA1C1)!
    //    This writes to the exact polymorphic transform address of MultiPlayerFreeCamera (never off-by-0x10!)
    //    and updates internal engine camera state cleanly on the render/game thread.
    bool appliedToFreeCam = false;
    if (st.freeCamPtr != 0) {
        appliedToFreeCam = safemem::SafeVCallVoidPtr1(st.freeCamPtr, offsets::kVtObjSetTransform, &worldMat);
        if (!appliedToFreeCam && st.freeCamMatAddr != 0) {
            appliedToFreeCam = safemem::SafeWrite<math3d::Mat4>(st.freeCamMatAddr, worldMat);
        }
    }

    // 3) Sync ActiveCamera (+0x40 WorldMat, +0x70 Pos, +0x80 ViewMat) for immediate frame consistency
    if (safemem::IsWritableRange(activeCam, 0x100)) {
        safemem::SafeWrite<math3d::Mat4>(activeCam + offsets::kCamWorldMat, worldMat);
        safemem::SafeWrite<math3d::Vec3>(activeCam + offsets::kCamPos, povPos);
        safemem::SafeWrite<math3d::Mat4>(activeCam + offsets::kCamViewMat, viewMat);
    }

    return appliedToFreeCam || (activeCam != 0);
}

bool GameReader::ApplyCameraZoomFOV(uintptr_t activeCam, float zoomFactor) {
    if (!safemem::IsWritableRange(activeCam, 0x180)) {
        return false;
    }
    lastActiveCam_ = activeCam;

    // Query engine default vFOV (1.1781 rad = 67.5 deg) cleanly via ActiveCamera::getDefaultFov()
    float defFov = 0.0f;
    if (safemem::SafeVCallFloat0(activeCam, offsets::kVtCamGetDefaultFov, defFov) &&
        std::isfinite(defFov) && defFov >= 0.70f && defFov <= 1.65f) {
        savedBaseFovRad_ = defFov;
    } else if (!povFovModified_) {
        float cur = 0.0f;
        if (safemem::SafeRead<float>(activeCam + offsets::kCamFovRad24, cur) &&
            std::isfinite(cur) && cur >= 0.85f && cur <= 1.55f) {
            savedBaseFovRad_ = cur;
        }
    }

    if (!std::isfinite(zoomFactor) || zoomFactor >= 0.98f || zoomFactor < 0.05f) {
        if (povFovModified_) {
            RestoreCameraDefaultFOV(activeCam);
        }
        return true;
    }

    const float desiredFov = math3d::ClampF32(savedBaseFovRad_ * zoomFactor, 0.14f, savedBaseFovRad_);
    float curFov = 0.0f;
    const bool hasCur = safemem::SafeRead<float>(activeCam + offsets::kCamFovRad24, curFov);
    if (!hasCur || std::fabs(curFov - desiredFov) > 1e-4f) {
        if (!safemem::SafeVCallVoidFloat1(activeCam, offsets::kVtCamSetFov, desiredFov)) {
            return false;
        }
        // Force immediate rebuild of ProjMatrix (+0x140) and ViewProjMatrix (+0x100)
        uintptr_t dummy = 0;
        safemem::SafeVCallPtr0(activeCam, offsets::kVtCamGetProjMat, dummy);
        safemem::SafeVCallPtr0(activeCam, offsets::kVtCamGetViewProjMat, dummy);
    }
    povFovModified_ = true;
    return true;
}

void GameReader::RestoreCameraDefaultFOV(uintptr_t activeCam) {
    if (!povFovModified_) {
        return;
    }
    uintptr_t cam = (activeCam != 0) ? activeCam : lastActiveCam_;
    if (cam == 0 && rendBase_ != 0) {
        uint32_t rend = 0;
        if (safemem::SafeRead<uint32_t>(rendBase_ + offsets::kRendererStatic, rend) &&
            safemem::IsReadableRange(rend, 0x100)) {
            uint32_t ac = 0;
            if (safemem::SafeRead<uint32_t>(rend + offsets::kRendererActiveCam, ac)) {
                cam = ac;
            }
        }
    }
    if (safemem::IsWritableRange(cam, 0x180)) {
        const float restoreFov = (std::isfinite(savedBaseFovRad_) && savedBaseFovRad_ >= 0.70f && savedBaseFovRad_ <= 1.65f)
                                     ? savedBaseFovRad_
                                     : offsets::kDefaultBaseFovRad;
        if (safemem::SafeVCallVoidFloat1(cam, offsets::kVtCamSetFov, restoreFov)) {
            uintptr_t dummy = 0;
            safemem::SafeVCallPtr0(cam, offsets::kVtCamGetProjMat, dummy);
            safemem::SafeVCallPtr0(cam, offsets::kVtCamGetViewProjMat, dummy);
        }
    }
    povFovModified_ = false;
}

} // namespace game

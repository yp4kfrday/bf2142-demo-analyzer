#include "raycast.h"

#include "game_state.h"
#include "safe_mem.h"

#include <windows.h>
#include <cmath>
#include <csetjmp>

namespace raycast {

namespace {

static_assert(sizeof(void*) == 4, "BF2142 raycast requires 32-bit x86");

// Verified BF2142.exe v1.51 ObjectManager native RayCast offsets (ImageBase 0x00400000):
// - Singleton:   [BF2142.exe + 0x685220] (0x00A85220, ObjectManager*, vtable 0x0099ABA8, size 0x168)
// - VTable slot: +0x68 (slot 26 -> 0x00700B80, ret 0x30, 12 stack args)
// - Sub-trees:   ObjectManager+0x10 (static buildings/walls/props), ObjectManager+0x08 (dynamic vehicles/objects)
// - Globals:     [BF2142.exe + 0x683E58] (0x00A83E58, Terrain*), [BF2142.exe + 0x607EFC] (0x00A07EFC, ray debug ptr)
constexpr uint32_t kRvaObjectManagerStatic = 0x685220;
constexpr uint32_t kRvaTerrainStatic       = 0x683E58;
constexpr uint32_t kRvaRayDebugFlagPtr     = 0x607EFC;
constexpr uint32_t kObjMgrDynamicTreeOff   = 0x08;
constexpr uint32_t kObjMgrStaticTreeOff    = 0x10;
constexpr size_t   kVtObjectMgrRayCast     = 0x68; // 0x00700B80

// Engine-compatible 5-slot IRayTest filter (matches BF2142.exe CRayTest vtable layout at 0x009993E0)
struct RawRayFilter {
    const void* const* vtable;
    uint32_t mask;
    uintptr_t ignoreA0;
    uintptr_t ignoreA1;
    uintptr_t ignoreB0;
    uintptr_t ignoreB1;
};

using FnObjectMgrRayCast = uint8_t(__thiscall*)(
    void* thisObjMgr,
    uintptr_t* outHitObj,
    math3d::Vec3* outHitPos,
    math3d::Vec3* outHitNormal,
    int32_t* outMaterial,
    const math3d::Vec3* startPos,
    const math3d::Vec3* rayDelta,
    void* rayTestFilter,
    uint32_t testDynamicObjs,
    uint32_t lodFlag,
    uint32_t testTerrain,
    uint32_t testWater,
    uint32_t includeUnregistered);

PVOID g_rayVehHandle = nullptr;
thread_local volatile bool g_inRaycastCall = false;
thread_local std::jmp_buf g_raycastJmpBuf;
bool g_raycastFaultDisabled = false;

LONG CALLBACK RaycastVehHandler(PEXCEPTION_POINTERS info) {
    if (!info || !info->ExceptionRecord) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (g_inRaycastCall) {
        const DWORD code = info->ExceptionRecord->ExceptionCode;
        if (code == EXCEPTION_ACCESS_VIOLATION ||
            code == EXCEPTION_IN_PAGE_ERROR ||
            code == EXCEPTION_ILLEGAL_INSTRUCTION ||
            code == EXCEPTION_INT_DIVIDE_BY_ZERO) {
            g_inRaycastCall = false;
            g_raycastFaultDisabled = true;
            const uintptr_t faultAddr = reinterpret_cast<uintptr_t>(info->ExceptionRecord->ExceptionAddress);
            safemem::LogCrash("RayCast: Recovered fault in ObjectManager::rayCast (disabling raycast)", faultAddr, code);
            std::longjmp(g_raycastJmpBuf, 1);
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

bool MatchesRawIgnored(const RawRayFilter* f, uintptr_t obj) {
    if (obj == 0) return false;
    return (obj == f->ignoreA0 || obj == f->ignoreA1 ||
            obj == f->ignoreB0 || obj == f->ignoreB1);
}

uint8_t __thiscall RayFilter_TestObject(RawRayFilter* self, uintptr_t obj) {
    if (!self || obj < safemem::kMinUserAddr || obj > safemem::kMaxUserAddr - 0x40) {
        return 0;
    }
    if (MatchesRawIgnored(self, obj)) {
        return 0;
    }

    // Check cached root pointer (+0x1C) and parent chain (+0x34), matching CObject::getRootParent (0x006F1D70)
    const uintptr_t cachedRoot = *reinterpret_cast<const uintptr_t*>(obj + game::offsets::kObjectCachedRoot1C);
    if (MatchesRawIgnored(self, cachedRoot)) {
        return 0;
    }

    uintptr_t cur = obj;
    for (int hop = 0; hop < 6; ++hop) {
        const uint8_t rootFlag = *reinterpret_cast<const uint8_t*>(cur + game::offsets::kObjectRootFlags17);
        if ((rootFlag & 0x01) != 0) {
            if (MatchesRawIgnored(self, cur)) return 0;
            break;
        }
        const uintptr_t parent = *reinterpret_cast<const uintptr_t*>(cur + game::offsets::kObjectParent34);
        if (parent < safemem::kMinUserAddr || parent > safemem::kMaxUserAddr - 0x40 || parent == cur) {
            break;
        }
        if (MatchesRawIgnored(self, parent)) {
            return 0;
        }
        cur = parent;
    }

    const uint32_t objFlags = *reinterpret_cast<const uint32_t*>(obj + game::offsets::kObjectFlags);
    return ((objFlags & self->mask) == self->mask) ? 1 : 0;
}

uint32_t __thiscall RayFilter_GetMask(RawRayFilter* self) {
    return self ? self->mask : kCollisionMaskSolid;
}

void __thiscall RayFilter_SetMask(RawRayFilter* self, uint32_t newMask) {
    if (self) {
        self->mask = newMask;
    }
}

uint8_t __thiscall RayFilter_TestMat1(RawRayFilter* /*self*/, int32_t /*mat*/) {
    return 1;
}

uint8_t __thiscall RayFilter_TestMat2(RawRayFilter* /*self*/, int32_t /*mat*/) {
    return 1;
}

const void* const kRayFilterVTable[5] = {
    reinterpret_cast<const void*>(&RayFilter_TestObject),
    reinterpret_cast<const void*>(&RayFilter_GetMask),
    reinterpret_cast<const void*>(&RayFilter_SetMask),
    reinterpret_cast<const void*>(&RayFilter_TestMat1),
    reinterpret_cast<const void*>(&RayFilter_TestMat2),
};

// Standalone C-frame guarded call (no C++ destructors on stack)
bool GuardedInvokeRayCast(
    const EngineContext* ctx,
    const math3d::Vec3* startPos,
    const math3d::Vec3* rayDelta,
    RawRayFilter* filter,
    uintptr_t* outHitObj,
    math3d::Vec3* outHitPos,
    math3d::Vec3* outHitNormal,
    int32_t* outMaterial,
    uint8_t* outHitBool) {
    *outHitObj = 0;
    *outHitPos = {0.0f, 0.0f, 0.0f};
    *outHitNormal = {0.0f, 0.0f, 0.0f};
    *outMaterial = 0;
    *outHitBool = 0;

    g_inRaycastCall = true;
    if (setjmp(g_raycastJmpBuf) != 0) {
        g_inRaycastCall = false;
        return false;
    }

    auto fn = reinterpret_cast<FnObjectMgrRayCast>(ctx->fnRayCast);
    *outHitBool = fn(
        ctx->objMgr,
        outHitObj,
        outHitPos,
        outHitNormal,
        outMaterial,
        startPos,
        rayDelta,
        filter,
        ctx->testDynamic,
        0,
        ctx->testTerrain,
        0, // testWater = false
        0  // includeUnregistered = false (avoids scratch heap alloc inside vt[0x134])
    );

    g_inRaycastCall = false;
    return true;
}

} // namespace

void InstallVehGuard() {
    if (!g_rayVehHandle) {
        g_rayVehHandle = AddVectoredExceptionHandler(1, RaycastVehHandler);
    }
}

void RemoveVehGuard() {
    if (g_rayVehHandle) {
        RemoveVectoredExceptionHandler(g_rayVehHandle);
        g_rayVehHandle = nullptr;
    }
}

bool IsDisabledByFault() {
    return g_raycastFaultDisabled;
}

bool ResolveContext(uintptr_t bf2142Base, EngineContext& outCtx) {
    outCtx = {};
    if (g_raycastFaultDisabled || bf2142Base == 0) {
        return false;
    }

    uintptr_t objMgr = 0;
    if (!safemem::SafeRead<uintptr_t>(bf2142Base + kRvaObjectManagerStatic, objMgr) ||
        objMgr == 0 || !safemem::IsReadableRange(objMgr, 0x168)) {
        return false;
    }

    uintptr_t vtbl = 0;
    uintptr_t fnAddr = 0;
    if (!safemem::SafeRead<uintptr_t>(objMgr, vtbl) ||
        !safemem::SafeRead<uintptr_t>(vtbl + kVtObjectMgrRayCast, fnAddr) ||
        !safemem::IsExecutableAddr(fnAddr)) {
        return false;
    }

    // 0x00700C21 dereferences [objMgr + 0x10] (static quadtree) without a null check
    uintptr_t staticTree = 0, staticTreeVtbl = 0;
    if (!safemem::SafeRead<uintptr_t>(objMgr + kObjMgrStaticTreeOff, staticTree) ||
        staticTree == 0 || !safemem::SafeRead<uintptr_t>(staticTree, staticTreeVtbl)) {
        return false;
    }

    // 0x00700CF7 dereferences [[base + 0x607EFC]]
    uintptr_t dbgPtr = 0, dbgVal = 0;
    if (!safemem::SafeRead<uintptr_t>(bf2142Base + kRvaRayDebugFlagPtr, dbgPtr) ||
        dbgPtr == 0 || !safemem::SafeRead<uintptr_t>(dbgPtr, dbgVal)) {
        return false;
    }

    // Optional dynamic quadtree ([objMgr + 0x08]: vehicles, movable props)
    uintptr_t dynTree = 0, dynTreeVtbl = 0;
    if (safemem::SafeRead<uintptr_t>(objMgr + kObjMgrDynamicTreeOff, dynTree) &&
        dynTree != 0 && safemem::SafeRead<uintptr_t>(dynTree, dynTreeVtbl)) {
        outCtx.testDynamic = 1;
    }

    // Optional Terrain singleton ([base + 0x683E58])
    uintptr_t terrainPtr = 0, terrainVtbl = 0;
    if (safemem::SafeRead<uintptr_t>(bf2142Base + kRvaTerrainStatic, terrainPtr) &&
        terrainPtr != 0 && safemem::SafeRead<uintptr_t>(terrainPtr, terrainVtbl)) {
        outCtx.testTerrain = 1;
    }

    outCtx.objMgr = reinterpret_cast<void*>(objMgr);
    outCtx.fnRayCast = reinterpret_cast<void*>(fnAddr);
    return true;
}

bool CastSegment(
    const EngineContext& ctx,
    const math3d::Vec3& startPos,
    const math3d::Vec3& rayDelta,
    const RayFilter& filter,
    RayHit& outHit) {
    outHit = {};
    if (!ctx.objMgr || !ctx.fnRayCast || g_raycastFaultDisabled) {
        return false;
    }

    RawRayFilter raw{};
    raw.vtable   = kRayFilterVTable;
    raw.mask     = filter.mask;
    raw.ignoreA0 = filter.ignoreA0;
    raw.ignoreA1 = filter.ignoreA1;
    raw.ignoreB0 = filter.ignoreB0;
    raw.ignoreB1 = filter.ignoreB1;

    uint8_t didHit = 0;
    if (!GuardedInvokeRayCast(&ctx, &startPos, &rayDelta, &raw,
                              &outHit.hitObj, &outHit.pos, &outHit.normal, &outHit.material, &didHit)) {
        return false;
    }

    outHit.hit = (didHit != 0);
    return true;
}

VisResult CheckLineOfSight(
    const EngineContext& ctx,
    const math3d::Vec3& startPos,
    const math3d::Vec3& endPos,
    const RayFilter& filter) {
    if (!ctx.objMgr || !ctx.fnRayCast || g_raycastFaultDisabled) {
        return VisResult::Unknown;
    }
    if (!math3d::IsValidVec3(startPos) || !math3d::IsValidVec3(endPos)) {
        return VisResult::Unknown;
    }

    const float dx = endPos.x - startPos.x;
    const float dy = endPos.y - startPos.y;
    const float dz = endPos.z - startPos.z;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!std::isfinite(dist)) {
        return VisResult::Unknown;
    }
    if (dist < 0.35f) {
        return VisResult::Visible;
    }

    // Stop slightly short of the exact endpoint so targets hugging a wall/floor don't false-occlude
    const float castLen = dist - 0.15f;
    const float scale = castLen / dist;
    const math3d::Vec3 delta{dx * scale, dy * scale, dz * scale};

    RayHit hit{};
    if (!CastSegment(ctx, startPos, delta, filter, hit)) {
        return VisResult::Unknown;
    }
    if (!hit.hit) {
        return VisResult::Visible;
    }
    if (MatchesIgnored(filter, hit.hitObj)) {
        return VisResult::Visible;
    }
    if (math3d::IsValidVec3(hit.pos)) {
        const float hitDist = math3d::Vec3Dist(startPos, hit.pos);
        if (std::isfinite(hitDist) && hitDist >= dist - 0.25f) {
            return VisResult::Visible;
        }
    }
    return VisResult::Occluded;
}

bool MatchesIgnored(const RayFilter& filter, uintptr_t obj) {
    if (obj == 0) return false;
    return (obj == filter.ignoreA0 || obj == filter.ignoreA1 ||
            obj == filter.ignoreB0 || obj == filter.ignoreB1);
}

} // namespace raycast

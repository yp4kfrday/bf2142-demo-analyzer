#pragma once

#include "math3d.h"
#include <cstdint>

namespace raycast {

constexpr uint32_t kCollisionMaskSolid = 0x100; // CObject+0x14 HasCollision / solid physics flag

struct RayFilter {
    uint32_t mask = kCollisionMaskSolid;
    uintptr_t ignoreA0 = 0; // e.g., local soldierPtr
    uintptr_t ignoreA1 = 0; // e.g., local controlledPtr
    uintptr_t ignoreB0 = 0; // e.g., target soldierPtr
    uintptr_t ignoreB1 = 0; // e.g., target controlledPtr
};

struct RayHit {
    bool hit = false;
    uintptr_t hitObj = 0;
    math3d::Vec3 pos{};
    math3d::Vec3 normal{};
    int32_t material = 0;
};

struct EngineContext {
    void* objMgr = nullptr;
    void* fnRayCast = nullptr;
    uint32_t testDynamic = 0;
    uint32_t testTerrain = 0;
};

enum class VisResult : uint8_t {
    Unknown = 0,
    Visible = 1,
    Occluded = 2
};

// Installs/removes a priority-1 Vectored Exception Handler guarding native ObjectManager::intersect calls.
void InstallVehGuard();
void RemoveVehGuard();
bool IsDisabledByFault();

// Validates BF2142.exe ObjectManager, vtable, quadtrees, and Terrain singletons for safe raycasting.
// Must be called from the main game/render thread.
bool ResolveContext(uintptr_t bf2142Base, EngineContext& outCtx);

// Casts a ray from `startPos` along `rayDelta` (displacement vector, NOT endPos).
// Returns true if the native engine call succeeded (check `outHit.hit` for collision).
bool CastSegment(
    const EngineContext& ctx,
    const math3d::Vec3& startPos,
    const math3d::Vec3& rayDelta,
    const RayFilter& filter,
    RayHit& outHit);

// Casts a Line-of-Sight ray from `startPos` to `endPos` (ignoring objects in `filter`).
// Returns Visible if unobstructed, Occluded if blocked by solid geometry/terrain, or Unknown on error.
VisResult CheckLineOfSight(
    const EngineContext& ctx,
    const math3d::Vec3& startPos,
    const math3d::Vec3& endPos,
    const RayFilter& filter);

// Returns true if `obj` matches any non-zero ignore pointer in `filter`.
bool MatchesIgnored(const RayFilter& filter, uintptr_t obj);

} // namespace raycast

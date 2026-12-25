#pragma once

#include "math3d.h"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace game {

// BF2142 v1.51 verified static module offsets & struct offsets
namespace offsets {
    // Module RVAs
    constexpr uint32_t kGameStatic          = 0x61B5D8; // BF2142.exe -> 0x00A1B5D8 (Game*)
    constexpr uint32_t kMainMenuStatic      = 0x60F7A8; // BF2142.exe -> 0x00A0F7A8 (MainMenu* != 0 when main/frontend menu active, verified at 0x0040C168 / 0x0040C20B)
    constexpr uint32_t kBF2MenuStatic       = 0x72D148; // BF2142.exe -> 0x00B2D148 (BF2Menu*, verified at 0x0040C214 / 0x0040D3AC)
    constexpr uint32_t kBF2MenuActiveFlag   = 0x4E;     // BF2Menu + 0x4E = uint8 isMenuActive() (vt[+0x154] at 0x007524D0)
    constexpr uint32_t kBF2MenuState270     = 0x270;    // BF2Menu + 0x270 = int32 menu state (vt[+0x228] at 0x004C2DB0)
    constexpr uint32_t kTimeManagerStatic   = 0x67D060; // BF2142.exe -> 0x00A7D060 (TimeManager* / SystemTimer*)
    constexpr uint32_t kTimeMgrSimRatePct   = 0x08;     // TimeManager + 0x08 = int32 simulationRate percent (100 = 1.00x, 5..1000, verified at 0x004B3B90 / 0x0065C150)
    constexpr uint32_t kDemoControlIidAddr  = 0x518C34; // BF2142.exe -> 0x00918C34 (IID_IDemoControl for Game->vt[0x0C])
    constexpr uint32_t kClassManagerStatic  = 0x67D068; // BF2142.exe -> 0x00A7D068
    constexpr uint32_t kPlayerManagerStatic = 0x685228; // BF2142.exe -> 0x00A85228
    constexpr uint32_t kBoneNameTableVecBeg = 0x7639D8; // BF2142.exe -> 0x00B639D8 (std::vector<std::string>::begin, stride 0x1C)
    constexpr uint32_t kBoneNameTableVecEnd = 0x7639DC; // BF2142.exe -> 0x00B639DC (std::vector<std::string>::end)
    constexpr uint32_t kRendererStatic      = 0x1F8E58; // RendDX9.dll -> 0x101F8E58

    // Game -> DemoRecorder -> ReplayCamera
    constexpr uint32_t kGameDemoRecorder    = 0x140; // Game + 0x140 = DemoRecorder*
    constexpr uint32_t kDemoRecActiveFlag   = 0xCC;  // uint32 != 0 when demo active
    constexpr uint32_t kDemoRecStoppedFlag  = 0xD5;  // uint8 == 0 when playing/running
    constexpr uint32_t kDemoRecReplayCam    = 0xF0;  // DemoRecorder + 0xF0 = ReplayCamera*
    constexpr uint32_t kReplayCamFollowedID = 0x08;  // int32 CPlayer+0xB8 ID (-1 = none)
    constexpr uint32_t kReplayCamFreeCamPtr = 0x0C;  // ObjPtr<MultiPlayerFreeCamera>* -> +0x04
    constexpr uint32_t kReplayCamMode       = 0x10;  // int32: 0 = FreeCam, 1 = FollowPlayer
    constexpr uint32_t kReplayCamMatrix     = 0x18;  // Mat4 stored FreeCam matrix
    constexpr size_t   kVtDemoCtrlRestart   = 0x48;  // void IDemoControl::restartDemo() (verified at 0x004249DF)
    constexpr size_t   kVtDemoCtrlTogglePse = 0x5C;  // void IDemoControl::toggleDemoPauseOrPlay() (verified at 0x00424BA5)

    // CRenderer & ActiveCamera (RendDX9.dll)
    constexpr uint32_t kRendererActiveCam   = 0xF8;
    constexpr uint32_t kCamVpWidth          = 0x10;
    constexpr uint32_t kCamVpHeight         = 0x14;
    constexpr uint32_t kCamFov1C            = 0x1C;
    constexpr uint32_t kCamFovRad24         = 0x24;
    constexpr uint32_t kCamAspect34         = 0x34;
    constexpr uint32_t kCamWorldMat         = 0x40;
    constexpr uint32_t kCamPos              = 0x70;
    constexpr uint32_t kCamViewMat          = 0x80;
    constexpr uint32_t kCamProjMat          = 0x140;
    constexpr size_t   kVtCamSetFov         = 0x20; // void ActiveCamera::setFov(float fovRadians) (0x10066B30)
    constexpr size_t   kVtCamGetDefaultFov  = 0x28; // float ActiveCamera::getDefaultFov() (0x10066C20 -> 1.1781f)
    constexpr size_t   kVtCamGetProjMat     = 0x70; // const Mat4* ActiveCamera::getProjectionMatrix() (rebuilds +0x140)
    constexpr size_t   kVtCamGetViewProjMat = 0x74; // const Mat4* ActiveCamera::getViewProjMatrix() (rebuilds +0x100)
    constexpr float    kDefaultBaseFovRad   = 1.17809725f; // 67.50 deg (3*pi/8)

    // ClassManager std::map
    constexpr uint32_t kClassMgrHead        = 0x34;
    constexpr uint32_t kClassMgrSize        = 0x38;
    constexpr uint32_t kMapRoot             = 0x04;
    constexpr uint32_t kMapLeft             = 0x00;
    constexpr uint32_t kMapRight            = 0x08;
    constexpr uint32_t kMapKeyA             = 0x0C;
    constexpr uint32_t kMapKeyB             = 0x10;
    constexpr uint32_t kMapValPtr           = 0x28;

    // PlayerManager std::list
    constexpr uint32_t kPlayerMgrListHead   = 0x10;
    constexpr uint32_t kPlayerMgrCount      = 0x14;
    constexpr uint32_t kListNodePlayer      = 0x08;

    // CPlayer
    constexpr uint32_t kPlayerNameA         = 0x60;
    constexpr uint32_t kPlayerNameB         = 0x64;
    constexpr uint32_t kPlayerSoldierWrap   = 0x80; // ObjPtr<CSoldier>* -> +0x04
    constexpr uint32_t kPlayerViewMatrix    = 0x84; // CViewMatrix*
    constexpr uint32_t kPlayerControlWrap   = 0x88; // ObjPtr<PCO>* -> +0x04
    constexpr uint32_t kPlayerID            = 0xB8; // int32 persistent ID
    constexpr uint32_t kPlayerZoomFactor    = 0xC0; // float zoomFactor (1.0 hipfire, < 0.95 ADS/scoped)
    constexpr uint32_t kPlayerAliveD5       = 0xD5; // uint8 alive flag
    constexpr uint32_t kPlayerTeam          = 0xD8; // uint32 team (1 or 2)
    constexpr uint32_t kPlayerScorePtr      = 0x100;
    constexpr uint32_t kPlayerAlive10C      = 0x10C;

    // CPlayer & CObject virtual table byte offsets (verified from BF2142.exe 0x005F8F77..0x005FA1C1)
    constexpr size_t   kVtPlayerGetPCO      = 0x4C; // CObject* CPlayer::getControlledObject()
    constexpr size_t   kVtPlayerIsAlive     = 0x74; // bool CPlayer::isAlive()
    constexpr size_t   kVtObjGetTransform   = 0x78; // const Mat4* CObject::getTransformation()
    constexpr size_t   kVtObjSetTransform   = 0x80; // void CObject::setTransformation(const Mat4*)

    // CObject
    constexpr uint32_t kObjPtrTarget        = 0x04;
    constexpr uint32_t kObjectFlags         = 0x14;
    constexpr uint8_t  kObjectFlagDead      = 0x20;
    constexpr uint32_t kObjectRootFlags17   = 0x17; // bit 0x01 == isRootObject
    constexpr uint32_t kObjectCachedRoot1C  = 0x1C;
    constexpr uint32_t kObjectParent34      = 0x34;
    constexpr uint32_t kObjectWorldMat88    = 0x88; // Standard CObject m_transform
    constexpr uint32_t kObjectWorldMat98    = 0x98; // Shifted subclass candidate
    constexpr uint32_t kObjectWorldMatA0    = 0xA0; // Verified BF2142 CSoldier/FreeCam m_transform (+0xA0..+0xDF, Pos at +0xD0)

    // CSoldier SkeletonComponent (verified live in dump.txt & BF2142.exe 0x008B8E18..0x008B91B8)
    constexpr uint32_t kSoldierSkeletonComp = 0x2C8; // CSoldier + 0x2C8 -> SkeletonComp*
    constexpr uint32_t kSkelBoneInfosPtr    = 0x08;  // BoneInfo* array (stride 0x24)
    constexpr uint32_t kSkelBoneMatsPtr     = 0x10;  // Local-space Mat4* array (stride 0x40)
    constexpr uint32_t kSkelBoneCount       = 0x14;  // int32_t bone count (80)
    constexpr uint32_t kBoneInfoStride      = 0x24;  // 36 bytes per BoneInfo
    constexpr uint32_t kBoneInfoNameId      = 0x04;  // uint16_t nameId into BoneNameTable
    constexpr uint32_t kBoneInfoParentIdx   = 0x06;  // int16_t parentBoneIndex (-1 = root)
    constexpr uint32_t kBoneNameStdStrSize  = 0x1C;  // 28-byte MSVC std::string stride

    // PlayerScore
    constexpr uint32_t kScoreTotal          = 0x00;
    constexpr uint32_t kScoreDeaths         = 0x10;
    constexpr uint32_t kScoreKills          = 0x14;

    // CViewMatrix (+0x84)
    constexpr uint32_t kViewMatLookDir      = 0xE8;
    constexpr uint32_t kViewMatEyePos       = 0xF8;
}

struct DemoState {
    uintptr_t gamePtr = 0;
    uintptr_t demoRecorderPtr = 0;
    uintptr_t replayCamPtr = 0;
    uintptr_t freeCamPtr = 0;
    uintptr_t freeCamMatAddr = 0; // Verified via FreeCam->vt[0x78]() or +0x88/+0x98
    uintptr_t timeMgrPtr = 0;
    uintptr_t simRateAddr = 0;
    int32_t simRatePct = 100;
    uintptr_t mainMenuPtr = 0;
    uintptr_t bf2MenuPtr = 0;
    bool bf2MenuActive = false;
    int32_t bf2MenuState = 0;
    bool inMenu = false;
    bool demoActive = false;
    bool demoPaused = false;
    float playbackSpeed = 1.0f;
    bool hasPlaybackSpeed = false;
    int32_t cameraMode = 0;
    int32_t followedPlayerID = -1;
};

#ifndef DEMO_ONLY_BUILD
struct SpeedWriteDiag {
    uintptr_t addr = 0;
    int32_t beforePct = 0;
    int32_t requestedPct = 0;
    int32_t afterPct = 0;
    bool attempted = false;
    bool verified = false;
};
#endif

struct BoneSegment {
    math3d::Vec3 a{};
    math3d::Vec3 b{};
};

#ifndef DEMO_ONLY_BUILD
struct BoneDiagEntry {
    int index = 0;
    int16_t parentIdx = -1;
    int16_t effectiveParent = -1;
    bool isCore = false;
    std::string name;
    math3d::Vec3 localPos{};
};
#endif

struct PlayerInfo {
    uintptr_t addr = 0;
    int32_t id = -1;
    std::string name;
    uint32_t team = 0;
    bool isAlive = false;
    bool inVehicle = false;
    bool hasScore = false;
    int32_t score = 0;
    int32_t kills = 0;
    int32_t deaths = 0;

    uintptr_t soldierPtr = 0;
    uintptr_t controlledPtr = 0; // Active root PCO (vehicle or soldier)
    uintptr_t activeMatAddr = 0; // Verified Mat4* address used for worldPos
    uint8_t soldierFlags = 0;
    uint8_t aliveD5 = 0;

    math3d::Vec3 worldPos{};     // Note: CSoldier+0xD0 is torso/center height (~1.00m above feet)
    bool hasWorldPos = false;
    math3d::Vec3 feetPos{};
    math3d::Vec3 headPos{};
    math3d::Vec3 eyePos{};
    math3d::Vec3 lookDir{};
    math3d::Vec3 bodyForward{};  // Live world-space forward vector from CSoldier/PCO WorldMatrix row 2
    bool hasBodyForward = false;
    math3d::Vec3 rawEyePos{};
    math3d::Vec3 rawLookDir{};
    bool hasRawEye = false;
    bool hasRawLook = false;
    bool hasPose = false;
    float distance = 0.0f;
    float zoomFactor = 1.0f; // 1.0 hipfire, < 0.95 ADS/scoped (mag = 1 / zoomFactor)

    // Live world-space skeleton data (when CSoldier+0x2C8 skeleton is active)
    bool hasSkeleton = false;
    bool hasSkelHead = false;
    math3d::Vec3 skelHeadPos{};
    std::vector<BoneSegment> skelSegments;
    std::vector<math3d::Vec3> skelPoints;
};

struct PlayerListResult {
    uintptr_t listHead = 0;
    uint32_t playerCount = 0;
    bool validList = false;
    std::vector<PlayerInfo> allPlayers;
    std::vector<PlayerInfo> alivePlayers;
};

class GameReader {
public:
    bool RefreshModules();

    uintptr_t BF2142Base() const { return bf2142Base_; }
    uintptr_t RendDX9Base() const { return rendBase_; }

    void ResolveManagers(uintptr_t& outClassMgr, uintptr_t& outPlayerMgr, uintptr_t& outRenderer);
    uintptr_t ReadCamera(uintptr_t renderer, math3d::CameraData& outCam);
    DemoState ReadDemoState();
    PlayerListResult ReadPlayers(uintptr_t playerMgr, const math3d::Vec3& camPos);

    bool SetDemoCameraMode(int32_t mode);
    bool SetDemoFollowPlayer(int32_t playerID, bool keepFreeCam);
    bool ReadDemoPlaybackSpeed(float& outSpeed) const;
    bool SetDemoPlaybackSpeed(float speed);
    void RestoreDemoPlaybackSpeed();
    bool RestartDemoPlayback();
    bool ToggleDemoPause();
    bool ApplyFirstPersonPOV(const DemoState& st, uintptr_t activeCam, const PlayerInfo& target, float forwardOffset);
    bool ApplyCameraZoomFOV(uintptr_t activeCam, float zoomFactor);
    void RestoreCameraDefaultFOV(uintptr_t activeCam = 0);

    static int32_t DesiredDemoCamMode(int32_t currentMode, bool keepFreeCam, bool& outShouldWrite);
    static float StepPOVOffset(float cur, int dir);

    // Resolves the true Mat4* for any CObject* (uses vt[0x78] getTransformation, with validated +0xA0/+0x88/+0x98 fallback).
    static bool ResolveObjectWorldMatrix(uintptr_t objAddr, math3d::Mat4& outMat, uintptr_t& outMatAddr);

#ifndef DEMO_ONLY_BUILD
    // Inspects a soldier's full bone table (names, parents, local coords) for F10/F2 dump.txt diagnostics.
    bool InspectSoldierBones(uintptr_t soldierPtr, std::vector<BoneDiagEntry>& outEntries);
    const SpeedWriteDiag& LastSpeedWrite() const { return lastSpeedWrite_; }
#endif

private:
    struct CachedSkelTopology {
        int32_t boneCount = 0;
        bool hasNames = false;
        int headBoneIdx = -1;
        int neckBoneIdx = -1;
        std::vector<int16_t> rawParent;
        std::vector<int16_t> effectiveParent;
        std::vector<uint8_t> isCore;
        std::vector<std::string> names;
    };

    const CachedSkelTopology* GetOrBuildSkeletonTopology(uintptr_t boneInfosPtr, int32_t boneCount);
    bool ReadSoldierSkeleton(uintptr_t soldierPtr, const math3d::Mat4& soldierWorldMat, PlayerInfo& ioInfo);

    uintptr_t bf2142Base_ = 0;
    uintptr_t rendBase_ = 0;
    std::unordered_map<uint64_t, std::string> nameCache_;
    std::unordered_map<uintptr_t, CachedSkelTopology> skelTopoCache_;
    int badMgrFrames_ = 0;
    bool povFovModified_ = false;
    bool playbackSpeedModified_ = false;
    float savedBaseFovRad_ = offsets::kDefaultBaseFovRad;
    uintptr_t lastActiveCam_ = 0;
#ifndef DEMO_ONLY_BUILD
    SpeedWriteDiag lastSpeedWrite_{};
#endif
};

} // namespace game

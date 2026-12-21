#pragma once

#include <cmath>
#include <cstdint>

namespace math3d {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

// DirectX 9 / Refractor 2 row-major 4x4 matrix:
// Row 0 (m[0][0..3]): Right   (rx, ry, rz, 0)
// Row 1 (m[1][0..3]): Up      (ux, uy, uz, 0)
// Row 2 (m[2][0..3]): Forward (fx, fy, fz, 0)
// Row 3 (m[3][0..3]): Pos     (px, py, pz, 1)  <-- flat indices [12, 13, 14, 15]
struct Mat4 {
    float m[4][4] = {};
};

struct CameraData {
    Vec3 pos{};
    Mat4 viewMatrix{};
    Mat4 projMatrix{};
    bool hasValidProj = false;
    float vpWidth = 0.0f;
    float vpHeight = 0.0f;
    float fovRad1C = 0.0f;
    float fovRad24 = 0.0f;
    float aspect34 = 0.0f;

    Vec3 WorldToView(const Vec3& p) const;
    float GetVerticalFovDeg() const;
    bool ViewToScreen(const Vec3& v, float screenW, float screenH, float fovScale, Vec2& outScreen) const;
    bool WorldToScreen(const Vec3& p, float screenW, float screenH, float fovScale, Vec2& outScreen) const;
    bool ProjectLine3D(const Vec3& p1, const Vec3& p2, float screenW, float screenH, float fovScale, Vec2& outS1, Vec2& outS2) const;
};

bool IsFinite(float v);
bool IsValidVec3(const Vec3& v);
bool IsValidMat4(const Mat4& mat);
bool IsValidProjMat4(const Mat4& mat);

// Verifies whether a 4x4 matrix looks like a genuine Refractor 2 rigid-body WorldMatrix
// (orthonormal 3x3 basis, m[0..2][3] ~ 0, m[3][3] ~ 1, and finite non-dead translation).
bool IsPlausibleRigidWorldMat(const Mat4& mat);

float ClampF32(float v, float lo, float hi);
float Vec3Len(const Vec3& v);
float Vec3Dist(const Vec3& a, const Vec3& b);
Vec3 Vec3Normalize(const Vec3& v);
Vec3 Vec3Cross(const Vec3& a, const Vec3& b);
float Vec3Dot(const Vec3& a, const Vec3& b);
float AngleBetweenDeg(const Vec3& a, const Vec3& b);

// Builds left-handed DirectX 9 row-major WorldMatrix (translation in m[3][0..2])
// and its orthonormal inverse ViewMatrix from camera world position and look direction.
bool BuildCameraMatrices(const Vec3& pos, const Vec3& lookDir, Mat4& outWorld, Mat4& outView);

} // namespace math3d

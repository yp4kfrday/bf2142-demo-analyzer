#include "math3d.h"

#include <algorithm>

namespace math3d {

namespace {
constexpr float kPi = 3.14159265358979323846f;
}

bool IsFinite(float v) {
    return std::isfinite(v);
}

bool IsValidVec3(const Vec3& v) {
    if (!IsFinite(v.x) || !IsFinite(v.y) || !IsFinite(v.z)) {
        return false;
    }
    if (std::fabs(v.x) > 50000.0f || std::fabs(v.y) > 50000.0f || std::fabs(v.z) > 50000.0f) {
        return false;
    }
    return true;
}

bool IsValidMat4(const Mat4& mat) {
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            if (!IsFinite(mat.m[r][c])) {
                return false;
            }
        }
    }
    return true;
}

bool IsValidProjMat4(const Mat4& mat) {
    if (!IsValidMat4(mat)) {
        return false;
    }
    if (std::fabs(mat.m[0][0]) <= 0.05f || std::fabs(mat.m[1][1]) <= 0.05f) {
        return false;
    }
    if (mat.m[0][0] == 1.0f && mat.m[1][1] == 1.0f && mat.m[2][2] == 1.0f) {
        return false;
    }
    return true;
}

bool IsPlausibleRigidWorldMat(const Mat4& mat) {
    if (!IsValidMat4(mat)) {
        return false;
    }
    // Homogeneous column 3 must be (0, 0, 0, 1)
    if (std::fabs(mat.m[0][3]) > 0.05f ||
        std::fabs(mat.m[1][3]) > 0.05f ||
        std::fabs(mat.m[2][3]) > 0.05f ||
        std::fabs(mat.m[3][3] - 1.0f) > 0.05f) {
        return false;
    }
    // Rotation rows 0..2 should have roughly unit norm (allow slight scale 0.5..2.0)
    for (int r = 0; r < 3; ++r) {
        float lenSq = mat.m[r][0] * mat.m[r][0] + mat.m[r][1] * mat.m[r][1] + mat.m[r][2] * mat.m[r][2];
        if (lenSq < 0.25f || lenSq > 4.0f) {
            return false;
        }
    }
    Vec3 pos{mat.m[3][0], mat.m[3][1], mat.m[3][2]};
    return IsValidVec3(pos);
}

float ClampF32(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

float Vec3Len(const Vec3& v) {
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

float Vec3Dist(const Vec3& a, const Vec3& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

Vec3 Vec3Normalize(const Vec3& v) {
    const float len = Vec3Len(v);
    if (len < 1e-6f) {
        return {};
    }
    const float inv = 1.0f / len;
    return {v.x * inv, v.y * inv, v.z * inv};
}

Vec3 Vec3Cross(const Vec3& a, const Vec3& b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

float Vec3Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float AngleBetweenDeg(const Vec3& a, const Vec3& b) {
    const float len1Sq = Vec3Dot(a, a);
    const float len2Sq = Vec3Dot(b, b);
    if (len1Sq < 1e-8f || len2Sq < 1e-8f) {
        return 180.0f;
    }
    float d = Vec3Dot(a, b) / (std::sqrt(len1Sq) * std::sqrt(len2Sq));
    d = ClampF32(d, -1.0f, 1.0f);
    return std::acos(d) * (180.0f / kPi);
}

bool BuildCameraMatrices(const Vec3& pos, const Vec3& lookDir, Mat4& outWorld, Mat4& outView) {
    if (!IsValidVec3(pos) || !IsValidVec3(lookDir)) {
        return false;
    }
    const Vec3 fwd = Vec3Normalize(lookDir);
    if (fwd.x == 0.0f && fwd.y == 0.0f && fwd.z == 0.0f) {
        return false;
    }

    Vec3 upRef{0.0f, 1.0f, 0.0f};
    if (std::fabs(fwd.y) > 0.99f) {
        upRef = {0.0f, 0.0f, 1.0f};
    }
    const Vec3 right = Vec3Normalize(Vec3Cross(upRef, fwd));
    if (right.x == 0.0f && right.y == 0.0f && right.z == 0.0f) {
        return false;
    }
    const Vec3 up = Vec3Normalize(Vec3Cross(fwd, right));

    outWorld = Mat4{};
    outWorld.m[0][0] = right.x; outWorld.m[0][1] = right.y; outWorld.m[0][2] = right.z; outWorld.m[0][3] = 0.0f;
    outWorld.m[1][0] = up.x;    outWorld.m[1][1] = up.y;    outWorld.m[1][2] = up.z;    outWorld.m[1][3] = 0.0f;
    outWorld.m[2][0] = fwd.x;   outWorld.m[2][1] = fwd.y;   outWorld.m[2][2] = fwd.z;   outWorld.m[2][3] = 0.0f;
    outWorld.m[3][0] = pos.x;   outWorld.m[3][1] = pos.y;   outWorld.m[3][2] = pos.z;   outWorld.m[3][3] = 1.0f;

    const float tx = -Vec3Dot(pos, right);
    const float ty = -Vec3Dot(pos, up);
    const float tz = -Vec3Dot(pos, fwd);

    outView = Mat4{};
    outView.m[0][0] = right.x; outView.m[0][1] = up.x; outView.m[0][2] = fwd.x; outView.m[0][3] = 0.0f;
    outView.m[1][0] = right.y; outView.m[1][1] = up.y; outView.m[1][2] = fwd.y; outView.m[1][3] = 0.0f;
    outView.m[2][0] = right.z; outView.m[2][1] = up.z; outView.m[2][2] = fwd.z; outView.m[2][3] = 0.0f;
    outView.m[3][0] = tx;      outView.m[3][1] = ty;   outView.m[3][2] = tz;    outView.m[3][3] = 1.0f;
    return true;
}

Vec3 CameraData::WorldToView(const Vec3& p) const {
    return {
        p.x * viewMatrix.m[0][0] + p.y * viewMatrix.m[1][0] + p.z * viewMatrix.m[2][0] + viewMatrix.m[3][0],
        p.x * viewMatrix.m[0][1] + p.y * viewMatrix.m[1][1] + p.z * viewMatrix.m[2][1] + viewMatrix.m[3][1],
        p.x * viewMatrix.m[0][2] + p.y * viewMatrix.m[1][2] + p.z * viewMatrix.m[2][2] + viewMatrix.m[3][2]
    };
}

float CameraData::GetVerticalFovDeg() const {
    if (hasValidProj && projMatrix.m[1][1] > 0.05f && projMatrix.m[1][1] < 20.0f) {
        return 2.0f * std::atan(1.0f / projMatrix.m[1][1]) * (180.0f / kPi);
    }
    if (IsFinite(fovRad24) && fovRad24 >= 0.25f && fovRad24 <= 2.6f) {
        return fovRad24 * (180.0f / kPi);
    }
    return 67.5f;
}

bool CameraData::ViewToScreen(const Vec3& v, float screenW, float screenH, float fovScale, Vec2& outScreen) const {
    if (!IsFinite(v.x) || !IsFinite(v.y) || !IsFinite(v.z) || v.z < 0.1f) {
        return false;
    }

    const float halfW = screenW * 0.5f;
    const float halfH = screenH * 0.5f;
    float sx = 0.0f;
    float sy = 0.0f;

    if (hasValidProj) {
        const auto& p = projMatrix.m;
        const float cx = v.x * p[0][0] + v.y * p[1][0] + v.z * p[2][0] + p[3][0];
        const float cy = v.x * p[0][1] + v.y * p[1][1] + v.z * p[2][1] + p[3][1];
        const float cw = v.x * p[0][3] + v.y * p[1][3] + v.z * p[2][3] + p[3][3];
        if (!IsFinite(cx) || !IsFinite(cy) || !IsFinite(cw) || cw <= 0.05f) {
            return false;
        }
        sx = halfW + (cx / cw) * halfW * fovScale;
        sy = halfH - (cy / cw) * halfH * fovScale;
    } else {
        float fovY = 1.178097f; // 67.5 deg default
        if (IsFinite(fovRad24) && fovRad24 >= 0.25f && fovRad24 <= 2.6f) {
            fovY = fovRad24;
        }
        float tanHalf = std::tan(fovY * 0.5f);
        if (tanHalf < 0.01f) {
            tanHalf = 0.668179f;
        }
        const float fy = (halfH / tanHalf) * fovScale;
        float vpAspect = screenW / std::max(screenH, 1.0f);
        if (vpWidth > 100.0f && vpHeight > 100.0f) {
            vpAspect = vpWidth / vpHeight;
        } else if (IsFinite(aspect34) && aspect34 > 0.2f && aspect34 < 2.0f) {
            vpAspect = 1.0f / aspect34;
        }
        if (vpAspect < 0.5f || vpAspect > 4.0f) {
            vpAspect = screenW / std::max(screenH, 1.0f);
        }
        const float fx = fy * ((halfW / std::max(halfH, 1.0f)) / vpAspect);
        sx = halfW + (v.x / v.z) * fx;
        sy = halfH - (v.y / v.z) * fy;
    }

    if (!IsFinite(sx) || !IsFinite(sy) || std::fabs(sx) > 1e6f || std::fabs(sy) > 1e6f) {
        return false;
    }
    outScreen = {sx, sy};
    return true;
}

bool CameraData::WorldToScreen(const Vec3& p, float screenW, float screenH, float fovScale, Vec2& outScreen) const {
    if (!IsValidVec3(p)) {
        return false;
    }
    const Vec3 v = WorldToView(p);
    return ViewToScreen(v, screenW, screenH, fovScale, outScreen);
}

static int ComputeOutCode(float x, float y, float maxW, float maxH) {
    int code = 0;
    if (x < 0.0f) code |= 1;
    else if (x > maxW) code |= 2;
    if (y < 0.0f) code |= 8;
    else if (y > maxH) code |= 4;
    return code;
}

static bool ClipLine2D(Vec2 p1, Vec2 p2, float w, float h, Vec2& out1, Vec2& out2) {
    if (w < 2.0f || h < 2.0f) {
        return false;
    }
    float x0 = p1.x, y0 = p1.y;
    float x1 = p2.x, y1 = p2.y;
    const float maxW = w - 1.0f;
    const float maxH = h - 1.0f;

    int code0 = ComputeOutCode(x0, y0, maxW, maxH);
    int code1 = ComputeOutCode(x1, y1, maxW, maxH);

    for (int iter = 0; iter < 12; ++iter) {
        if ((code0 | code1) == 0) {
            out1 = {x0, y0};
            out2 = {x1, y1};
            return true;
        }
        if ((code0 & code1) != 0) {
            return false;
        }
        const int outCode = (code0 != 0) ? code0 : code1;
        float x = 0.0f, y = 0.0f;

        if (outCode & 8) {
            if (std::fabs(y1 - y0) < 1e-6f) return false;
            x = x0 + (x1 - x0) * (0.0f - y0) / (y1 - y0);
            y = 0.0f;
        } else if (outCode & 4) {
            if (std::fabs(y1 - y0) < 1e-6f) return false;
            x = x0 + (x1 - x0) * (maxH - y0) / (y1 - y0);
            y = maxH;
        } else if (outCode & 2) {
            if (std::fabs(x1 - x0) < 1e-6f) return false;
            y = y0 + (y1 - y0) * (maxW - x0) / (x1 - x0);
            x = maxW;
        } else if (outCode & 1) {
            if (std::fabs(x1 - x0) < 1e-6f) return false;
            y = y0 + (y1 - y0) * (0.0f - x0) / (x1 - x0);
            x = 0.0f;
        }

        if (outCode == code0) {
            x0 = x; y0 = y;
            code0 = ComputeOutCode(x0, y0, maxW, maxH);
        } else {
            x1 = x; y1 = y;
            code1 = ComputeOutCode(x1, y1, maxW, maxH);
        }
    }
    return false;
}

bool CameraData::ProjectLine3D(const Vec3& p1, const Vec3& p2, float screenW, float screenH, float fovScale, Vec2& outS1, Vec2& outS2) const {
    if (!IsValidVec3(p1) || !IsValidVec3(p2)) {
        return false;
    }
    Vec3 v1 = WorldToView(p1);
    Vec3 v2 = WorldToView(p2);

    constexpr float zNear = 0.25f;
    if (v1.z < zNear && v2.z < zNear) {
        return false;
    }
    if (v1.z < zNear) {
        const float dz = v2.z - v1.z;
        if (std::fabs(dz) < 1e-6f) return false;
        const float t = (zNear - v1.z) / dz;
        v1.x += t * (v2.x - v1.x);
        v1.y += t * (v2.y - v1.y);
        v1.z = zNear;
    } else if (v2.z < zNear) {
        const float dz = v1.z - v2.z;
        if (std::fabs(dz) < 1e-6f) return false;
        const float t = (zNear - v2.z) / dz;
        v2.x += t * (v1.x - v2.x);
        v2.y += t * (v1.y - v2.y);
        v2.z = zNear;
    }

    Vec2 s1{}, s2{};
    if (!ViewToScreen(v1, screenW, screenH, fovScale, s1) ||
        !ViewToScreen(v2, screenW, screenH, fovScale, s2)) {
        return false;
    }
    return ClipLine2D(s1, s2, screenW, screenH, outS1, outS2);
}

} // namespace math3d

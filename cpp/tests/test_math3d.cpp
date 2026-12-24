#include "test_runner.h"
#include "math3d.h"

#include <cmath>
#include <limits>

using namespace math3d;

TEST_CASE(Vec3BasicsAndAngles) {
    EXPECT_NEAR(ClampF32(-5.0f, 0.0f, 10.0f), 0.0f, 1e-6f);
    EXPECT_NEAR(ClampF32(15.0f, 0.0f, 10.0f), 10.0f, 1e-6f);
    EXPECT_NEAR(ClampF32(4.5f, 0.0f, 10.0f), 4.5f, 1e-6f);

    const Vec3 a{3.0f, 4.0f, 0.0f};
    EXPECT_NEAR(Vec3Len(a), 5.0f, 1e-5f);
    EXPECT_NEAR(Vec3Dist({1.0f, 2.0f, 3.0f}, {4.0f, 6.0f, 3.0f}), 5.0f, 1e-5f);

    const Vec3 n = Vec3Normalize(a);
    EXPECT_NEAR(Vec3Len(n), 1.0f, 1e-5f);
    EXPECT_NEAR(n.x, 0.6f, 1e-5f);
    EXPECT_NEAR(n.y, 0.8f, 1e-5f);

    const Vec3 x{1.0f, 0.0f, 0.0f};
    const Vec3 y{0.0f, 1.0f, 0.0f};
    const Vec3 z = Vec3Cross(x, y);
    EXPECT_NEAR(z.x, 0.0f, 1e-5f);
    EXPECT_NEAR(z.y, 0.0f, 1e-5f);
    EXPECT_NEAR(z.z, 1.0f, 1e-5f);

    EXPECT_NEAR(AngleBetweenDeg({0, 0, 1}, {0, 0, 1}), 0.0f, 1e-4f);
    EXPECT_NEAR(AngleBetweenDeg({0, 0, 1}, {1, 0, 0}), 90.0f, 1e-4f);
    EXPECT_NEAR(AngleBetweenDeg({0, 0, 1}, {0, 0, -1}), 180.0f, 1e-4f);
    EXPECT_NEAR(AngleBetweenDeg({0, 0, 0}, {0, 0, 1}), 180.0f, 1e-4f);
}

TEST_CASE(ValidationHelpers) {
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    const float infVal = std::numeric_limits<float>::infinity();

    EXPECT_FALSE(IsFinite(nanVal));
    EXPECT_FALSE(IsFinite(infVal));
    EXPECT_TRUE(IsValidVec3({100.0f, -20.0f, 300.0f}));
    EXPECT_FALSE(IsValidVec3({nanVal, 0.0f, 0.0f}));
    EXPECT_FALSE(IsValidVec3({60000.0f, 0.0f, 0.0f}));

    Mat4 identity{};
    identity.m[0][0] = 1.0f;
    identity.m[1][1] = 1.0f;
    identity.m[2][2] = 1.0f;
    identity.m[3][3] = 1.0f;
    EXPECT_FALSE(IsValidProjMat4(identity));
    EXPECT_TRUE(IsPlausibleRigidWorldMat(identity));

    Mat4 badRigid = identity;
    badRigid.m[3][3] = 0.0f;
    EXPECT_FALSE(IsPlausibleRigidWorldMat(badRigid));
}

TEST_CASE(BuildCameraMatricesAndWorldToView) {
    Mat4 world{}, view{};
    const Vec3 pos{10.0f, 5.0f, -20.0f};
    const Vec3 look{0.0f, 0.0f, 1.0f};

    EXPECT_TRUE(BuildCameraMatrices(pos, look, world, view));
    EXPECT_TRUE(IsPlausibleRigidWorldMat(world));
    EXPECT_NEAR(world.m[3][0], pos.x, 1e-5f);
    EXPECT_NEAR(world.m[3][1], pos.y, 1e-5f);
    EXPECT_NEAR(world.m[3][2], pos.z, 1e-5f);

    CameraData cam{};
    cam.pos = pos;
    cam.viewMatrix = view;

    const Vec3 vOrigin = cam.WorldToView(pos);
    EXPECT_NEAR(vOrigin.x, 0.0f, 1e-4f);
    EXPECT_NEAR(vOrigin.y, 0.0f, 1e-4f);
    EXPECT_NEAR(vOrigin.z, 0.0f, 1e-4f);

    const Vec3 vAhead = cam.WorldToView({pos.x + 2.0f, pos.y + 3.0f, pos.z + 10.0f});
    EXPECT_NEAR(vAhead.x, 2.0f, 1e-4f);
    EXPECT_NEAR(vAhead.y, 3.0f, 1e-4f);
    EXPECT_NEAR(vAhead.z, 10.0f, 1e-4f);

    // Edge case: looking straight up
    Mat4 upWorld{}, upView{};
    EXPECT_TRUE(BuildCameraMatrices({0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, upWorld, upView));
    EXPECT_TRUE(IsPlausibleRigidWorldMat(upWorld));

    // Zero lookDir must fail cleanly
    EXPECT_FALSE(BuildCameraMatrices(pos, {0.0f, 0.0f, 0.0f}, world, view));
}

TEST_CASE(WorldToScreenAndLineClipping) {
    CameraData cam{};
    Mat4 world{};
    EXPECT_TRUE(BuildCameraMatrices({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, world, cam.viewMatrix));

    // 16:9 perspective projection matrix with 90 deg vertical FOV (P11 = 1.0, P00 = 9/16)
    cam.hasValidProj = true;
    cam.projMatrix.m[0][0] = 9.0f / 16.0f;
    cam.projMatrix.m[1][1] = 1.0f;
    cam.projMatrix.m[2][2] = 1.001f;
    cam.projMatrix.m[2][3] = 1.0f;
    cam.projMatrix.m[3][2] = -0.1f;

    EXPECT_TRUE(IsValidProjMat4(cam.projMatrix));
    EXPECT_NEAR(cam.GetVerticalFovDeg(), 90.0f, 1e-3f);

    Vec2 sc{};
    // Center point
    EXPECT_TRUE(cam.WorldToScreen({0.0f, 0.0f, 10.0f}, 1280.0f, 720.0f, 1.0f, sc));
    EXPECT_NEAR(sc.x, 640.0f, 1e-3f);
    EXPECT_NEAR(sc.y, 360.0f, 1e-3f);

    // Right & above center
    EXPECT_TRUE(cam.WorldToScreen({5.0f, 2.0f, 10.0f}, 1280.0f, 720.0f, 1.0f, sc));
    EXPECT_TRUE(sc.x > 640.0f);
    EXPECT_TRUE(sc.y < 360.0f);

    // Behind camera
    EXPECT_FALSE(cam.WorldToScreen({0.0f, 0.0f, -5.0f}, 1280.0f, 720.0f, 1.0f, sc));

    // 3D line crossing behind the near plane should still clip and project onto screen
    Vec2 s1{}, s2{};
    EXPECT_TRUE(cam.ProjectLine3D({0.0f, 0.0f, -2.0f}, {0.0f, 0.0f, 20.0f}, 1280.0f, 720.0f, 1.0f, s1, s2));
    EXPECT_TRUE(s1.x >= 0.0f && s1.x <= 1279.0f);
    EXPECT_TRUE(s2.x >= 0.0f && s2.x <= 1279.0f);

    // Line completely behind camera must be rejected
    EXPECT_FALSE(cam.ProjectLine3D({0.0f, 0.0f, -10.0f}, {5.0f, 0.0f, -2.0f}, 1280.0f, 720.0f, 1.0f, s1, s2));
}

int main() {
    return testutil::TestRegistry::Instance().RunAll();
}

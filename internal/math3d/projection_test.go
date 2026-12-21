package math3d

import (
	"math"
	"testing"
)

func almostEqual(a, b, eps float32) bool {
	return float32(math.Abs(float64(a-b))) <= eps
}

func TestVectorHelpers(t *testing.T) {
	a := Vector3{X: 1, Y: 2, Z: 3}
	b := Vector3{X: 4, Y: 6, Z: 3}
	if d := Vec3Dist(a, b); !almostEqual(d, 5.0, 1e-4) {
		t.Fatalf("Vec3Dist = %f, want 5.0", d)
	}

	n := Vec3Normalize(Vector3{X: 0, Y: 3, Z: 4})
	if !almostEqual(n.X, 0, 1e-5) || !almostEqual(n.Y, 0.6, 1e-5) || !almostEqual(n.Z, 0.8, 1e-5) {
		t.Fatalf("Vec3Normalize unexpected: %+v", n)
	}
	if z := Vec3Normalize(Vector3{}); z != (Vector3{}) {
		t.Fatalf("Vec3Normalize(0) = %+v, want zero", z)
	}

	// Left-handed: Up(0,1,0) x Forward(0,0,1) = Right(1,0,0)
	c := Vec3Cross(Vector3{0, 1, 0}, Vector3{0, 0, 1})
	if !almostEqual(c.X, 1, 1e-5) || !almostEqual(c.Y, 0, 1e-5) || !almostEqual(c.Z, 0, 1e-5) {
		t.Fatalf("Vec3Cross(Up, Fwd) = %+v, want (1,0,0)", c)
	}

	if ang := AngleBetween(Vector3{0, 0, 1}, Vector3{1, 0, 0}); !almostEqual(ang, 90.0, 1e-3) {
		t.Fatalf("AngleBetween 90 deg = %f", ang)
	}
	if ang := AngleBetween(Vector3{0, 0, 1}, Vector3{0, 0, 1}); !almostEqual(ang, 0.0, 1e-3) {
		t.Fatalf("AngleBetween 0 deg = %f", ang)
	}
	if ang := AngleBetween(Vector3{}, Vector3{0, 0, 1}); !almostEqual(ang, 180.0, 1e-3) {
		t.Fatalf("AngleBetween zero vec = %f, want 180", ang)
	}
}

func TestValidationAndClamping(t *testing.T) {
	if !IsValidVec3(Vector3{10, -20, 30}) {
		t.Fatal("expected valid vec3")
	}
	if IsValidVec3(Vector3{float32(math.NaN()), 0, 0}) {
		t.Fatal("NaN vec3 must be invalid")
	}
	if IsValidVec3(Vector3{60000, 0, 0}) {
		t.Fatal("out-of-range vec3 must be invalid")
	}

	if ClampF32(-1, 0, 5) != 0 || ClampF32(10, 0, 5) != 5 || ClampF32(2.5, 0, 5) != 2.5 {
		t.Fatal("ClampF32 failed")
	}
	if ScaleI32(10, 1.5) != 15 || ScaleI32(1, 0.1) != 1 || ScaleI32(-1, 0.1) != -1 {
		t.Fatal("ScaleI32 failed")
	}
}

func TestBuildCameraMatrices(t *testing.T) {
	pos := Vector3{X: 100, Y: 25, Z: -40}
	fwd := Vec3Normalize(Vector3{X: 0.6, Y: -0.2, Z: 0.7745967})

	worldMat, viewMat, ok := BuildCameraMatrices(pos, fwd)
	if !ok {
		t.Fatal("BuildCameraMatrices failed for valid input")
	}

	// Row 3 of worldMat must equal pos
	if !almostEqual(worldMat[3][0], pos.X, 1e-4) ||
		!almostEqual(worldMat[3][1], pos.Y, 1e-4) ||
		!almostEqual(worldMat[3][2], pos.Z, 1e-4) ||
		!almostEqual(worldMat[3][3], 1.0, 1e-4) {
		t.Fatalf("unexpected worldMat pos row: %v", worldMat[3])
	}

	cam := CameraData{Pos: pos, ViewMatrix: viewMat}

	// Camera origin transforms to (0,0,0) in view space
	vOrigin := cam.WorldToView(pos)
	if !almostEqual(vOrigin.X, 0, 1e-3) || !almostEqual(vOrigin.Y, 0, 1e-3) || !almostEqual(vOrigin.Z, 0, 1e-3) {
		t.Fatalf("WorldToView(pos) = %+v, want (0,0,0)", vOrigin)
	}

	// Point 10m directly ahead transforms to (0,0,10)
	ahead := Vector3{X: pos.X + fwd.X*10, Y: pos.Y + fwd.Y*10, Z: pos.Z + fwd.Z*10}
	vAhead := cam.WorldToView(ahead)
	if !almostEqual(vAhead.X, 0, 1e-3) || !almostEqual(vAhead.Y, 0, 1e-3) || !almostEqual(vAhead.Z, 10, 1e-3) {
		t.Fatalf("WorldToView(ahead) = %+v, want (0,0,10)", vAhead)
	}

	// Right vector transforms to (+1,0,0)
	right := Vector3{worldMat[0][0], worldMat[0][1], worldMat[0][2]}
	vRight := cam.WorldToView(Vector3{pos.X + right.X, pos.Y + right.Y, pos.Z + right.Z})
	if !almostEqual(vRight.X, 1, 1e-3) || !almostEqual(vRight.Y, 0, 1e-3) || !almostEqual(vRight.Z, 0, 1e-3) {
		t.Fatalf("WorldToView(right) = %+v, want (1,0,0)", vRight)
	}

	// Near-vertical LookDir singularity guard
	if _, _, okVert := BuildCameraMatrices(pos, Vector3{0, 1, 0}); !okVert {
		t.Fatal("BuildCameraMatrices failed for straight-up LookDir")
	}

	// Invalid zero LookDir
	if _, _, okZero := BuildCameraMatrices(pos, Vector3{}); okZero {
		t.Fatal("BuildCameraMatrices should fail for zero LookDir")
	}
}

func TestWorldToScreenAndProjectLine3D(t *testing.T) {
	pos := Vector3{X: 0, Y: 10, Z: 0}
	fwd := Vector3{X: 0, Y: 0, Z: 1}
	_, viewMat, ok := BuildCameraMatrices(pos, fwd)
	if !ok {
		t.Fatal("BuildCameraMatrices failed")
	}

	cam := CameraData{
		Pos:        pos,
		ViewMatrix: viewMat,
		VpWidth:    1280,
		VpHeight:   720,
		FovRad24:   1.178097, // 67.5 deg
		Aspect34:   720.0 / 1280.0,
	}

	// Point directly ahead projects to exact screen center (640, 360)
	pt, okW2S := cam.WorldToScreen(Vector3{X: 0, Y: 10, Z: 20}, 1280, 720, 1.0)
	if !okW2S {
		t.Fatal("WorldToScreen failed for point ahead")
	}
	if pt.X != 640 || pt.Y != 360 {
		t.Fatalf("WorldToScreen center = (%d,%d), want (640,360)", pt.X, pt.Y)
	}

	// Point behind camera fails
	if _, okBehind := cam.WorldToScreen(Vector3{X: 0, Y: 10, Z: -5}, 1280, 720, 1.0); okBehind {
		t.Fatal("WorldToScreen should fail for point behind camera")
	}

	// 3D line crossing behind->front near plane clips cleanly
	s1, s2, okLine := cam.ProjectLine3D(Vector3{0, 10, -2}, Vector3{0, 10, 20}, 1280, 720, 1.0)
	if !okLine {
		t.Fatal("ProjectLine3D failed for near-plane crossing line")
	}
	if s1.X < 0 || s1.X >= 1280 || s2.X < 0 || s2.X >= 1280 {
		t.Fatalf("clipped endpoints out of screen bounds: %+v -> %+v", s1, s2)
	}
}

package game

import (
	"math"
	"testing"

	"demoanalyzer/internal/math3d"
)

func TestIsValidUserAddr(t *testing.T) {
	if IsValidUserAddr(0) || IsValidUserAddr(0x0000FFFF) || IsValidUserAddr(MaxUserAddr) || IsValidUserAddr(0x80000000) {
		t.Fatal("out-of-range user addresses should be rejected")
	}
	if !IsValidUserAddr(MinUserAddr) || !IsValidUserAddr(0x00400000) || !IsValidUserAddr(0x101F8E58) {
		t.Fatal("valid 32-bit user addresses should be accepted")
	}
}

func TestWorldPosValidationHelpers(t *testing.T) {
	if !isDefaultDeadPos(math3d.Vector3{X: 0, Y: 0, Z: 0}) {
		t.Fatal("(0,0,0) must be detected as default dead pos")
	}
	if !isDefaultDeadPos(math3d.Vector3{X: 0.01, Y: 1.0, Z: -0.02}) {
		t.Fatal("(0,1,0) must be detected as default dead pos")
	}
	if isDefaultDeadPos(math3d.Vector3{X: 120, Y: 15, Z: -45}) {
		t.Fatal("valid map coordinates must not be treated as dead pos")
	}

	// Unit rotation row (e.g. from wrong matrix offset +0xB8) must be rejected
	if isValidWorldPos(math3d.Vector3{X: 0.0, Y: 0.0, Z: -1.0}) {
		t.Fatal("unit rotation vector must be rejected by isValidWorldPos")
	}
	if isValidWorldPos(math3d.Vector3{X: float32(math.NaN()), Y: 10, Z: 20}) {
		t.Fatal("NaN position must be rejected")
	}
	if !isValidWorldPos(math3d.Vector3{X: 125.4, Y: 22.1, Z: -310.8}) {
		t.Fatal("valid world coordinate should be accepted")
	}
}

func TestNameValidationHelpers(t *testing.T) {
	if !IsValidName("N7 LexLeoguard") || !IsValidName("=KLRG= PAHAN_1") {
		t.Fatal("valid BF2142 player names should be accepted")
	}
	if IsValidName("") || IsValidName("bad\x00name") || IsValidName("line\nbreak") {
		t.Fatal("empty or control-char names must be rejected")
	}
	if IsPrintableTextBytes([]byte{0xFF, 0xFE}) {
		t.Fatal("invalid UTF-8 bytes must be rejected")
	}
}

func TestDesiredDemoCamModePOVPersistence(t *testing.T) {
	// While POV is active (keepFreeCam = true), switching targets must stay in FreeCam (0)
	if mode, write := DesiredDemoCamMode(0, true); mode != 0 || write {
		t.Fatalf("POV active in FreeCam: got (%d, %v), want (0, false)", mode, write)
	}
	if mode, write := DesiredDemoCamMode(1, true); mode != 0 || !write {
		t.Fatalf("POV active from FollowPlayer: got (%d, %v), want (0, true)", mode, write)
	}

	// Normal mode (keepFreeCam = false) transitions FreeCam (0) -> FollowPlayer (1)
	if mode, write := DesiredDemoCamMode(0, false); mode != 1 || !write {
		t.Fatalf("normal mode from FreeCam: got (%d, %v), want (1, true)", mode, write)
	}
	if mode, write := DesiredDemoCamMode(1, false); mode != 1 || write {
		t.Fatalf("normal mode already FollowPlayer: got (%d, %v), want (1, false)", mode, write)
	}
}

func TestStepPOVOffsetInfantryAndVehicleRange(t *testing.T) {
	// Fine 0.05m steps for infantry up to 1.00m
	v := float32(0.40)
	v = StepPOVOffset(v, +1)
	if v != 0.45 {
		t.Fatalf("StepPOVOffset(0.40, +1) = %.2f, want 0.45", v)
	}
	v = StepPOVOffset(v, -1)
	if v != 0.40 {
		t.Fatalf("StepPOVOffset(0.45, -1) = %.2f, want 0.40", v)
	}

	// Coarser 0.25m steps above 1.00m for vehicles up to 4.00m
	v = StepPOVOffset(1.00, +1)
	if v != 1.25 {
		t.Fatalf("StepPOVOffset(1.00, +1) = %.2f, want 1.25", v)
	}
	v = StepPOVOffset(1.25, -1)
	if v != 1.00 {
		t.Fatalf("StepPOVOffset(1.25, -1) = %.2f, want 1.00", v)
	}

	// Clamping at boundaries
	if got := StepPOVOffset(0.00, -1); got != 0.00 {
		t.Fatalf("StepPOVOffset(0.00, -1) = %.2f, want 0.00", got)
	}
	if got := StepPOVOffset(4.00, +1); got != 4.00 {
		t.Fatalf("StepPOVOffset(4.00, +1) = %.2f, want 4.00", got)
	}
}

package aim

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"demoanalyzer/internal/game"
	"demoanalyzer/internal/math3d"
)

func v3(x, y, z float32) math3d.Vector3 {
	return math3d.Vector3{X: x, Y: y, Z: z}
}

func makeTarget(id int32, name string, pos, look math3d.Vector3) *game.PlayerInfo {
	return &game.PlayerInfo{
		ID:          id,
		Name:        name,
		Team:        1,
		IsAlive:     true,
		HasWorldPos: true,
		HasPose:     true,
		WorldPos:    math3d.Vector3{X: pos.X, Y: pos.Y - 1.55, Z: pos.Z},
		FeetPos:     math3d.Vector3{X: pos.X, Y: pos.Y - 1.55, Z: pos.Z},
		HeadPos:     math3d.Vector3{X: pos.X, Y: pos.Y + 0.18, Z: pos.Z},
		EyePos:      pos,
		LookDir:     math3d.Vec3Normalize(look),
	}
}

func makeEnemy(id int32, name string, feetPos math3d.Vector3, staleEye math3d.Vector3) game.PlayerInfo {
	return game.PlayerInfo{
		ID:          id,
		Name:        name,
		Team:        2,
		IsAlive:     true,
		HasWorldPos: true,
		HasPose:     true, // even if CViewMatrix is populated with stale coords
		WorldPos:    feetPos,
		FeetPos:     feetPos,
		HeadPos:     math3d.Vector3{X: feetPos.X, Y: feetPos.Y + 1.75, Z: feetPos.Z},
		EyePos:      staleEye,
	}
}

func TestEnemyTrackAndHeadPosPreferLiveWorldPos(t *testing.T) {
	liveFeet := math3d.Vector3{X: 10, Y: 0, Z: 40}
	staleEye := math3d.Vector3{X: 200, Y: 5, Z: 200}
	e := makeEnemy(2, "EnemyA", liveFeet, staleEye)

	track := EnemyTrackPos(&e)
	if track != liveFeet {
		t.Fatalf("EnemyTrackPos = %+v, want live WorldPos %+v", track, liveFeet)
	}
	head := EnemyHeadPos(&e)
	if head != e.HeadPos {
		t.Fatalf("EnemyHeadPos = %+v, want live HeadPos %+v (must ignore stale EyePos)", head, e.HeadPos)
	}

	// When EyePos is in sync (< 1.5m from HeadPos), EnemyHeadPos uses EyePos
	syncedEye := math3d.Vector3{X: 10, Y: 1.60, Z: 40}
	e.EyePos = syncedEye
	if got := EnemyHeadPos(&e); got != syncedEye {
		t.Fatalf("EnemyHeadPos synced = %+v, want %+v", got, syncedEye)
	}
}

func TestClosestAimPointAndFindClosestEnemy(t *testing.T) {
	target := makeTarget(1, "Watcher", v3(0, 1.6, 0), v3(0, 0, 1))

	ally := makeEnemy(10, "Ally", v3(0, 0, 15), v3(0, 1.6, 15))
	ally.Team = 1
	deadEnemy := makeEnemy(11, "DeadEnemy", v3(0, 0, 20), v3(0, 1.6, 20))
	deadEnemy.IsAlive = false
	nearEnemy := makeEnemy(12, "NearEnemy", v3(0, 0, 30), v3(99, 1, 99))
	farEnemy := makeEnemy(13, "OffAngleEnemy", v3(25, 0, 30), v3(25, 1.6, 30))

	alive := []game.PlayerInfo{*target, ally, deadEnemy, nearEnemy, farEnemy}
	closest, _, minAng, dist := FindClosestEnemy(target, alive)
	if closest == nil {
		t.Fatal("FindClosestEnemy returned nil")
	}
	if closest.ID != 12 {
		t.Fatalf("FindClosestEnemy picked ID %d (%s), want ID 12", closest.ID, closest.Name)
	}
	if minAng > 1.5 {
		t.Fatalf("expected small angle on dead-ahead enemy, got %.2f°", minAng)
	}
	if dist < 29.0 || dist > 31.5 {
		t.Fatalf("expected dist ~30m, got %.2fm", dist)
	}
}

func TestSnapDetectionAndLogging(t *testing.T) {
	logPath := filepath.Join(t.TempDir(), "aim_log.txt")
	f, err := os.Create(logPath)
	if err != nil {
		t.Fatal(err)
	}
	defer f.Close()

	a := NewAimAnalyzer(f)
	a.Reset(1, "Suspect", "TARGET SWITCH")

	enemy := makeEnemy(2, "Victim", v3(0, 0, 40), v3(0, 1.6, 40))
	now := time.Now()

	// Seed a tick at 8 degrees off-target, then snap to 0.4 degrees 80ms later (95 deg/s)
	a.Ticks = append(a.Ticks,
		AimTick{Time: now, EnemyID: 2, EnemyName: enemy.Name, EnemyDist: 40, Angle: 8.0, EnemyPos: enemy.WorldPos},
		AimTick{Time: now.Add(80 * time.Millisecond), EnemyID: 2, EnemyName: enemy.Name, EnemyDist: 40, Angle: 0.4, EnemyPos: enemy.WorldPos},
	)
	a.CheckSnap(now.Add(80*time.Millisecond), "Suspect")

	if a.SnapCount != 1 {
		t.Fatalf("SnapCount = %d, want 1", a.SnapCount)
	}
	if a.MaxSnapAngle < 7.5 {
		t.Fatalf("MaxSnapAngle = %.2f, want >= 7.5", a.MaxSnapAngle)
	}

	raw, _ := os.ReadFile(logPath)
	logStr := string(raw)
	if !strings.Contains(logStr, "--- TARGET SWITCH: [1] Suspect ---") {
		t.Fatalf("missing reset separator in log:\n%s", logStr)
	}
	if !strings.Contains(logStr, "[SNAP] Suspect -> Victim:") {
		t.Fatalf("missing [SNAP] entry in log:\n%s", logStr)
	}
}

func TestLockZeroMovementFilteredAndMovingLockLogged(t *testing.T) {
	logPath := filepath.Join(t.TempDir(), "aim_log.txt")
	f, err := os.Create(logPath)
	if err != nil {
		t.Fatal(err)
	}
	defer f.Close()

	a := NewAimAnalyzer(f)
	a.Reset(1, "Suspect", "MANUAL RESET (F11)")

	target := makeTarget(1, "Suspect", v3(0, 1.6, 0), v3(0, 0, 1))
	staticEnemy := makeEnemy(2, "StaticEnemy", v3(0, 0, 50), v3(0, 1.6, 50))

	// 1) Simulate 20 ticks aimed at a completely static enemy with no aim rotation (e.g. AFK/paused)
	t0 := time.Now()
	for i := 0; i < 20; i++ {
		a.UpdateLock(t0.Add(time.Duration(i*50)*time.Millisecond), true, 0.05, target, &staticEnemy, 0.5, 50.0)
	}
	a.FinalizeLock(t0.Add(time.Second), target.Name)

	if a.LockCount != 0 {
		t.Fatalf("static zero-movement lock should be filtered out, got LockCount=%d", a.LockCount)
	}

	// 2) Simulate 15 active ticks tracking a moving enemy while aim rotates smoothly
	movingEnemy := makeEnemy(3, "Runner", v3(0, 0, 30), v3(0, 1.6, 30))
	t1 := t0.Add(2 * time.Second)
	for i := 0; i < 15; i++ {
		x := float32(i) * 0.25 // moves 3.5m laterally
		movingEnemy.WorldPos.X = x
		movingEnemy.FeetPos.X = x
		movingEnemy.HeadPos.X = x
		target.LookDir = math3d.Vec3Normalize(math3d.Vector3{X: x, Y: 0, Z: 30})
		a.UpdateLock(t1.Add(time.Duration(i*50)*time.Millisecond), true, 0.05, target, &movingEnemy, 0.4, 30.0)
	}
	a.FinalizeLock(t1.Add(time.Second), target.Name)

	if a.LockCount != 1 {
		t.Fatalf("moving target lock should be recorded, got LockCount=%d", a.LockCount)
	}

	raw, _ := os.ReadFile(logPath)
	logStr := string(raw)
	if strings.Contains(logStr, "StaticEnemy") {
		t.Fatalf("StaticEnemy should not pollute aim_log.txt:\n%s", logStr)
	}
	if !strings.Contains(logStr, "[LOCK] Suspect -> Runner:") {
		t.Fatalf("expected [LOCK] for moving Runner in log:\n%s", logStr)
	}
}

func TestDeathRespawnPreservesStatsAndLogsOnce(t *testing.T) {
	logPath := filepath.Join(t.TempDir(), "aim_log.txt")
	f, err := os.Create(logPath)
	if err != nil {
		t.Fatal(err)
	}
	defer f.Close()

	a := NewAimAnalyzer(f)
	a.Reset(7, "PlayerSeven", "INITIAL TARGET")
	a.SnapCount = 3
	a.LockCount = 2
	a.MaxSnapAngle = 6.5

	deadTarget := makeTarget(7, "PlayerSeven", v3(0, 1.6, 0), v3(0, 0, 1))
	deadTarget.IsAlive = false

	// Multiple frames while dead must log [WAITING RESPAWN] only ONCE and preserve stats
	for i := 0; i < 5; i++ {
		a.ProcessFrame(deadTarget, nil, 999, 0)
	}
	if !a.WaitingRespawn {
		t.Fatal("expected WaitingRespawn = true while target is dead")
	}
	if a.SnapCount != 3 || a.LockCount != 2 || a.MaxSnapAngle != 6.5 {
		t.Fatalf("death wiped accumulated stats: snaps=%d locks=%d max=%.1f", a.SnapCount, a.LockCount, a.MaxSnapAngle)
	}

	// Respawn
	liveTarget := makeTarget(7, "PlayerSeven", v3(10, 1.6, 10), v3(0, 0, 1))
	a.ProcessFrame(liveTarget, nil, 999, 0)
	a.ProcessFrame(liveTarget, nil, 999, 0)

	if a.WaitingRespawn {
		t.Fatal("expected WaitingRespawn = false after respawn")
	}

	raw, _ := os.ReadFile(logPath)
	logStr := string(raw)
	if count := strings.Count(logStr, "[WAITING RESPAWN]"); count != 1 {
		t.Fatalf("expected exactly 1 [WAITING RESPAWN] entry, got %d:\n%s", count, logStr)
	}
	if count := strings.Count(logStr, "[RESPAWNED]"); count != 1 {
		t.Fatalf("expected exactly 1 [RESPAWNED] entry, got %d:\n%s", count, logStr)
	}
}

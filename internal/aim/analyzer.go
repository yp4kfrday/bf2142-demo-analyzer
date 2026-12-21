package aim

import (
	"fmt"
	"math"
	"os"
	"time"

	"demoanalyzer/internal/game"
	"demoanalyzer/internal/math3d"
)

type AimTick struct {
	Time      time.Time
	LookDir   math3d.Vector3
	EnemyID   int32
	EnemyName string
	EnemyDist float32
	Angle     float32
	EnemyPos  math3d.Vector3
}

type AimAnalyzer struct {
	Ticks          []AimTick
	PrevTargetLook math3d.Vector3
	PrevTargetPos  math3d.Vector3
	PrevEnemyPos   math3d.Vector3
	PrevEnemyID    int32
	LastTickTime   time.Time
	HasPrevSample  bool

	// Target lifecycle state
	CurrentTargetID   int32
	CurrentTargetName string
	WaitingRespawn    bool

	// Snap Detection Stats
	SnapCount       int
	LockCount       int
	MaxSnapAngle    float32
	LastSnapText    string
	LastSnapTime    time.Time
	LastSnapEnemyID int32

	// Lock Detection State (active-tick based, with jitter grace)
	IsLocking           bool
	LockStartTime       time.Time
	LockEnemyID         int32
	LockEnemyName       string
	LockEnemyDist       float32
	LockStartPos        math3d.Vector3
	LockPrevEnemyPos    math3d.Vector3
	LockStartTargetPos  math3d.Vector3
	LockPrevTargetLook  math3d.Vector3
	LockMaxMoved        float32
	LockEnemyPath       float32
	LockTargetMoved     float32
	LockTargetAimMoved  float32
	LockActiveDuration  float32
	LockActiveTicks     int
	LockAngles          []float32
	LockMissFrames      int
	CurrentLockDuration float32

	LogFile *os.File
}

func NewAimAnalyzer(logFile *os.File) *AimAnalyzer {
	return &AimAnalyzer{
		Ticks:           make([]AimTick, 0, 32),
		CurrentTargetID: -1,
		PrevEnemyID:     -1,
		LastSnapEnemyID: -1,
		LogFile:         logFile,
	}
}

func (a *AimAnalyzer) writeLog(line string) {
	fmt.Print(line)
	if a.LogFile != nil {
		_, _ = a.LogFile.WriteString(line)
	}
}

// EnemyTrackPos returns the most reliable real-time 3D position for an enemy.
// In BattleRecorder demos, CSoldier+0xC8 (WorldPos) updates in real time for all players,
// whereas CViewMatrix+0xF8 (EyePos) can remain stale on non-followed players.
func EnemyTrackPos(enemy *game.PlayerInfo) math3d.Vector3 {
	if enemy.HasWorldPos {
		return enemy.WorldPos
	}
	return enemy.EyePos
}

// EnemyHeadPos returns the best head aim point, preferring live CSoldier-anchored HeadPos
// unless CViewMatrix EyePos is verified to be in sync with CSoldier.
func EnemyHeadPos(enemy *game.PlayerInfo) math3d.Vector3 {
	if enemy.HasWorldPos {
		if enemy.HasPose && math3d.Vec3Dist(enemy.EyePos, enemy.HeadPos) < 1.5 {
			return enemy.EyePos
		}
		return enemy.HeadPos
	}
	return enemy.EyePos
}

func ClosestAimPoint(target *game.PlayerInfo, enemy *game.PlayerInfo) (math3d.Vector3, float32) {
	headPos := EnemyHeadPos(enemy)
	toHead := math3d.Vector3{
		X: headPos.X - target.EyePos.X,
		Y: headPos.Y - target.EyePos.Y,
		Z: headPos.Z - target.EyePos.Z,
	}
	bestPt := headPos
	bestAng := math3d.AngleBetween(target.LookDir, toHead)

	if !enemy.InVehicle && (enemy.HasWorldPos || enemy.HasPose) {
		bodyY := headPos.Y - 0.55
		if enemy.HasWorldPos {
			bodyY = enemy.FeetPos.Y + (headPos.Y-enemy.FeetPos.Y)*0.62
		}
		bodyPos := math3d.Vector3{
			X: headPos.X,
			Y: bodyY,
			Z: headPos.Z,
		}
		toBody := math3d.Vector3{
			X: bodyPos.X - target.EyePos.X,
			Y: bodyPos.Y - target.EyePos.Y,
			Z: bodyPos.Z - target.EyePos.Z,
		}
		if angBody := math3d.AngleBetween(target.LookDir, toBody); angBody < bestAng {
			bestAng = angBody
			bestPt = bodyPos
		}
	}
	return bestPt, bestAng
}

func FindClosestEnemy(targetPlayer *game.PlayerInfo, alivePlayers []game.PlayerInfo) (closestEnemy *game.PlayerInfo, closestAimPt math3d.Vector3, minAngle float32, closestDist float32) {
	minAngle = 999.0
	if targetPlayer == nil || !targetPlayer.IsAlive || !targetPlayer.HasPose {
		return nil, math3d.Vector3{}, minAngle, 0
	}
	for i := range alivePlayers {
		p := &alivePlayers[i]
		if !p.IsAlive || p.ID == targetPlayer.ID {
			continue
		}
		if targetPlayer.Team != 0 && p.Team == targetPlayer.Team {
			continue
		}
		if !p.HasWorldPos && !p.HasPose {
			continue
		}

		aimPt, ang := ClosestAimPoint(targetPlayer, p)
		if ang < minAngle {
			minAngle = ang
			closestEnemy = p
			closestAimPt = aimPt
			enemyOrigin := EnemyTrackPos(p)
			closestDist = math3d.Vec3Dist(enemyOrigin, targetPlayer.EyePos)
		}
	}
	return closestEnemy, closestAimPt, minAngle, closestDist
}

// PauseOnDeath transitions the analyzer into a clean respawn-waiting state
// WITHOUT wiping accumulated SnapCount / LockCount / MaxSnapAngle stats.
func (a *AimAnalyzer) PauseOnDeath(targetID int32, targetName string) {
	a.FinalizeLock(time.Now(), targetName)
	a.Ticks = a.Ticks[:0]
	a.HasPrevSample = false
	a.PrevEnemyID = -1

	if !a.WaitingRespawn && targetID >= 0 {
		a.WaitingRespawn = true
		msg := fmt.Sprintf("[%s] [WAITING RESPAWN] [%d] %s\n",
			time.Now().Format("15:04:05"), targetID, targetName)
		a.writeLog(msg)
	}
}

// Reset clears accumulated stats and writes a clear separator into aim_log.txt.
func (a *AimAnalyzer) Reset(targetID int32, targetName, reason string) {
	prevName := a.CurrentTargetName
	if prevName == "" {
		prevName = targetName
	}
	a.FinalizeLock(time.Now(), prevName)

	a.Ticks = a.Ticks[:0]
	a.HasPrevSample = false
	a.PrevTargetLook = math3d.Vector3{}
	a.PrevTargetPos = math3d.Vector3{}
	a.PrevEnemyPos = math3d.Vector3{}
	a.PrevEnemyID = -1
	a.LastTickTime = time.Time{}

	a.CurrentTargetID = targetID
	a.CurrentTargetName = targetName
	a.WaitingRespawn = false

	a.SnapCount = 0
	a.LockCount = 0
	a.MaxSnapAngle = 0
	a.LastSnapText = ""
	a.LastSnapTime = time.Time{}
	a.LastSnapEnemyID = -1

	a.clearLockState()

	if reason == "" {
		reason = "RESET"
	}
	resetMsg := fmt.Sprintf("[%s] --- %s: [%d] %s ---\n",
		time.Now().Format("15:04:05"), reason, targetID, targetName)
	a.writeLog(resetMsg)
}

func (a *AimAnalyzer) clearLockState() {
	a.IsLocking = false
	a.LockAngles = nil
	a.LockMissFrames = 0
	a.LockActiveDuration = 0
	a.LockActiveTicks = 0
	a.LockMaxMoved = 0
	a.LockEnemyPath = 0
	a.LockTargetMoved = 0
	a.LockTargetAimMoved = 0
	a.CurrentLockDuration = 0
}

func (a *AimAnalyzer) ProcessFrame(targetPlayer *game.PlayerInfo, closestEnemy *game.PlayerInfo, minAngle, closestDist float32) {
	if targetPlayer == nil || !targetPlayer.IsAlive || !targetPlayer.HasPose {
		if targetPlayer != nil {
			a.PauseOnDeath(targetPlayer.ID, targetPlayer.Name)
		} else if a.CurrentTargetID >= 0 {
			a.PauseOnDeath(a.CurrentTargetID, a.CurrentTargetName)
		}
		return
	}

	now := time.Now()
	if a.WaitingRespawn {
		a.WaitingRespawn = false
		msg := fmt.Sprintf("[%s] [RESPAWNED] [%d] %s\n",
			now.Format("15:04:05"), targetPlayer.ID, targetPlayer.Name)
		a.writeLog(msg)
	}
	a.CurrentTargetID = targetPlayer.ID
	a.CurrentTargetName = targetPlayer.Name

	var enemyPos math3d.Vector3
	enemyChanged := false
	if closestEnemy != nil {
		enemyPos = EnemyTrackPos(closestEnemy)
		enemyChanged = (closestEnemy.ID != a.PrevEnemyID) ||
			math3d.Vec3Dist(a.PrevEnemyPos, enemyPos) > 0.005
	}

	lookDelta := float32(0)
	if a.HasPrevSample {
		lookDelta = math3d.AngleBetween(a.PrevTargetLook, targetPlayer.LookDir)
	}
	posDelta := float32(0)
	if a.HasPrevSample {
		posDelta = math3d.Vec3Dist(a.PrevTargetPos, targetPlayer.EyePos)
	}

	isNewTick := !a.HasPrevSample || lookDelta > 0.005 || posDelta > 0.005 || enemyChanged

	var tickDt float32
	if isNewTick {
		if !a.LastTickTime.IsZero() {
			tickDt = float32(now.Sub(a.LastTickTime).Seconds())
			if tickDt > 0.15 {
				tickDt = 0.15
			}
		}
		a.LastTickTime = now
		a.PrevTargetLook = targetPlayer.LookDir
		a.PrevTargetPos = targetPlayer.EyePos
		a.HasPrevSample = true
		if closestEnemy != nil {
			a.PrevEnemyPos = enemyPos
			a.PrevEnemyID = closestEnemy.ID
		} else {
			a.PrevEnemyID = -1
		}
	}

	if isNewTick && closestEnemy != nil && closestDist >= 1.5 && closestDist <= 220.0 {
		tick := AimTick{
			Time:      now,
			LookDir:   targetPlayer.LookDir,
			EnemyID:   closestEnemy.ID,
			EnemyName: closestEnemy.Name,
			EnemyDist: closestDist,
			Angle:     minAngle,
			EnemyPos:  enemyPos,
		}
		a.Ticks = append(a.Ticks, tick)
		if len(a.Ticks) > 40 {
			a.Ticks = a.Ticks[len(a.Ticks)-40:]
		}
		a.CheckSnap(now, targetPlayer.Name)
	}

	a.UpdateLock(now, isNewTick, tickDt, targetPlayer, closestEnemy, minAngle, closestDist)
}

func (a *AimAnalyzer) CheckSnap(now time.Time, targetName string) {
	n := len(a.Ticks)
	if n < 2 {
		return
	}
	curTick := a.Ticks[n-1]
	if curTick.Angle > 1.5 || curTick.EnemyDist < 2.0 || curTick.EnemyDist > 200.0 {
		return
	}

	bestIdx := -1
	maxDelta := float32(0)
	bestSpeed := float32(0)

	minLookback := n - 12
	if minLookback < 0 {
		minLookback = 0
	}

	for i := n - 2; i >= minLookback; i-- {
		prev := a.Ticks[i]
		if prev.EnemyID != curTick.EnemyID {
			continue
		}
		dt := curTick.Time.Sub(prev.Time)
		if dt <= 0 || dt > 550*time.Millisecond {
			continue
		}
		if prev.Angle < 3.0 {
			continue
		}
		delta := prev.Angle - curTick.Angle
		if delta < 2.5 {
			continue
		}
		dtSec := float32(dt.Seconds())
		if dtSec < 0.01 {
			dtSec = 0.01
		}
		angVel := delta / dtSec
		if angVel < 15.0 {
			continue
		}
		if delta > maxDelta {
			maxDelta = delta
			bestSpeed = angVel
			bestIdx = i
		}
	}

	if bestIdx >= 0 {
		prevTick := a.Ticks[bestIdx]
		ticksCount := (n - 1) - bestIdx

		if curTick.EnemyID == a.LastSnapEnemyID && now.Sub(a.LastSnapTime) < 500*time.Millisecond {
			return
		}

		a.SnapCount++
		if maxDelta > a.MaxSnapAngle {
			a.MaxSnapAngle = maxDelta
		}
		a.LastSnapText = fmt.Sprintf("%.2f° -> %.2f°", prevTick.Angle, curTick.Angle)
		a.LastSnapTime = now
		a.LastSnapEnemyID = curTick.EnemyID

		dist := int(math.Round(float64(curTick.EnemyDist)))
		logLine := fmt.Sprintf("[%s] [SNAP] %s -> %s: %.2f° -> %.2f° (delta +%.2f° in %d ticks, %.0f°/s, dist %dm)\n",
			now.Format("15:04:05"), targetName, curTick.EnemyName, prevTick.Angle, curTick.Angle, maxDelta, ticksCount, bestSpeed, dist)
		a.writeLog(logLine)
	}
}

func (a *AimAnalyzer) startLock(now time.Time, target *game.PlayerInfo, enemy *game.PlayerInfo, angle, dist float32) {
	ePos := EnemyTrackPos(enemy)
	a.IsLocking = true
	a.LockStartTime = now
	a.LockEnemyID = enemy.ID
	a.LockEnemyName = enemy.Name
	a.LockEnemyDist = dist
	a.LockStartPos = ePos
	a.LockPrevEnemyPos = ePos
	a.LockStartTargetPos = target.EyePos
	a.LockPrevTargetLook = target.LookDir
	a.LockMaxMoved = 0
	a.LockEnemyPath = 0
	a.LockTargetMoved = 0
	a.LockTargetAimMoved = 0
	a.LockActiveDuration = 0
	a.LockActiveTicks = 1
	a.LockAngles = []float32{angle}
	a.LockMissFrames = 0
	a.CurrentLockDuration = 0
}

func (a *AimAnalyzer) UpdateLock(now time.Time, isNewTick bool, tickDt float32, target *game.PlayerInfo, enemy *game.PlayerInfo, angle float32, dist float32) {
	if enemy == nil || !enemy.IsAlive || angle > 1.8 || dist < 1.5 || dist > 250.0 {
		if a.IsLocking {
			a.LockMissFrames++
			if a.LockMissFrames > 3 || enemy == nil || !enemy.IsAlive {
				a.FinalizeLock(now, target.Name)
			}
		}
		return
	}

	a.LockMissFrames = 0
	if !a.IsLocking {
		if isNewTick {
			a.startLock(now, target, enemy, angle, dist)
		}
		return
	}

	if enemy.ID != a.LockEnemyID {
		a.FinalizeLock(now, target.Name)
		if isNewTick {
			a.startLock(now, target, enemy, angle, dist)
		}
		return
	}

	// Only advance lock stats on active game ticks (prevents paused-demo 49s locks).
	if !isNewTick {
		return
	}

	ePos := EnemyTrackPos(enemy)
	a.LockEnemyDist = dist
	a.LockActiveTicks++
	a.LockActiveDuration += tickDt
	a.CurrentLockDuration = a.LockActiveDuration

	if angle <= 1.5 {
		a.LockAngles = append(a.LockAngles, angle)
	}

	stepEnemy := math3d.Vec3Dist(a.LockPrevEnemyPos, ePos)
	if stepEnemy > 0.01 && stepEnemy < 15.0 {
		a.LockEnemyPath += stepEnemy
	}
	a.LockPrevEnemyPos = ePos

	moved := math3d.Vec3Dist(a.LockStartPos, ePos)
	if moved > a.LockMaxMoved && moved < 100.0 {
		a.LockMaxMoved = moved
	}

	tMoved := math3d.Vec3Dist(a.LockStartTargetPos, target.EyePos)
	if tMoved > a.LockTargetMoved && tMoved < 100.0 {
		a.LockTargetMoved = tMoved
	}

	aimStep := math3d.AngleBetween(a.LockPrevTargetLook, target.LookDir)
	if aimStep > 0.01 && aimStep < 30.0 {
		a.LockTargetAimMoved += aimStep
	}
	a.LockPrevTargetLook = target.LookDir
}

func (a *AimAnalyzer) FinalizeLock(now time.Time, targetName string) {
	if !a.IsLocking {
		return
	}
	duration := a.LockActiveDuration
	if duration >= 0.40 && a.LockActiveTicks >= 5 && len(a.LockAngles) >= 4 && a.LockEnemyDist >= 1.5 && a.LockEnemyDist <= 250.0 {
		var sum float32
		for _, ang := range a.LockAngles {
			sum += ang
		}
		avgAngle := sum / float32(len(a.LockAngles))

		// Filter out zero-movement / static-target locks that pollute logs:
		// Require genuine tracking of a moving enemy (or strafing target actively rotating aim).
		enemyMoving := a.LockMaxMoved >= 0.45 || a.LockEnemyPath >= 0.75
		aimTracking := a.LockTargetAimMoved >= 0.8
		targetStrafeLock := a.LockTargetMoved >= 1.0 && a.LockTargetAimMoved >= 1.0 && avgAngle <= 1.2

		if (enemyMoving && aimTracking) || targetStrafeLock {
			a.LockCount++
			logLine := fmt.Sprintf("[%s] [LOCK] %s -> %s: avg %.2f° for %.2fs (enemy moved %.1fm, aim rot %.1f°, dist %.0fm)\n",
				now.Format("15:04:05"), targetName, a.LockEnemyName, avgAngle, duration, a.LockMaxMoved, a.LockTargetAimMoved, a.LockEnemyDist)
			a.writeLog(logLine)
		}
	}
	a.clearLockState()
}

package ui

import (
	"fmt"
	"math"
	"time"
	"unsafe"

	"demoanalyzer/internal/aim"
	"demoanalyzer/internal/game"
	"demoanalyzer/internal/math3d"
)

func RenderAlignmentFrame(hdc uintptr, gdi *GDICache, curW, curH int32) {
	procSelectObject.Call(hdc, gdi.PenGreenBorder)
	procSelectObject.Call(hdc, gdi.NullBrush)
	procRectangle.Call(hdc, 0, 0, uintptr(curW), uintptr(curH))
}

// RenderPOVCrosshair draws a crisp center crosshair during active First-Person POV mode.
func RenderPOVCrosshair(hdc uintptr, gdi *GDICache, curW, curH int32, uiScale float32) {
	cx := curW / 2
	cy := curH / 2
	gap := math3d.ScaleI32(4, uiScale)
	arm := math3d.ScaleI32(10, uiScale)
	if gap < 3 {
		gap = 3
	}
	if arm < 7 {
		arm = 7
	}

	drawCross := func(ox, oy int32, pen uintptr) {
		procSelectObject.Call(hdc, pen)
		// Left
		procMoveToEx.Call(hdc, uintptr(cx-gap-arm+ox), uintptr(cy+oy), 0)
		procLineTo.Call(hdc, uintptr(cx-gap+ox), uintptr(cy+oy))
		// Right
		procMoveToEx.Call(hdc, uintptr(cx+gap+ox), uintptr(cy+oy), 0)
		procLineTo.Call(hdc, uintptr(cx+gap+arm+ox), uintptr(cy+oy))
		// Top
		procMoveToEx.Call(hdc, uintptr(cx+ox), uintptr(cy-gap-arm+oy), 0)
		procLineTo.Call(hdc, uintptr(cx+ox), uintptr(cy-gap+oy))
		// Bottom
		procMoveToEx.Call(hdc, uintptr(cx+ox), uintptr(cy+gap+oy), 0)
		procLineTo.Call(hdc, uintptr(cx+ox), uintptr(cy+gap+arm+oy))
	}

	drawCross(1, 1, gdi.PenShadow)
	drawCross(0, 0, gdi.PenCrosshair)

	// Center 1px pip
	procSelectObject.Call(hdc, gdi.PenCrosshair)
	procMoveToEx.Call(hdc, uintptr(cx), uintptr(cy), 0)
	procLineTo.Call(hdc, uintptr(cx+1), uintptr(cy+1))
}

// RenderLasers renders 1px laser beam / endpoint strictly for the spectated target.
// laserMode: 0 = Target Beam, 1 = Target Dot, 2 = Off
func RenderLasers(
	hdc uintptr, gdi *GDICache, uiScale float32,
	cam *math3d.CameraData,
	alivePlayers []game.PlayerInfo,
	hasSelectedTarget bool, selectedTargetID int32,
	laserMode int, laserLength float32,
	curW, curH int32, fovScale float32,
) {
	if laserMode >= 2 || !hasSelectedTarget || len(alivePlayers) == 0 {
		return
	}

	var target *game.PlayerInfo
	for i := range alivePlayers {
		if alivePlayers[i].ID == selectedTargetID {
			target = &alivePlayers[i]
			break
		}
	}
	if target == nil || !target.HasPose {
		return
	}

	screenW := float32(curW)
	screenH := float32(curH)

	p1 := target.EyePos
	p2 := math3d.Vector3{
		X: p1.X + target.LookDir.X*laserLength,
		Y: p1.Y + target.LookDir.Y*laserLength,
		Z: p1.Z + target.LookDir.Z*laserLength,
	}

	penLine := gdi.PenTargetLaser
	brushDot := gdi.BrushTargetDot

	// Mode 0: Target Beam (1px line from EyePos + start dot)
	if laserMode == 0 {
		s1, s2, okLine := cam.ProjectLine3D(p1, p2, screenW, screenH, fovScale)
		if okLine {
			procSelectObject.Call(hdc, penLine)
			procMoveToEx.Call(hdc, uintptr(s1.X), uintptr(s1.Y), 0)
			procLineTo.Call(hdc, uintptr(s2.X), uintptr(s2.Y))

			if sEye, okEye := cam.WorldToScreen(p1, screenW, screenH, fovScale); okEye {
				if sEye.X >= 0 && sEye.X < curW && sEye.Y >= 0 && sEye.Y < curH {
					procSelectObject.Call(hdc, brushDot)
					procEllipse.Call(hdc, uintptr(sEye.X-2), uintptr(sEye.Y-2), uintptr(sEye.X+3), uintptr(sEye.Y+3))
				}
			}
		}
	}

	// Mode 0 or 1: draw endpoint marker
	if sEnd, okEnd := cam.WorldToScreen(p2, screenW, screenH, fovScale); okEnd {
		if sEnd.X >= 0 && sEnd.X < curW && sEnd.Y >= 0 && sEnd.Y < curH {
			markerR := math3d.ScaleI32(4, uiScale)
			DrawDiamondMarker(hdc, sEnd.X, sEnd.Y, markerR, penLine, gdi.PenShadow, brushDot)
		}
	}
}

// RenderHelpPanel displays a centered dark card with all active hotkeys in Russian UTF-16.
func RenderHelpPanel(hdc uintptr, gdi *GDICache, curW, curH int32, uiScale float32) {
	cardW := math3d.ScaleI32(510, uiScale)
	cardH := math3d.ScaleI32(360, uiScale)
	if cardW > curW-40 {
		cardW = curW - 40
	}
	if cardH > curH-40 {
		cardH = curH - 40
	}

	x0 := (curW - cardW) / 2
	y0 := (curH - cardH) / 2
	x1 := x0 + cardW
	y1 := y0 + cardH

	rcCard := RECT{x0, y0, x1, y1}
	procFillRect.Call(hdc, uintptr(unsafe.Pointer(&rcCard)), gdi.HudBrush)

	// Border
	procSelectObject.Call(hdc, gdi.HudBorderPen)
	procSelectObject.Call(hdc, gdi.NullBrush)
	procRectangle.Call(hdc, uintptr(x0), uintptr(y0), uintptr(x1), uintptr(y1))

	padX := math3d.ScaleI32(20, uiScale)
	padY := math3d.ScaleI32(16, uiScale)
	rowH := math3d.ScaleI32(21, uiScale)

	// Title
	procSelectObject.Call(hdc, gdi.HFontBold)
	title := "Горячие клавиши"
	DrawTextShadow(hdc, title, x0+padX, y0+padY, RGB(220, 235, 255))

	yCur := y0 + padY + math3d.ScaleI32(30, uiScale)

	// Separator line
	procSelectObject.Call(hdc, gdi.HudBorderPen)
	procMoveToEx.Call(hdc, uintptr(x0+padX), uintptr(yCur), 0)
	procLineTo.Call(hdc, uintptr(x1-padX), uintptr(yCur))
	yCur += math3d.ScaleI32(10, uiScale)

	procSelectObject.Call(hdc, gdi.HFont)

	type keyHelp struct {
		key  string
		desc string
	}
	helps := []keyHelp{
		{"Tab", "Таблица игроков и переключение камеры"},
		{"PgUp / PgDn", "Следующий / предыдущий живой игрок"},
		{"F5", "Радар / миникарта (Все -> Обзор цели -> Выкл)"},
		{"F6", "Вид от 1-го лица (POV / Eye-Cam) Вкл/Выкл"},
		{"[ / ]", "Смещение POV вперёд (0.00..4.00м: пехота/техника)"},
		{"F7", "Лазер цели (Луч -> Точка -> Выкл)"},
		{"F8 / F9", "Длина лазера (-/+ 10м)"},
		{"F11", "Сброс статистики Aim-анализатора"},
		{"F12", "Полный экран без рамки (Borderless)"},
		{"Insert", "Скрыть / показать верхний HUD"},
		{"F1", "Показать / скрыть эту справку"},
		{"End", "Закрыть оверлей"},
	}

	keyColW := math3d.ScaleI32(110, uiScale)

	for _, h := range helps {
		DrawTextShadow(hdc, h.key, x0+padX, yCur, RGB(255, 215, 80))
		DrawTextShadow(hdc, "—  "+h.desc, x0+padX+keyColW, yCur, RGB(205, 220, 235))
		yCur += rowH
	}
}

func RenderHUD(
	hdc uintptr, gdi *GDICache, uiScale float32,
	curW int32,
	cam *math3d.CameraData,
	demoState game.DemoState,
	targetPlayer, closestEnemy *game.PlayerInfo,
	selectedTargetID int32, selectedTargetName string,
	minAngle, closestDist float32,
	analyzer *aim.AimAnalyzer,
	laserMode int, laserLength float32,
	radarMode int,
	povEnabled bool, povActive bool, povOffset float32,
	borderlessActive bool,
	borderlessMsg string, borderlessMsgUntil time.Time,
) {
	padX := math3d.ScaleI32(7, uiScale)
	padY := math3d.ScaleI32(5, uiScale)
	rowStep := math3d.ScaleI32(15, uiScale)
	hudX := math3d.ScaleI32(10, uiScale)
	hudY := math3d.ScaleI32(10, uiScale)

	camModeTag := "Free"
	if povEnabled {
		if povActive {
			camModeTag = fmt.Sprintf("POV(+%.2fm)", povOffset)
		} else {
			camModeTag = fmt.Sprintf("POV-WAIT(+%.2fm)", povOffset)
		}
	} else if demoState.DemoActive {
		if demoState.CameraMode != 0 {
			camModeTag = "Follow"
		}
	} else {
		camModeTag = "Off"
	}

	targetText := "Target: None"
	targetColor := RGB(255, 255, 255)
	if targetPlayer != nil {
		status := "LIVE"
		if !targetPlayer.IsAlive || !targetPlayer.HasPose {
			status = "WAITING RESPAWN"
			targetColor = RGB(255, 160, 100)
		} else if targetPlayer.InVehicle {
			status = "VEH"
		}
		targetText = fmt.Sprintf("[%d] %s T%d %s | %d/%d | Cam:%s",
			targetPlayer.ID, targetPlayer.Name, targetPlayer.Team, status,
			targetPlayer.Kills, targetPlayer.Deaths, camModeTag)
	} else if selectedTargetID >= 0 && selectedTargetName != "" {
		targetColor = RGB(255, 160, 100)
		targetText = fmt.Sprintf("[%d] %s [WAITING RESPAWN] | Cam:%s",
			selectedTargetID, selectedTargetName, camModeTag)
	} else {
		targetText = fmt.Sprintf("Target: None | Cam:%s", camModeTag)
	}

	showAimLine := targetPlayer != nil && targetPlayer.IsAlive && targetPlayer.HasPose &&
		closestEnemy != nil && minAngle <= 12.0 && closestDist <= 120.0

	var aimTargetStr, snapStatsStr, lockStr string
	var aimColor uint32
	if showAimLine {
		aimTargetStr = fmt.Sprintf("%s %.1f° (%.0fm)", closestEnemy.Name, minAngle, closestDist)
		if minAngle <= 1.5 {
			aimColor = RGB(255, 70, 70)
		} else if minAngle <= 5.0 {
			aimColor = RGB(255, 230, 0)
		} else {
			aimColor = RGB(195, 210, 225)
		}
		if analyzer.SnapCount > 0 || analyzer.LockCount > 0 {
			snapStatsStr = fmt.Sprintf(" | Snaps:%d Locks:%d", analyzer.SnapCount, analyzer.LockCount)
		}
		if analyzer.IsLocking && (analyzer.CurrentLockDuration >= 0.1 || minAngle <= 1.5) {
			lockStr = fmt.Sprintf(" [LOCK %.1fs]", analyzer.CurrentLockDuration)
		}
	}

	laserNames := []string{"Target Beam", "Target Dot", "Off"}
	lModeName := "Off"
	if laserMode >= 0 && laserMode < len(laserNames) {
		lModeName = laserNames[laserMode]
	}

	radarNames := []string{"All", "View", "Off"}
	rModeName := "Off"
	if radarMode >= 0 && radarMode < len(radarNames) {
		rModeName = radarNames[radarMode]
	}

	povTag := "OFF"
	if povEnabled {
		povTag = fmt.Sprintf("ON(+%.2fm)", povOffset)
	}

	statusRow := fmt.Sprintf("POV: %s | Laser: %s (%.0fm) | Radar: %s | [F1] Справка", povTag, lModeName, laserLength, rModeName)
	if borderlessActive {
		statusRow = fmt.Sprintf("POV: %s | Laser: %s (%.0fm) | Radar: %s | Borderless | [F1]", povTag, lModeName, laserLength, rModeName)
	}
	if borderlessMsg != "" && time.Now().Before(borderlessMsgUntil) {
		statusRow += " [" + borderlessMsg + "]"
	}

	procSelectObject.Call(hdc, gdi.HFontSmall)
	maxW := GetTextWidth(hdc, targetText)
	if showAimLine {
		if w := GetTextWidth(hdc, "Aim -> "+aimTargetStr+snapStatsStr+lockStr); w > maxW {
			maxW = w
		}
	}
	if w := GetTextWidth(hdc, statusRow); w > maxW {
		maxW = w
	}

	numRows := int32(2)
	if showAimLine {
		numRows = 3
	}
	hudW := maxW + padX*2
	if hudW < math3d.ScaleI32(240, uiScale) {
		hudW = math3d.ScaleI32(240, uiScale)
	}
	if hudW > curW-hudX*2 {
		hudW = curW - hudX*2
	}
	hudH := padY*2 + rowStep*numRows

	rcHud := RECT{hudX, hudY, hudX + hudW, hudY + hudH}
	procFillRect.Call(hdc, uintptr(unsafe.Pointer(&rcHud)), gdi.HudBrush)
	procSelectObject.Call(hdc, gdi.HudBorderPen)
	procSelectObject.Call(hdc, gdi.NullBrush)
	procRectangle.Call(hdc, uintptr(rcHud.Left), uintptr(rcHud.Top), uintptr(rcHud.Right), uintptr(rcHud.Bottom))

	yCur := hudY + padY
	DrawTextShadow(hdc, targetText, hudX+padX, yCur, targetColor)
	yCur += rowStep

	if showAimLine {
		aimX := hudX + padX
		DrawTextShadow(hdc, "Aim -> ", aimX, yCur, RGB(180, 230, 255))
		aimX += GetTextWidth(hdc, "Aim -> ")
		DrawTextShadow(hdc, aimTargetStr, aimX, yCur, aimColor)
		aimX += GetTextWidth(hdc, aimTargetStr)
		if snapStatsStr != "" {
			DrawTextShadow(hdc, snapStatsStr, aimX, yCur, RGB(210, 225, 240))
			aimX += GetTextWidth(hdc, snapStatsStr)
		}
		if lockStr != "" {
			DrawTextShadow(hdc, lockStr, aimX, yCur, RGB(255, 80, 60))
		}
		yCur += rowStep
	}

	DrawTextShadow(hdc, statusRow, hudX+padX, yCur, RGB(165, 185, 205))
}

// RenderRadar draws a compact 2D minimap in the top-right corner of the overlay.
// radarMode: 0 = Full Map, 1 = Target View, 2 = Off.
func RenderRadar(
	hdc uintptr, gdi *GDICache, uiScale float32,
	curW, curH int32,
	cam *math3d.CameraData,
	alivePlayers []game.PlayerInfo,
	targetPlayer *game.PlayerInfo,
	radarMode int,
) {
	if radarMode >= 2 {
		return
	}

	radarSize := math3d.ScaleI32(190, uiScale)
	margin := math3d.ScaleI32(10, uiScale)
	if curW < radarSize+margin*2 || curH < radarSize+margin*2 {
		return
	}

	rx0 := curW - radarSize - margin
	ry0 := margin
	rx1 := rx0 + radarSize
	ry1 := ry0 + radarSize
	rcx := rx0 + radarSize/2
	rcy := ry0 + radarSize/2

	// Background & border
	rcRadar := RECT{rx0, ry0, rx1, ry1}
	procFillRect.Call(hdc, uintptr(unsafe.Pointer(&rcRadar)), gdi.HudBrush)

	// Crosshairs
	procSelectObject.Call(hdc, gdi.PenRadarGrid)
	procMoveToEx.Call(hdc, uintptr(rx0+1), uintptr(rcy), 0)
	procLineTo.Call(hdc, uintptr(rx1-1), uintptr(rcy))
	procMoveToEx.Call(hdc, uintptr(rcx), uintptr(ry0+1), 0)
	procLineTo.Call(hdc, uintptr(rcx), uintptr(ry1-1))

	// Subtle ~90 deg forward FOV guide lines from center
	coneLen := float64(radarSize) * 0.42
	coneDx := int32(math.Round(coneLen * 0.70710678))
	coneDy := int32(math.Round(coneLen * 0.70710678))
	procSelectObject.Call(hdc, gdi.PenRadarFov)
	procMoveToEx.Call(hdc, uintptr(rcx), uintptr(rcy), 0)
	procLineTo.Call(hdc, uintptr(rcx-coneDx), uintptr(rcy-coneDy))
	procMoveToEx.Call(hdc, uintptr(rcx), uintptr(rcy), 0)
	procLineTo.Call(hdc, uintptr(rcx+coneDx), uintptr(rcy-coneDy))

	// Outer border
	procSelectObject.Call(hdc, gdi.HudBorderPen)
	procSelectObject.Call(hdc, gdi.NullBrush)
	procRectangle.Call(hdc, uintptr(rx0), uintptr(ry0), uintptr(rx1), uintptr(ry1))

	// Determine radar center and forward vector in XZ plane
	var centerPos math3d.Vector3
	hasCenter := false
	if targetPlayer != nil && targetPlayer.IsAlive && (targetPlayer.HasWorldPos || targetPlayer.HasPose) {
		if targetPlayer.HasWorldPos {
			centerPos = targetPlayer.WorldPos
		} else {
			centerPos = targetPlayer.EyePos
		}
		hasCenter = true
	} else if math3d.IsValidVec3(cam.Pos) && (cam.Pos.X != 0 || cam.Pos.Y != 0 || cam.Pos.Z != 0) {
		centerPos = cam.Pos
		hasCenter = true
	}

	var fwdX, fwdZ float32
	if targetPlayer != nil && targetPlayer.IsAlive && targetPlayer.HasPose {
		fwdX = targetPlayer.LookDir.X
		fwdZ = targetPlayer.LookDir.Z
	} else {
		fwdX = cam.ViewMatrix[0][2]
		fwdZ = cam.ViewMatrix[2][2]
	}
	fwdLen := float32(math.Hypot(float64(fwdX), float64(fwdZ)))
	if fwdLen < 1e-4 {
		fwdX, fwdZ = 0, 1
	} else {
		fwdX /= fwdLen
		fwdZ /= fwdLen
	}
	// Left-handed DirectX XZ right vector: Up(0,1,0) x Forward(fx,0,fz) = (fz, 0, -fx)
	rightX := fwdZ
	rightZ := -fwdX

	dotR := math3d.ScaleI32(3, uiScale)
	if dotR < 2 {
		dotR = 2
	}

	if hasCenter {
		const radarRange = float32(160.0)
		const viewRange = 100.0
		cosHalfCone := math.Cos(55.0 * math.Pi / 180.0) // 110 deg forward vision cone

		innerPad := dotR + 2
		usableHalf := float32(radarSize/2 - innerPad)
		minX, maxX := rx0+innerPad, rx1-innerPad
		minY, maxY := ry0+innerPad, ry1-innerPad

		for i := range alivePlayers {
			p := &alivePlayers[i]
			if !p.HasWorldPos && !p.HasPose {
				continue
			}
			if targetPlayer != nil && p.ID == targetPlayer.ID {
				continue
			}

			pPos := p.WorldPos
			if !p.HasWorldPos {
				pPos = p.EyePos
			}

			dx := pPos.X - centerPos.X
			dz := pPos.Z - centerPos.Z
			localRight := dx*rightX + dz*rightZ
			localFwd := dx*fwdX + dz*fwdZ

			isAlly := p.Team == 1
			if targetPlayer != nil {
				isAlly = p.Team == targetPlayer.Team
			}

			if radarMode == 1 && !isAlly {
				dist2D := math.Hypot(float64(dx), float64(dz))
				inRange := dist2D <= viewRange
				inCone := dist2D > 0.01 && (float64(localFwd)/dist2D) >= cosHalfCone
				if !inRange && !inCone {
					continue
				}
			}

			px := rcx + int32(math.Round(float64(localRight/radarRange*usableHalf)))
			py := rcy - int32(math.Round(float64(localFwd/radarRange*usableHalf)))
			if px < minX {
				px = minX
			} else if px > maxX {
				px = maxX
			}
			if py < minY {
				py = minY
			} else if py > maxY {
				py = maxY
			}

			if isAlly {
				procSelectObject.Call(hdc, gdi.PenRadarAlly)
				procSelectObject.Call(hdc, gdi.BrushRadarAlly)
			} else {
				procSelectObject.Call(hdc, gdi.PenRadarEnemy)
				procSelectObject.Call(hdc, gdi.BrushRadarEnemy)
			}
			procEllipse.Call(hdc, uintptr(px-dotR), uintptr(py-dotR), uintptr(px+dotR+1), uintptr(py+dotR+1))
		}
	}

	// Center watched Target yellow dot
	centerR := dotR + 1
	procSelectObject.Call(hdc, gdi.PenRadarTarget)
	procSelectObject.Call(hdc, gdi.BrushRadarTarget)
	procEllipse.Call(hdc, uintptr(rcx-centerR), uintptr(rcy-centerR), uintptr(rcx+centerR+1), uintptr(rcy+centerR+1))

	// Subtle mode label in top-left of radar
	modeTag := "ALL"
	if radarMode == 1 {
		modeTag = "VIEW"
	}
	procSelectObject.Call(hdc, gdi.HFontSmall)
	tagPad := math3d.ScaleI32(5, uiScale)
	DrawTextShadow(hdc, modeTag, rx0+tagPad, ry0+tagPad-1, RGB(150, 170, 190))
}

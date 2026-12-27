import React, { useCallback, useEffect, useRef, useState } from 'react';
import type {
  HighlightedEvent,
  InterpolatedPlayer,
  LayerToggles,
  MatchReplayData,
  PlayerMeta,
} from '../types/replay';
import {
  computeActionCameraFit,
  mapUVToWorld,
  sampleInterpolatedFrame,
  worldToMapUV,
} from '../utils/replayEngine';

interface ReplayCanvasProps {
  data: MatchReplayData;
  playerMap: Map<number, PlayerMeta>;
  currentTimeRef: React.MutableRefObject<number>;
  layers: LayerToggles;
  selectedPlayerId: number | null;
  highlightedEvent: HighlightedEvent | null;
  onSelectPlayer: (playerId: number | null) => void;
}

interface ViewTransform {
  centerU: number;
  centerV: number;
  zoom: number;
}

interface HoverInfo {
  player: InterpolatedPlayer;
  screenX: number;
  screenY: number;
}

function teamColors(team: number): { main: string; glow: string; cone: string; label: string } {
  if (team === 1) {
    return {
      main: '#38bdf8',
      glow: 'rgba(56, 189, 248, 0.45)',
      cone: 'rgba(56, 189, 248, 0.20)',
      label: 'Team 1 (EU)',
    };
  }
  if (team === 2) {
    return {
      main: '#f97316',
      glow: 'rgba(249, 115, 22, 0.45)',
      cone: 'rgba(249, 115, 22, 0.20)',
      label: 'Team 2 (PAC)',
    };
  }
  return {
    main: '#94a3b8',
    glow: 'rgba(148, 163, 184, 0.35)',
    cone: 'rgba(148, 163, 184, 0.16)',
    label: 'Neutral',
  };
}

function eventColor(type: string): string {
  if (type === 'KILL') return '#f43f5e';
  if (type === 'SNAP') return '#f59e0b';
  return '#e879f9';
}

export const ReplayCanvas: React.FC<ReplayCanvasProps> = ({
  data,
  playerMap,
  currentTimeRef,
  layers,
  selectedPlayerId,
  highlightedEvent,
  onSelectPlayer,
}) => {
  const containerRef = useRef<HTMLDivElement | null>(null);
  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const mapFileInputRef = useRef<HTMLInputElement | null>(null);

  const [view, setView] = useState<ViewTransform>(() => computeActionCameraFit(data));
  const [hovered, setHovered] = useState<HoverInfo | null>(null);
  const [cursorWorld, setCursorWorld] = useState<{ x: number; z: number } | null>(null);

  const mapImageRef = useRef<HTMLImageElement | null>(null);
  const viewRef = useRef<ViewTransform>(view);
  const dataRef = useRef(data);
  const playerMapRef = useRef(playerMap);
  const layersRef = useRef(layers);
  const selectedIdRef = useRef(selectedPlayerId);
  const highlightedEventRef = useRef(highlightedEvent);
  const hoveredIdRef = useRef<number | null>(null);
  const lastRenderedPlayersRef = useRef<Array<{ player: InterpolatedPlayer; sx: number; sy: number }>>([]);
  const customMapUrlRef = useRef<string | null>(null);

  // Dragging state
  const dragRef = useRef<{
    active: boolean;
    moved: boolean;
    startX: number;
    startY: number;
    startCenterU: number;
    startCenterV: number;
  }>({
    active: false,
    moved: false,
    startX: 0,
    startY: 0,
    startCenterU: 0.5,
    startCenterV: 0.5,
  });

  useEffect(() => { viewRef.current = view; }, [view]);
  useEffect(() => { dataRef.current = data; }, [data]);
  useEffect(() => { playerMapRef.current = playerMap; }, [playerMap]);
  useEffect(() => { layersRef.current = layers; }, [layers]);
  useEffect(() => { selectedIdRef.current = selectedPlayerId; }, [selectedPlayerId]);
  useEffect(() => { highlightedEventRef.current = highlightedEvent; }, [highlightedEvent]);

  // Refit view when a new match is loaded
  useEffect(() => {
    const fit = computeActionCameraFit(data);
    setView(fit);
    viewRef.current = fit;
  }, [data]);

  // Attempt to load optional background minimap image from /maps/<mapName>.png
  useEffect(() => {
    let cancelled = false;
    mapImageRef.current = null;

    if (customMapUrlRef.current) {
      URL.revokeObjectURL(customMapUrlRef.current);
      customMapUrlRef.current = null;
    }

    const base = import.meta.env.BASE_URL;
    const candidates = Array.from(new Set([
      `${base}maps/${data.mapName}.png`,
      `${base}maps/${data.mapName.toLowerCase()}.png`,
    ]));

    const tryLoad = (index: number) => {
      if (cancelled || index >= candidates.length) return;
      const img = new Image();
      img.onload = () => {
        if (!cancelled) {
          mapImageRef.current = img;
        }
      };
      img.onerror = () => {
        tryLoad(index + 1);
      };
      img.src = candidates[index];
    };

    tryLoad(0);
    return () => {
      cancelled = true;
    };
  }, [data.mapName]);

  const handleCustomMapUpload = useCallback((e: React.ChangeEvent<HTMLInputElement>) => {
    const file = e.target.files?.[0];
    if (!file) return;
    if (customMapUrlRef.current) {
      URL.revokeObjectURL(customMapUrlRef.current);
    }
    const url = URL.createObjectURL(file);
    customMapUrlRef.current = url;
    const img = new Image();
    img.onload = () => {
      mapImageRef.current = img;
    };
    img.src = url;
    e.target.value = '';
  }, []);

  const getMapMetrics = useCallback((width: number, height: number, v: ViewTransform) => {
    const baseSize = Math.max(120, Math.min(width, height) - 32);
    const scale = baseSize * v.zoom;
    const originX = width * 0.5 - v.centerU * scale;
    const originY = height * 0.5 - v.centerV * scale;
    return { baseSize, scale, originX, originY };
  }, []);

  // Main 60 FPS requestAnimationFrame render loop
  useEffect(() => {
    let rafId = 0;

    const render = (nowMs: number) => {
      const canvas = canvasRef.current;
      const container = containerRef.current;
      if (!canvas || !container) {
        rafId = requestAnimationFrame(render);
        return;
      }

      const rect = container.getBoundingClientRect();
      const width = Math.max(1, Math.floor(rect.width));
      const height = Math.max(1, Math.floor(rect.height));
      const dpr = Math.min(window.devicePixelRatio || 1, 2);

      if (canvas.width !== Math.floor(width * dpr) || canvas.height !== Math.floor(height * dpr)) {
        canvas.width = Math.floor(width * dpr);
        canvas.height = Math.floor(height * dpr);
      }

      const ctx = canvas.getContext('2d');
      if (!ctx) {
        rafId = requestAnimationFrame(render);
        return;
      }

      ctx.save();
      ctx.scale(dpr, dpr);

      const curData = dataRef.current;
      const curView = viewRef.current;
      const curLayers = layersRef.current;
      const curTime = currentTimeRef.current;
      const bounds = curData.worldBounds;
      const spanX = bounds.maxX - bounds.minX || 1024;
      const spanZ = bounds.maxZ - bounds.minZ || 1024;

      const { scale, originX, originY } = getMapMetrics(width, height, curView);
      const pxPerMeterX = scale / spanX;
      const pxPerMeterZ = scale / spanZ;
      const pxPerMeter = (pxPerMeterX + pxPerMeterZ) * 0.5;

      const worldToScreen = (wx: number, wz: number): [number, number] => {
        const { u, v } = worldToMapUV(wx, wz, bounds);
        return [originX + u * scale, originY + v * scale];
      };

      // 1. Canvas backdrop
      ctx.fillStyle = '#070b11';
      ctx.fillRect(0, 0, width, height);

      // Map square bounds
      ctx.save();
      ctx.beginPath();
      ctx.rect(originX, originY, scale, scale);
      ctx.clip();

      // 2. Background minimap PNG or tactical military grid fallback
      const mapImg = mapImageRef.current;
      if (curLayers.showMapImage && mapImg && mapImg.complete && mapImg.naturalWidth > 0) {
        ctx.fillStyle = '#0a1019';
        ctx.fillRect(originX, originY, scale, scale);
        ctx.globalAlpha = 0.85;
        ctx.drawImage(mapImg, originX, originY, scale, scale);
        ctx.globalAlpha = 1;
        // Subtle tactical tint overlay for marker contrast
        ctx.fillStyle = 'rgba(6, 11, 18, 0.24)';
        ctx.fillRect(originX, originY, scale, scale);
      } else {
        // Tactical dark radar grid
        const bgGrad = ctx.createRadialGradient(
          originX + scale * 0.5,
          originY + scale * 0.5,
          scale * 0.05,
          originX + scale * 0.5,
          originY + scale * 0.5,
          scale * 0.72,
        );
        bgGrad.addColorStop(0, '#0f1824');
        bgGrad.addColorStop(1, '#091019');
        ctx.fillStyle = bgGrad;
        ctx.fillRect(originX, originY, scale, scale);

        // Minor grid (every 64m or 32m when zoomed in)
        const minorStep = curView.zoom >= 2.2 ? 32 : 64;
        const majorStep = 128;

        ctx.lineWidth = 1;
        for (let wx = Math.ceil(bounds.minX / minorStep) * minorStep; wx <= bounds.maxX; wx += minorStep) {
          const [sx] = worldToScreen(wx, 0);
          const isMajor = Math.abs(wx % majorStep) < 0.01;
          const isOrigin = Math.abs(wx) < 0.01;
          ctx.strokeStyle = isOrigin
            ? 'rgba(56, 189, 248, 0.22)'
            : isMajor
              ? 'rgba(100, 130, 165, 0.19)'
              : 'rgba(71, 95, 125, 0.09)';
          ctx.beginPath();
          ctx.moveTo(sx, originY);
          ctx.lineTo(sx, originY + scale);
          ctx.stroke();
        }
        for (let wz = Math.ceil(bounds.minZ / minorStep) * minorStep; wz <= bounds.maxZ; wz += minorStep) {
          const [, sy] = worldToScreen(0, wz);
          const isMajor = Math.abs(wz % majorStep) < 0.01;
          const isOrigin = Math.abs(wz) < 0.01;
          ctx.strokeStyle = isOrigin
            ? 'rgba(56, 189, 248, 0.22)'
            : isMajor
              ? 'rgba(100, 130, 165, 0.19)'
              : 'rgba(71, 95, 125, 0.09)';
          ctx.beginPath();
          ctx.moveTo(originX, sy);
          ctx.lineTo(originX + scale, sy);
          ctx.stroke();
        }

        // Tactical sector labels (A1..H8)
        const sectors = 8;
        const cellPx = scale / sectors;
        if (cellPx >= 44) {
          ctx.font = '600 10px ui-monospace, SFMono-Regular, Menlo, monospace';
          ctx.fillStyle = 'rgba(148, 163, 184, 0.24)';
          ctx.textAlign = 'left';
          ctx.textBaseline = 'top';
          for (let row = 0; row < sectors; row++) {
            const letter = String.fromCharCode(65 + row);
            for (let col = 0; col < sectors; col++) {
              const cx = originX + col * cellPx + 5;
              const cy = originY + row * cellPx + 4;
              if (cx > -40 && cx < width && cy > -20 && cy < height) {
                ctx.fillText(`${letter}${col + 1}`, cx, cy);
              }
            }
          }
        }
      }

      // 3. Optional Kill Heatmap layer
      if (curLayers.showHeatmap) {
        const heatRadius = Math.max(16, Math.min(54, 24 * pxPerMeter));
        ctx.save();
        ctx.globalCompositeOperation = 'lighter';
        for (const ev of curData.events) {
          if (ev.type !== 'KILL') continue;
          const [hx, hy] = worldToScreen(ev.x, ev.z);
          if (hx < -heatRadius || hx > width + heatRadius || hy < -heatRadius || hy > height + heatRadius) {
            continue;
          }
          const grad = ctx.createRadialGradient(hx, hy, 1, hx, hy, heatRadius);
          grad.addColorStop(0, 'rgba(244, 63, 94, 0.34)');
          grad.addColorStop(0.42, 'rgba(249, 115, 22, 0.18)');
          grad.addColorStop(0.75, 'rgba(250, 204, 21, 0.07)');
          grad.addColorStop(1, 'rgba(250, 204, 21, 0)');
          ctx.fillStyle = grad;
          ctx.beginPath();
          ctx.arc(hx, hy, heatRadius, 0, Math.PI * 2);
          ctx.fill();
        }
        ctx.restore();
      }

      ctx.restore(); // end map square clip

      // Crisp map border
      ctx.strokeStyle = 'rgba(56, 189, 248, 0.28)';
      ctx.lineWidth = 1.5;
      ctx.strokeRect(originX, originY, scale, scale);

      // Sample interpolated 60 FPS frame
      const frame = sampleInterpolatedFrame(curData, playerMapRef.current, curTime);
      const pulsePhase = (nowMs % 2400) / 2400; // 0..1 smooth pulse

      // 4. Active UAV / Sonar / Radar rings
      if (curLayers.showUavs && frame.uavs.length > 0) {
        for (const uav of frame.uavs) {
          const [ux, uy] = worldToScreen(uav.x, uav.z);
          const radPx = Math.max(6, uav.r * pxPerMeter);
          const isSonar = uav.type === 'sonar';
          const isRadar = uav.type === 'radar';

          let strokeRgb = '251, 191, 36';
          if (uav.team === 1) strokeRgb = isSonar ? '45, 212, 191' : '56, 189, 248';
          else if (uav.team === 2) strokeRgb = isSonar ? '251, 113, 133' : '249, 115, 22';

          // Translucent coverage zone fill
          ctx.fillStyle = `rgba(${strokeRgb}, 0.09)`;
          ctx.beginPath();
          ctx.arc(ux, uy, radPx, 0, Math.PI * 2);
          ctx.fill();

          // Expanding pulse wave inside ring
          const pulseR = Math.max(2, radPx * pulsePhase);
          const pulseAlpha = (1 - pulsePhase) * 0.42;
          ctx.strokeStyle = `rgba(${strokeRgb}, ${pulseAlpha.toFixed(3)})`;
          ctx.lineWidth = 1.5;
          ctx.beginPath();
          ctx.arc(ux, uy, pulseR, 0, Math.PI * 2);
          ctx.stroke();

          // Outer boundary ring
          ctx.save();
          if (isSonar) {
            ctx.setLineDash([5, 4]);
          }
          ctx.strokeStyle = `rgba(${strokeRgb}, 0.78)`;
          ctx.lineWidth = 1.5;
          ctx.beginPath();
          ctx.arc(ux, uy, radPx, 0, Math.PI * 2);
          ctx.stroke();
          ctx.restore();

          // Center beacon & compact tag
          ctx.fillStyle = `rgba(${strokeRgb}, 0.95)`;
          ctx.beginPath();
          ctx.arc(ux, uy, 2.8, 0, Math.PI * 2);
          ctx.fill();

          const tag = isSonar ? 'SONAR' : isRadar ? 'RADAR' : 'UAV';
          ctx.font = '700 9px ui-monospace, SFMono-Regular, Menlo, monospace';
          ctx.textAlign = 'center';
          ctx.textBaseline = 'bottom';
          ctx.fillStyle = 'rgba(0, 0, 0, 0.75)';
          ctx.fillText(tag, ux + 1, uy - 5);
          ctx.fillStyle = `rgba(${strokeRgb}, 0.95)`;
          ctx.fillText(tag, ux, uy - 6);
        }
      }

      // Build screen lookup for players (for event connector lines & hover hit-testing)
      const renderedPlayers: Array<{ player: InterpolatedPlayer; sx: number; sy: number }> = [];
      const playerScreenMap = new Map<number, { player: InterpolatedPlayer; sx: number; sy: number }>();

      for (const p of frame.players) {
        if (!p.alive) continue;
        const [sx, sy] = worldToScreen(p.x, p.z);
        const entry = { player: p, sx, sy };
        renderedPlayers.push(entry);
        playerScreenMap.set(p.id, entry);
      }
      lastRenderedPlayersRef.current = renderedPlayers;

      // 5. Recent & highlighted event visual callouts (behind player markers)
      const hlEv = highlightedEventRef.current;
      const activeEvents: Array<{ ev: typeof curData.events[number]; age: number; pinned: boolean }> = [];
      for (const ev of curData.events) {
        const age = curTime - ev.t;
        const isPinned = hlEv !== null && hlEv.event === ev;
        if (isPinned && Math.abs(age) <= 3.5) {
          activeEvents.push({ ev, age, pinned: true });
        } else if (age >= -0.15 && age <= 1.35) {
          activeEvents.push({ ev, age, pinned: false });
        }
      }

      for (const { ev, age, pinned } of activeEvents) {
        const col = eventColor(ev.type);
        const fade = pinned ? 1 : Math.max(0, 1 - Math.max(0, age) / 1.35);
        const [ex, ey] = worldToScreen(ev.x, ev.z);

        // Draw actor -> target engagement beam when both exist in current frame
        const actorEntry = playerScreenMap.get(ev.actorId);
        const targetEntry = playerScreenMap.get(ev.targetId);
        if (actorEntry && targetEntry) {
          ctx.save();
          ctx.globalAlpha = 0.85 * fade;
          ctx.strokeStyle = col;
          ctx.lineWidth = pinned ? 2.2 : 1.5;
          ctx.setLineDash(ev.type === 'KILL' ? [] : [5, 4]);
          ctx.beginPath();
          ctx.moveTo(actorEntry.sx, actorEntry.sy);
          ctx.lineTo(targetEntry.sx, targetEntry.sy);
          ctx.stroke();
          ctx.restore();
        }

        // Pulsing ring at event location
        const ringR = pinned
          ? 12 + Math.sin(nowMs * 0.008) * 3.5
          : 7 + Math.max(0, age) * 14;
        ctx.save();
        ctx.globalAlpha = 0.9 * fade;
        ctx.strokeStyle = col;
        ctx.lineWidth = pinned ? 2.2 : 1.6;
        ctx.beginPath();
        ctx.arc(ex, ey, ringR, 0, Math.PI * 2);
        ctx.stroke();

        // Small X mark for kills
        if (ev.type === 'KILL') {
          const s = 4;
          ctx.beginPath();
          ctx.moveTo(ex - s, ey - s);
          ctx.lineTo(ex + s, ey + s);
          ctx.moveTo(ex + s, ey - s);
          ctx.lineTo(ex - s, ey + s);
          ctx.stroke();
        }
        ctx.restore();
      }

      // 6. Directional View Cones
      if (curLayers.showCones) {
        for (const { player: p, sx, sy } of renderedPlayers) {
          const dirLen = Math.hypot(p.dx, p.dz);
          if (dirLen < 0.05) continue;

          // BF2142 +X -> +screenX, +Z -> -screenY
          const angle = Math.atan2(-p.dz, p.dx);
          const isZoomed = p.zoom > 0.04 && p.zoom < 0.8;
          const zoomIntensity = isZoomed ? Math.min(1, (0.8 - p.zoom) / 0.55) : 0;

          // Narrow and lengthen cone when zoomed (ADS / scoped)
          const halfSpread = isZoomed
            ? (0.28 - zoomIntensity * 0.14) // ~16 deg down to ~8 deg
            : 0.44; // ~25 deg hipfire
          const worldLen = isZoomed ? (46 + zoomIntensity * 34) : 26;
          const coneLenPx = Math.max(
            isZoomed ? 34 : 18,
            Math.min(isZoomed ? 140 : 66, worldLen * pxPerMeter),
          );

          const tc = teamColors(p.team);
          const grad = ctx.createRadialGradient(sx, sy, 2, sx, sy, coneLenPx);
          if (isZoomed) {
            grad.addColorStop(0, p.team === 1 ? 'rgba(125, 211, 252, 0.46)' : 'rgba(253, 186, 116, 0.46)');
            grad.addColorStop(0.65, p.team === 1 ? 'rgba(56, 189, 248, 0.18)' : 'rgba(249, 115, 22, 0.18)');
            grad.addColorStop(1, 'rgba(0, 0, 0, 0)');
          } else {
            grad.addColorStop(0, tc.cone);
            grad.addColorStop(1, 'rgba(0, 0, 0, 0)');
          }

          ctx.fillStyle = grad;
          ctx.beginPath();
          ctx.moveTo(sx, sy);
          ctx.arc(sx, sy, coneLenPx, angle - halfSpread, angle + halfSpread);
          ctx.closePath();
          ctx.fill();

          // Crisp sightline when zoomed/ADS
          if (isZoomed) {
            ctx.strokeStyle = p.team === 1 ? 'rgba(186, 230, 253, 0.65)' : 'rgba(254, 215, 170, 0.65)';
            ctx.lineWidth = 1.15;
            ctx.beginPath();
            ctx.moveTo(sx, sy);
            ctx.lineTo(sx + Math.cos(angle) * coneLenPx, sy + Math.sin(angle) * coneLenPx);
            ctx.stroke();
          }
        }
      }

      // 7. Player Markers
      const selId = selectedIdRef.current;
      const hovId = hoveredIdRef.current;
      const hlActorId = hlEv ? hlEv.actorId : -1;
      const hlTargetId = hlEv ? hlEv.targetId : -1;

      for (const { player: p, sx, sy } of renderedPlayers) {
        const tc = teamColors(p.team);
        const isSelected = p.id === selId;
        const isHovered = p.id === hovId;
        const isEvActor = p.id === hlActorId && hlEv !== null && Math.abs(curTime - hlEv.event.t) <= 3.5;
        const isEvTarget = p.id === hlTargetId && hlEv !== null && Math.abs(curTime - hlEv.event.t) <= 3.5;

        const baseRadius = p.veh ? 6.5 : 5;
        const radius = isSelected || isHovered ? baseRadius + 1.5 : baseRadius;

        // Selection / hover / event highlight halo
        if (isSelected || isHovered || isEvActor || isEvTarget) {
          const haloCol = isEvTarget
            ? '#f43f5e'
            : isEvActor
              ? '#fbbf24'
              : isSelected
                ? '#facc15'
                : '#e2e8f0';
          ctx.strokeStyle = haloCol;
          ctx.lineWidth = isSelected || isEvActor || isEvTarget ? 2.2 : 1.6;
          ctx.beginPath();
          ctx.arc(sx, sy, radius + 4.5, 0, Math.PI * 2);
          ctx.stroke();
        }

        // Marker body (diamond for vehicle, circle for infantry)
        ctx.fillStyle = tc.main;
        ctx.strokeStyle = '#05080d';
        ctx.lineWidth = 1.8;

        if (p.veh) {
          ctx.beginPath();
          ctx.moveTo(sx, sy - radius - 1);
          ctx.lineTo(sx + radius + 1, sy);
          ctx.lineTo(sx, sy + radius + 1);
          ctx.lineTo(sx - radius - 1, sy);
          ctx.closePath();
          ctx.fill();
          ctx.stroke();
        } else {
          ctx.beginPath();
          ctx.arc(sx, sy, radius, 0, Math.PI * 2);
          ctx.fill();
          ctx.stroke();
        }

        // Tiny bright dot when ADS/scoped
        if (p.zoom > 0.04 && p.zoom < 0.8) {
          ctx.fillStyle = '#fef08a';
          ctx.beginPath();
          ctx.arc(sx, sy, 1.9, 0, Math.PI * 2);
          ctx.fill();
        }

        // Optional Player Names (always show for selected/hovered/event-pinned player)
        if (curLayers.showNames || isSelected || isHovered || isEvActor || isEvTarget) {
          const label = p.name.length > 18 ? `${p.name.slice(0, 17)}…` : p.name;
          ctx.font = isSelected || isHovered
            ? '700 11px Inter, system-ui, -apple-system, sans-serif'
            : '600 10px Inter, system-ui, -apple-system, sans-serif';
          ctx.textAlign = 'center';
          ctx.textBaseline = 'top';
          const ty = sy + radius + 4;
          const tw = ctx.measureText(label).width;

          ctx.fillStyle = 'rgba(7, 11, 17, 0.78)';
          ctx.fillRect(sx - tw * 0.5 - 3, ty - 1, tw + 6, 13);

          ctx.fillStyle = isSelected || isEvActor
            ? '#fde047'
            : isEvTarget
              ? '#fda4af'
              : '#e2e8f0';
          ctx.fillText(label, sx, ty);
        }
      }

      // 8. Tactical Scale Bar & Compass Rose (bottom-left of canvas)
      const desiredBarPx = 90;
      const rawMeters = desiredBarPx / Math.max(0.01, pxPerMeter);
      const niceSteps = [10, 20, 25, 50, 100, 150, 200, 250, 500];
      let scaleMeters = niceSteps[niceSteps.length - 1];
      for (const s of niceSteps) {
        if (s >= rawMeters * 0.65) {
          scaleMeters = s;
          break;
        }
      }
      const barPx = scaleMeters * pxPerMeter;
      const sbX = 16;
      const sbY = height - 18;
      ctx.strokeStyle = 'rgba(148, 163, 184, 0.7)';
      ctx.lineWidth = 2;
      ctx.beginPath();
      ctx.moveTo(sbX, sbY - 4);
      ctx.lineTo(sbX, sbY);
      ctx.lineTo(sbX + barPx, sbY);
      ctx.lineTo(sbX + barPx, sbY - 4);
      ctx.stroke();

      ctx.font = '600 10px ui-monospace, SFMono-Regular, Menlo, monospace';
      ctx.fillStyle = 'rgba(203, 213, 225, 0.85)';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'bottom';
      ctx.fillText(`${scaleMeters}m`, sbX + barPx * 0.5, sbY - 4);

      // North indicator (top-right inside canvas)
      const nx = width - 26;
      const ny = 28;
      ctx.fillStyle = 'rgba(14, 21, 32, 0.78)';
      ctx.strokeStyle = 'rgba(56, 189, 248, 0.35)';
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.arc(nx, ny, 14, 0, Math.PI * 2);
      ctx.fill();
      ctx.stroke();
      ctx.fillStyle = '#38bdf8';
      ctx.beginPath();
      ctx.moveTo(nx, ny - 10);
      ctx.lineTo(nx + 4, ny - 2);
      ctx.lineTo(nx - 4, ny - 2);
      ctx.closePath();
      ctx.fill();
      ctx.font = '700 9px ui-monospace, SFMono-Regular, Menlo, monospace';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'top';
      ctx.fillStyle = '#e2e8f0';
      ctx.fillText('N', nx, ny);

      ctx.restore();
      rafId = requestAnimationFrame(render);
    };

    rafId = requestAnimationFrame(render);
    return () => cancelAnimationFrame(rafId);
  }, [currentTimeRef, getMapMetrics]);

  // Pointer hit-testing & pan/zoom handlers
  const findNearestPlayer = useCallback((localX: number, localY: number) => {
    let best: { player: InterpolatedPlayer; sx: number; sy: number } | null = null;
    let bestDist = 15;
    for (const item of lastRenderedPlayersRef.current) {
      const d = Math.hypot(item.sx - localX, item.sy - localY);
      if (d < bestDist) {
        bestDist = d;
        best = item;
      }
    }
    return best;
  }, []);

  const handlePointerDown = useCallback((e: React.PointerEvent<HTMLCanvasElement>) => {
    if (e.button !== 0) return;
    e.currentTarget.setPointerCapture(e.pointerId);
    dragRef.current = {
      active: true,
      moved: false,
      startX: e.clientX,
      startY: e.clientY,
      startCenterU: viewRef.current.centerU,
      startCenterV: viewRef.current.centerV,
    };
  }, []);

  const handlePointerMove = useCallback((e: React.PointerEvent<HTMLCanvasElement>) => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    const rect = canvas.getBoundingClientRect();
    const lx = e.clientX - rect.left;
    const ly = e.clientY - rect.top;

    const { scale, originX, originY } = getMapMetrics(rect.width, rect.height, viewRef.current);

    if (dragRef.current.active) {
      const dx = e.clientX - dragRef.current.startX;
      const dy = e.clientY - dragRef.current.startY;
      if (Math.hypot(dx, dy) > 4) {
        dragRef.current.moved = true;
      }
      if (dragRef.current.moved) {
        const nextCenterU = Math.max(-0.2, Math.min(1.2, dragRef.current.startCenterU - dx / scale));
        const nextCenterV = Math.max(-0.2, Math.min(1.2, dragRef.current.startCenterV - dy / scale));
        setView((prev) => ({ ...prev, centerU: nextCenterU, centerV: nextCenterV }));
        setHovered(null);
        hoveredIdRef.current = null;
        return;
      }
    }

    // Update world cursor coords
    const u = (lx - originX) / scale;
    const v = (ly - originY) / scale;
    if (u >= 0 && u <= 1 && v >= 0 && v <= 1) {
      setCursorWorld(mapUVToWorld(u, v, dataRef.current.worldBounds));
    } else {
      setCursorWorld(null);
    }

    // Player hover detection
    const hit = findNearestPlayer(lx, ly);
    if (hit) {
      hoveredIdRef.current = hit.player.id;
      setHovered({ player: hit.player, screenX: hit.sx, screenY: hit.sy });
    } else if (hoveredIdRef.current !== null) {
      hoveredIdRef.current = null;
      setHovered(null);
    }
  }, [findNearestPlayer, getMapMetrics]);

  const handlePointerUp = useCallback((e: React.PointerEvent<HTMLCanvasElement>) => {
    const wasDragging = dragRef.current.moved;
    dragRef.current.active = false;
    dragRef.current.moved = false;

    if (!wasDragging) {
      const canvas = canvasRef.current;
      if (!canvas) return;
      const rect = canvas.getBoundingClientRect();
      const lx = e.clientX - rect.left;
      const ly = e.clientY - rect.top;
      const hit = findNearestPlayer(lx, ly);
      onSelectPlayer(hit ? hit.player.id : null);
    }
  }, [findNearestPlayer, onSelectPlayer]);

  const handlePointerLeave = useCallback(() => {
    if (!dragRef.current.active) {
      hoveredIdRef.current = null;
      setHovered(null);
      setCursorWorld(null);
    }
  }, []);

  const handleWheel = useCallback((e: React.WheelEvent<HTMLCanvasElement>) => {
    e.preventDefault();
    const canvas = canvasRef.current;
    if (!canvas) return;
    const rect = canvas.getBoundingClientRect();
    const lx = e.clientX - rect.left;
    const ly = e.clientY - rect.top;

    setView((prev) => {
      const { baseSize, scale, originX, originY } = getMapMetrics(rect.width, rect.height, prev);
      const uAtCursor = (lx - originX) / scale;
      const vAtCursor = (ly - originY) / scale;

      const factor = e.deltaY < 0 ? 1.18 : 1 / 1.18;
      const nextZoom = Math.max(0.75, Math.min(10, prev.zoom * factor));
      const nextScale = baseSize * nextZoom;

      const nextCenterU = uAtCursor - (lx - rect.width * 0.5) / nextScale;
      const nextCenterV = vAtCursor - (ly - rect.height * 0.5) / nextScale;

      return {
        zoom: nextZoom,
        centerU: Math.max(-0.2, Math.min(1.2, nextCenterU)),
        centerV: Math.max(-0.2, Math.min(1.2, nextCenterV)),
      };
    });
  }, [getMapMetrics]);

  const handleFitAction = useCallback(() => {
    setView(computeActionCameraFit(data));
  }, [data]);

  const handleResetView = useCallback(() => {
    setView({ centerU: 0.5, centerV: 0.5, zoom: 1 });
  }, []);

  const handleStepZoom = useCallback((mult: number) => {
    setView((prev) => ({
      ...prev,
      zoom: Math.max(0.75, Math.min(10, prev.zoom * mult)),
    }));
  }, []);

  return (
    <div ref={containerRef} className="canvas-stage">
      <canvas
        ref={canvasRef}
        className="replay-canvas"
        onPointerDown={handlePointerDown}
        onPointerMove={handlePointerMove}
        onPointerUp={handlePointerUp}
        onPointerLeave={handlePointerLeave}
        onWheel={handleWheel}
      />

      {/* Top-left floating camera & map controls */}
      <div className="canvas-overlay-controls">
        <button type="button" className="map-ctrl-btn" onClick={() => handleStepZoom(1.3)} title="Zoom in">
          +
        </button>
        <button type="button" className="map-ctrl-btn" onClick={() => handleStepZoom(1 / 1.3)} title="Zoom out">
          −
        </button>
        <button type="button" className="map-ctrl-btn wide" onClick={handleFitAction} title="Zoom to combat zone">
          Fit Action
        </button>
        <button type="button" className="map-ctrl-btn wide" onClick={handleResetView} title="Show full map bounds">
          Full Map
        </button>
        <button
          type="button"
          className="map-ctrl-btn wide"
          onClick={() => mapFileInputRef.current?.click()}
          title="Load custom background minimap PNG"
        >
          Upload PNG
        </button>
        <input
          ref={mapFileInputRef}
          type="file"
          accept="image/png,image/jpeg,image/webp"
          hidden
          onChange={handleCustomMapUpload}
        />
      </div>

      {/* Bottom-right live world cursor coordinates */}
      {cursorWorld && (
        <div className="canvas-coords-pill">
          <span>X {cursorWorld.x.toFixed(1)}</span>
          <span>Z {cursorWorld.z.toFixed(1)}</span>
          <span>{Math.round(view.zoom * 100)}%</span>
        </div>
      )}

      {/* Hover Tooltip */}
      {hovered && (
        <div
          className="player-tooltip"
          style={{
            left: `${Math.min(Math.max(hovered.screenX + 14, 10), (containerRef.current?.clientWidth ?? 400) - 210)}px`,
            top: `${Math.max(hovered.screenY - 12, 10)}px`,
          }}
        >
          <div className="tooltip-header">
            <span
              className="tooltip-dot"
              style={{ backgroundColor: teamColors(hovered.player.team).main }}
            />
            <span className="tooltip-name">{hovered.player.name}</span>
            <span className="tooltip-id">#{hovered.player.id}</span>
          </div>
          <div className="tooltip-meta">
            <span>{teamColors(hovered.player.team).label}</span>
            {hovered.player.veh && <span className="badge-veh">VEH</span>}
            {hovered.player.zoom > 0.04 && hovered.player.zoom < 0.8 && (
              <span className="badge-zoom">{(1 / hovered.player.zoom).toFixed(1)}x</span>
            )}
          </div>
          <div className="tooltip-coords">
            X {hovered.player.x.toFixed(1)} · Y {hovered.player.y.toFixed(1)} · Z {hovered.player.z.toFixed(1)}
          </div>
        </div>
      )}
    </div>
  );
};

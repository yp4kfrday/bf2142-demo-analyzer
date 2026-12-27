import type {
  InterpolatedFrame,
  InterpolatedPlayer,
  MatchEvent,
  MatchEventType,
  MatchReplayData,
  MatchTick,
  PlayerMeta,
  TickPlayer,
  TickUav,
  WorldBounds,
} from '../types/replay';

const VALID_EVENT_TYPES = new Set<string>(['KILL', 'SNAP', 'LOCK']);

function isFiniteNumber(v: unknown): v is number {
  return typeof v === 'number' && Number.isFinite(v);
}

export function parseMatchReplayJson(raw: unknown): MatchReplayData {
  if (!raw || typeof raw !== 'object') {
    throw new Error('Invalid JSON root: expected a match telemetry object.');
  }
  const obj = raw as Record<string, unknown>;

  const version = isFiniteNumber(obj.version) ? obj.version : 1;
  const rawMapName = typeof obj.mapName === 'string' ? obj.mapName.trim() : '';
  const safeMapName = rawMapName.replace(/[^a-zA-Z0-9_ -]/g, '').trim();
  const mapName = safeMapName.length > 0 ? safeMapName : 'unknown_map';

  const wbRaw = (obj.worldBounds && typeof obj.worldBounds === 'object')
    ? (obj.worldBounds as Record<string, unknown>)
    : {};
  const worldBounds: WorldBounds = {
    minX: isFiniteNumber(wbRaw.minX) ? wbRaw.minX : -512,
    maxX: isFiniteNumber(wbRaw.maxX) ? wbRaw.maxX : 512,
    minZ: isFiniteNumber(wbRaw.minZ) ? wbRaw.minZ : -512,
    maxZ: isFiniteNumber(wbRaw.maxZ) ? wbRaw.maxZ : 512,
  };
  if (worldBounds.maxX <= worldBounds.minX) {
    worldBounds.minX = -512;
    worldBounds.maxX = 512;
  }
  if (worldBounds.maxZ <= worldBounds.minZ) {
    worldBounds.minZ = -512;
    worldBounds.maxZ = 512;
  }

  const tickRateHz = isFiniteNumber(obj.tickRateHz) && obj.tickRateHz > 0 ? obj.tickRateHz : 10;

  if (!Array.isArray(obj.ticks)) {
    throw new Error('Missing or invalid "ticks" array in telemetry JSON.');
  }

  const players: PlayerMeta[] = Array.isArray(obj.players)
    ? obj.players
        .filter((p): p is Record<string, unknown> => Boolean(p && typeof p === 'object'))
        .map((p) => ({
          id: isFiniteNumber(p.id) ? Math.trunc(p.id) : -1,
          name: typeof p.name === 'string' && p.name.trim().length > 0
            ? p.name.trim()
            : `Player ${isFiniteNumber(p.id) ? Math.trunc(p.id) : '?'}`,
          team: isFiniteNumber(p.team) ? Math.trunc(p.team) : 0,
        }))
        .filter((p) => p.id >= 0)
    : [];

  const ticks: MatchTick[] = obj.ticks
    .filter((t): t is Record<string, unknown> => Boolean(t && typeof t === 'object'))
    .map((t) => {
      const pList: TickPlayer[] = Array.isArray(t.p)
        ? t.p
            .filter((p): p is Record<string, unknown> => Boolean(p && typeof p === 'object'))
            .map((p) => ({
              id: isFiniteNumber(p.id) ? Math.trunc(p.id) : -1,
              x: isFiniteNumber(p.x) ? p.x : 0,
              y: isFiniteNumber(p.y) ? p.y : 0,
              z: isFiniteNumber(p.z) ? p.z : 0,
              dx: isFiniteNumber(p.dx) ? p.dx : 0,
              dy: isFiniteNumber(p.dy) ? Math.max(-1, Math.min(1, p.dy)) : 0,
              dz: isFiniteNumber(p.dz) ? p.dz : 0,
              alive: typeof p.alive === 'boolean' ? p.alive : true,
              veh: typeof p.veh === 'boolean' ? p.veh : false,
              zoom: isFiniteNumber(p.zoom) ? p.zoom : 1,
            }))
            .filter((p) => p.id >= 0)
        : [];

      const uavList: TickUav[] = Array.isArray(t.uav)
        ? t.uav
            .filter((u): u is Record<string, unknown> => Boolean(u && typeof u === 'object'))
            .map((u) => ({
              team: isFiniteNumber(u.team) ? Math.trunc(u.team) : 0,
              x: isFiniteNumber(u.x) ? u.x : 0,
              z: isFiniteNumber(u.z) ? u.z : 0,
              r: isFiniteNumber(u.r) && u.r > 0 ? u.r : 50,
              type: typeof u.type === 'string' && u.type.length > 0 ? u.type.toLowerCase() : 'uav',
            }))
        : [];

      return {
        t: isFiniteNumber(t.t) ? t.t : 0,
        p: pList,
        uav: uavList,
      };
    })
    .sort((a, b) => a.t - b.t);

  if (ticks.length === 0) {
    throw new Error('Telemetry file contains no recorded ticks (empty match).');
  }

  const events: MatchEvent[] = Array.isArray(obj.events)
    ? obj.events
        .filter((e): e is Record<string, unknown> => Boolean(e && typeof e === 'object'))
        .map((e) => {
          const rawType = typeof e.type === 'string' ? e.type.toUpperCase() : 'KILL';
          const type: MatchEventType = VALID_EVENT_TYPES.has(rawType)
            ? (rawType as MatchEventType)
            : 'KILL';
          const ev: MatchEvent = {
            t: isFiniteNumber(e.t) ? e.t : 0,
            type,
            actorId: isFiniteNumber(e.actorId) ? Math.trunc(e.actorId) : -1,
            targetId: isFiniteNumber(e.targetId) ? Math.trunc(e.targetId) : -1,
            x: isFiniteNumber(e.x) ? e.x : 0,
            z: isFiniteNumber(e.z) ? e.z : 0,
          };
          if (isFiniteNumber(e.angleDeg)) ev.angleDeg = e.angleDeg;
          if (typeof e.visible === 'boolean') ev.visible = e.visible;
          if (typeof e.label === 'string' && e.label.length > 0) ev.label = e.label;
          return ev;
        })
        .sort((a, b) => a.t - b.t)
    : [];

  let durationSec = isFiniteNumber(obj.durationSec) && obj.durationSec >= 0 ? obj.durationSec : 0;
  if (ticks.length > 0 && ticks[ticks.length - 1].t > durationSec) {
    durationSec = ticks[ticks.length - 1].t;
  }
  if (events.length > 0 && events[events.length - 1].t > durationSec) {
    durationSec = events[events.length - 1].t;
  }

  return {
    version,
    mapName,
    worldBounds,
    tickRateHz,
    durationSec,
    players,
    ticks,
    events,
  };
}

/**
 * BF2142 verified map UV projection:
 *   u = (x - minX) / (maxX - minX)
 *   v = 1 - (z - minZ) / (maxZ - minZ)
 * (+X -> +U East/Right, +Z -> -V North/Up)
 */
export function worldToMapUV(x: number, z: number, bounds: WorldBounds): { u: number; v: number } {
  const spanX = bounds.maxX - bounds.minX || 1024;
  const spanZ = bounds.maxZ - bounds.minZ || 1024;
  return {
    u: (x - bounds.minX) / spanX,
    v: 1 - (z - bounds.minZ) / spanZ,
  };
}

export function mapUVToWorld(u: number, v: number, bounds: WorldBounds): { x: number; z: number } {
  const spanX = bounds.maxX - bounds.minX || 1024;
  const spanZ = bounds.maxZ - bounds.minZ || 1024;
  return {
    x: bounds.minX + u * spanX,
    z: bounds.minZ + (1 - v) * spanZ,
  };
}

function lerp(a: number, b: number, t: number): number {
  return a + (b - a) * t;
}

function lerpDirection(dx1: number, dz1: number, dx2: number, dz2: number, alpha: number): [number, number] {
  const len1 = Math.hypot(dx1, dz1);
  const len2 = Math.hypot(dx2, dz2);
  if (len1 < 1e-4 && len2 < 1e-4) return [0, 0];
  if (len1 < 1e-4) return [dx2 / len2, dz2 / len2];
  if (len2 < 1e-4) return [dx1 / len1, dz1 / len1];

  const a1 = Math.atan2(dz1, dx1);
  const a2 = Math.atan2(dz2, dx2);
  let diff = a2 - a1;
  while (diff > Math.PI) diff -= Math.PI * 2;
  while (diff < -Math.PI) diff += Math.PI * 2;
  const a = a1 + diff * alpha;
  return [Math.cos(a), Math.sin(a)];
}

export function findTickBracket(ticks: MatchTick[], timeSec: number): { idxA: number; idxB: number; alpha: number } {
  const n = ticks.length;
  if (n === 0) return { idxA: -1, idxB: -1, alpha: 0 };
  if (n === 1 || timeSec <= ticks[0].t) return { idxA: 0, idxB: 0, alpha: 0 };
  if (timeSec >= ticks[n - 1].t) return { idxA: n - 1, idxB: n - 1, alpha: 0 };

  let lo = 0;
  let hi = n - 1;
  while (lo + 1 < hi) {
    const mid = (lo + hi) >> 1;
    if (ticks[mid].t <= timeSec) {
      lo = mid;
    } else {
      hi = mid;
    }
  }

  const dt = ticks[hi].t - ticks[lo].t;
  const alpha = dt > 1e-5 ? Math.max(0, Math.min(1, (timeSec - ticks[lo].t) / dt)) : 0;
  return { idxA: lo, idxB: hi, alpha };
}

export function buildPlayerMetaMap(players: PlayerMeta[]): Map<number, PlayerMeta> {
  const map = new Map<number, PlayerMeta>();
  for (const p of players) {
    map.set(p.id, p);
  }
  return map;
}

export function sampleInterpolatedFrame(
  data: MatchReplayData,
  playerMap: Map<number, PlayerMeta>,
  timeSec: number,
): InterpolatedFrame {
  const { idxA, idxB, alpha } = findTickBracket(data.ticks, timeSec);
  if (idxA < 0) {
    return { timeSec, tickIndex: 0, players: [], uavs: [] };
  }

  const tickA = data.ticks[idxA];
  const tickB = data.ticks[idxB];
  const players: InterpolatedPlayer[] = [];

  if (idxA === idxB || alpha <= 1e-4) {
    for (const p of tickA.p) {
      const meta = playerMap.get(p.id);
      players.push({
        id: p.id,
        name: meta?.name ?? `ID ${p.id}`,
        team: meta?.team ?? 0,
        x: p.x,
        y: p.y,
        z: p.z,
        dx: p.dx,
        dy: p.dy ?? 0,
        dz: p.dz,
        alive: p.alive,
        veh: p.veh,
        zoom: p.zoom,
      });
    }
    return {
      timeSec,
      tickIndex: idxA,
      players,
      uavs: tickA.uav,
    };
  }

  const mapB = new Map<number, TickPlayer>();
  for (const pb of tickB.p) {
    mapB.set(pb.id, pb);
  }
  const seen = new Set<number>();

  for (const pa of tickA.p) {
    seen.add(pa.id);
    const meta = playerMap.get(pa.id);
    const pb = mapB.get(pa.id);

    if (pb) {
      const jumpDist = Math.hypot(pb.x - pa.x, pb.z - pa.z);
      const teleported = jumpDist > 35;
      if (teleported) {
        const chosen = alpha < 0.5 ? pa : pb;
        players.push({
          id: chosen.id,
          name: meta?.name ?? `ID ${chosen.id}`,
          team: meta?.team ?? 0,
          x: chosen.x,
          y: chosen.y,
          z: chosen.z,
          dx: chosen.dx,
          dy: chosen.dy ?? 0,
          dz: chosen.dz,
          alive: chosen.alive,
          veh: chosen.veh,
          zoom: chosen.zoom,
        });
      } else {
        const [rawDx, rawDz] = lerpDirection(pa.dx, pa.dz, pb.dx, pb.dz, alpha);
        const dy = Math.max(-1, Math.min(1, lerp(pa.dy ?? 0, pb.dy ?? 0, alpha)));
        const horizScale = Math.sqrt(Math.max(0, 1 - dy * dy));
        const dx = rawDx * horizScale;
        const dz = rawDz * horizScale;
        players.push({
          id: pa.id,
          name: meta?.name ?? `ID ${pa.id}`,
          team: meta?.team ?? 0,
          x: lerp(pa.x, pb.x, alpha),
          y: lerp(pa.y, pb.y, alpha),
          z: lerp(pa.z, pb.z, alpha),
          dx,
          dy,
          dz,
          alive: alpha < 0.5 ? pa.alive : pb.alive,
          veh: alpha < 0.5 ? pa.veh : pb.veh,
          zoom: lerp(pa.zoom, pb.zoom, alpha),
        });
      }
    } else if (alpha < 0.5) {
      players.push({
        id: pa.id,
        name: meta?.name ?? `ID ${pa.id}`,
        team: meta?.team ?? 0,
        x: pa.x,
        y: pa.y,
        z: pa.z,
        dx: pa.dx,
        dy: pa.dy ?? 0,
        dz: pa.dz,
        alive: pa.alive,
        veh: pa.veh,
        zoom: pa.zoom,
      });
    }
  }

  if (alpha >= 0.5) {
    for (const pb of tickB.p) {
      if (seen.has(pb.id)) continue;
      const meta = playerMap.get(pb.id);
      players.push({
        id: pb.id,
        name: meta?.name ?? `ID ${pb.id}`,
        team: meta?.team ?? 0,
        x: pb.x,
        y: pb.y,
        z: pb.z,
        dx: pb.dx,
        dy: pb.dy ?? 0,
        dz: pb.dz,
        alive: pb.alive,
        veh: pb.veh,
        zoom: pb.zoom,
      });
    }
  }

  // Smooth UAV/sonar interpolation for moving commander UAVs
  const uavs: TickUav[] = [];
  const usedB = new Set<number>();
  for (const ua of tickA.uav) {
    let bestIdx = -1;
    let bestDist = 25;
    for (let i = 0; i < tickB.uav.length; i++) {
      if (usedB.has(i)) continue;
      const ub = tickB.uav[i];
      if (ub.team !== ua.team || ub.type !== ua.type) continue;
      const d = Math.hypot(ub.x - ua.x, ub.z - ua.z);
      if (d < bestDist) {
        bestDist = d;
        bestIdx = i;
      }
    }
    if (bestIdx >= 0) {
      usedB.add(bestIdx);
      const ub = tickB.uav[bestIdx];
      uavs.push({
        team: ua.team,
        type: ua.type,
        x: lerp(ua.x, ub.x, alpha),
        z: lerp(ua.z, ub.z, alpha),
        r: lerp(ua.r, ub.r, alpha),
      });
    } else if (alpha < 0.5) {
      uavs.push(ua);
    }
  }
  if (alpha >= 0.5) {
    for (let i = 0; i < tickB.uav.length; i++) {
      if (!usedB.has(i)) uavs.push(tickB.uav[i]);
    }
  }

  return {
    timeSec,
    tickIndex: alpha < 0.5 ? idxA : idxB,
    players,
    uavs,
  };
}

export interface ActionCameraFit {
  centerU: number;
  centerV: number;
  zoom: number;
}

/**
 * Computes a comfortable camera center & zoom in UV space [0..1] that frames the active combat zone.
 */
export function computeActionCameraFit(data: MatchReplayData): ActionCameraFit {
  let minU = 1;
  let maxU = 0;
  let minV = 1;
  let maxV = 0;
  let count = 0;

  const step = Math.max(1, Math.floor(data.ticks.length / 150));
  for (let i = 0; i < data.ticks.length; i += step) {
    for (const p of data.ticks[i].p) {
      const { u, v } = worldToMapUV(p.x, p.z, data.worldBounds);
      if (u < minU) minU = u;
      if (u > maxU) maxU = u;
      if (v < minV) minV = v;
      if (v > maxV) maxV = v;
      count++;
    }
  }

  if (count === 0) {
    return { centerU: 0.5, centerV: 0.5, zoom: 1 };
  }

  const spanU = Math.max(0.14, maxU - minU);
  const spanV = Math.max(0.14, maxV - minV);
  const span = Math.max(spanU, spanV) * 1.28;
  const zoom = Math.max(1, Math.min(4.5, 1 / span));

  return {
    centerU: Math.max(0, Math.min(1, (minU + maxU) * 0.5)),
    centerV: Math.max(0, Math.min(1, (minV + maxV) * 0.5)),
    zoom,
  };
}

export function formatTime(sec: number): string {
  const clamped = Math.max(0, Number.isFinite(sec) ? sec : 0);
  const mins = Math.floor(clamped / 60);
  const rem = clamped - mins * 60;
  const wholeSec = Math.floor(rem);
  const tenths = Math.floor((rem - wholeSec) * 10);
  return `${String(mins).padStart(2, '0')}:${String(wholeSec).padStart(2, '0')}.${tenths}`;
}

export function formatMapName(mapName: string): string {
  return mapName
    .replace(/[_-]+/g, ' ')
    .replace(/\b\w/g, (ch) => ch.toUpperCase());
}

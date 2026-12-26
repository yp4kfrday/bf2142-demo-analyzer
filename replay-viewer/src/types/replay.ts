export interface WorldBounds {
  minX: number;
  maxX: number;
  minZ: number;
  maxZ: number;
}

export interface PlayerMeta {
  id: number;
  name: string;
  team: number;
}

export interface TickPlayer {
  id: number;
  x: number;
  y: number;
  z: number;
  dx: number;
  dy?: number;
  dz: number;
  alive: boolean;
  veh: boolean;
  zoom: number;
}

export type UavType = 'uav' | 'sonar' | 'radar' | string;

export interface TickUav {
  team: number;
  x: number;
  z: number;
  r: number;
  type: UavType;
}

export interface MatchTick {
  t: number;
  p: TickPlayer[];
  uav: TickUav[];
}

export type MatchEventType = 'KILL' | 'SNAP' | 'LOCK';

export interface MatchEvent {
  t: number;
  type: MatchEventType;
  actorId: number;
  targetId: number;
  x: number;
  z: number;
  angleDeg?: number;
  visible?: boolean;
  label?: string;
}

export interface MatchReplayData {
  version: number;
  mapName: string;
  worldBounds: WorldBounds;
  tickRateHz: number;
  durationSec: number;
  players: PlayerMeta[];
  ticks: MatchTick[];
  events: MatchEvent[];
}

export interface InterpolatedPlayer {
  id: number;
  name: string;
  team: number;
  x: number;
  y: number;
  z: number;
  dx: number;
  dy: number;
  dz: number;
  alive: boolean;
  veh: boolean;
  zoom: number;
}

export interface InterpolatedFrame {
  timeSec: number;
  tickIndex: number;
  players: InterpolatedPlayer[];
  uavs: TickUav[];
}

export interface LayerToggles {
  showMapImage: boolean;
  showNames: boolean;
  showCones: boolean;
  showUavs: boolean;
  showHeatmap: boolean;
}

export interface HighlightedEvent {
  eventIndex: number;
  event: MatchEvent;
  actorId: number;
  targetId: number;
}

export type EventFilterType = 'ALL' | MatchEventType;

export type CameraMode = '2d' | 'table' | 'third' | 'first';

export type ThreeCameraSubMode = 'table' | 'third' | 'first';

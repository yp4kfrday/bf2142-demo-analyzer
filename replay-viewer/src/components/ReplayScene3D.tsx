import React, { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import * as THREE from 'three';
import { OrbitControls } from 'three/examples/jsm/controls/OrbitControls.js';
import type {
  HighlightedEvent,
  InterpolatedPlayer,
  LayerToggles,
  MatchReplayData,
  PlayerMeta,
  ThreeCameraSubMode,
} from '../types/replay';
import { sampleInterpolatedFrame } from '../utils/replayEngine';

interface ReplayScene3DProps {
  data: MatchReplayData;
  playerMap: Map<number, PlayerMeta>;
  currentTimeRef: React.MutableRefObject<number>;
  cameraMode: ThreeCameraSubMode;
  layers: LayerToggles;
  selectedPlayerId: number | null;
  highlightedEvent: HighlightedEvent | null;
  onCameraModeChange: (mode: ThreeCameraSubMode) => void;
  onSelectPlayer: (playerId: number | null) => void;
  onCyclePlayer: (delta: number) => void;
}

interface PlayerVisual {
  group: THREE.Group;
  bodyGroup: THREE.Group;
  infantryMesh: THREE.Mesh;
  headMesh: THREE.Mesh;
  vehicleMesh: THREE.Mesh;
  dirPivot: THREE.Group;
  arrowMesh: THREE.Mesh;
  aimRayMesh: THREE.Mesh;
  aimTipMesh: THREE.Mesh;
  coneMesh: THREE.Mesh;
  stemMesh: THREE.Mesh;
  baseDotMesh: THREE.Mesh;
  ringMesh: THREE.Mesh;
  team: number;
}

interface UavVisual {
  group: THREE.Group;
  outerRing: THREE.Mesh;
  fillDisc: THREE.Mesh;
  pulseRing: THREE.Mesh;
  outerMat: THREE.MeshBasicMaterial;
  fillMat: THREE.MeshBasicMaterial;
  pulseMat: THREE.MeshBasicMaterial;
}

interface KillLaserVisual {
  line: THREE.Line;
  geo: THREE.BufferGeometry;
  mat: THREE.LineBasicMaterial;
  impactRing: THREE.Mesh;
  impactMat: THREE.MeshBasicMaterial;
}

interface ActionCentroid {
  cx: number;
  cz: number;
  radius: number;
}

const BASE_FOV_DEG = 67.5;
const TABLE_FOV_DEG = 46;
const TABLE_PITCH_RAD = (52 * Math.PI) / 180; // ~52 deg esports tactical angle
const KILL_LASER_DURATION_SEC = 1.5;

function computeGroundElevation(data: MatchReplayData): number {
  const ys: number[] = [];
  const step = Math.max(1, Math.floor(data.ticks.length / 80));
  for (let i = 0; i < data.ticks.length; i += step) {
    for (const p of data.ticks[i].p) {
      if (Number.isFinite(p.y)) ys.push(p.y);
    }
  }
  if (ys.length === 0) return 0;
  ys.sort((a, b) => a - b);
  return ys[Math.floor(ys.length * 0.05)];
}

function computeActionCentroid(data: MatchReplayData): ActionCentroid {
  let minX = Infinity;
  let maxX = -Infinity;
  let minZ = Infinity;
  let maxZ = -Infinity;
  let count = 0;

  const step = Math.max(1, Math.floor(data.ticks.length / 100));
  for (let i = 0; i < data.ticks.length; i += step) {
    for (const p of data.ticks[i].p) {
      if (p.x < minX) minX = p.x;
      if (p.x > maxX) maxX = p.x;
      if (p.z < minZ) minZ = p.z;
      if (p.z > maxZ) maxZ = p.z;
      count++;
    }
  }

  if (count === 0) {
    const wb = data.worldBounds;
    return {
      cx: (wb.minX + wb.maxX) * 0.5,
      cz: -((wb.minZ + wb.maxZ) * 0.5),
      radius: Math.max(wb.maxX - wb.minX, wb.maxZ - wb.minZ) * 0.35,
    };
  }

  const cx = (minX + maxX) * 0.5;
  const cz = -((minZ + maxZ) * 0.5); // Three.js Z = -BF2142 Z
  const span = Math.max(maxX - minX, maxZ - minZ);
  return {
    cx,
    cz,
    radius: Math.max(55, Math.min(360, span * 0.62)),
  };
}

function teamCss(team: number): string {
  if (team === 1) return '#38bdf8';
  if (team === 2) return '#f97316';
  return '#94a3b8';
}

function eventHex(type: string): number {
  if (type === 'KILL') return 0xf43f5e;
  if (type === 'SNAP') return 0xf59e0b;
  return 0xe879f9;
}

function drawReticleAndHud(
  ctx: CanvasRenderingContext2D,
  width: number,
  height: number,
  cameraMode: ThreeCameraSubMode,
  watched: InterpolatedPlayer | null,
  selectedId: number | null,
  players: InterpolatedPlayer[],
  camera: THREE.PerspectiveCamera,
  showNames: boolean,
  highlightedEvent: HighlightedEvent | null,
  curTime: number,
) {
  ctx.clearRect(0, 0, width, height);

  // 1. Projected 3D player nameplates
  if (showNames) {
    const proj = new THREE.Vector3();
    const camPos = camera.position;
    const watchedId = watched?.id ?? -1;

    ctx.font = cameraMode === 'table'
      ? '600 10.5px Inter, system-ui, -apple-system, sans-serif'
      : '600 11px Inter, system-ui, -apple-system, sans-serif';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'bottom';

    for (const p of players) {
      if (!p.alive) continue;
      if (cameraMode === 'first' && p.id === watchedId) continue;

      // BF2142 (x, y, z) -> Three.js (x, y, -z)
      proj.set(p.x, p.y + (p.veh ? 2.5 : 2.15), -p.z);
      const dist = camPos.distanceTo(proj);
      if (cameraMode !== 'table' && dist > 260) continue;

      proj.project(camera);
      if (proj.z < -1 || proj.z > 1) continue;

      const sx = (proj.x * 0.5 + 0.5) * width;
      const sy = (-proj.y * 0.5 + 0.5) * height;
      if (sx < -60 || sx > width + 60 || sy < -30 || sy > height + 30) continue;

      const isSelected = p.id === selectedId;
      const isEvActor =
        highlightedEvent !== null &&
        Math.abs(curTime - highlightedEvent.event.t) <= 3.5 &&
        p.id === highlightedEvent.actorId;
      const isEvTarget =
        highlightedEvent !== null &&
        Math.abs(curTime - highlightedEvent.event.t) <= 3.5 &&
        p.id === highlightedEvent.targetId;

      const shortName = p.name.length > 16 ? `${p.name.slice(0, 15)}…` : p.name;
      const label = cameraMode === 'table' ? shortName : `${shortName} ${Math.round(dist)}m`;
      const tw = ctx.measureText(label).width;

      ctx.fillStyle = 'rgba(6, 10, 16, 0.76)';
      ctx.fillRect(sx - tw * 0.5 - 4, sy - 14, tw + 8, 15);

      ctx.fillStyle = isEvTarget
        ? '#fda4af'
        : isEvActor || isSelected
          ? '#fde047'
          : teamCss(p.team);
      ctx.fillText(label, sx, sy - 1);
    }
  }

  // 2. First-Person Crosshair / Scope Reticle Overlay
  if (cameraMode === 'first' && watched) {
    const cx = Math.floor(width * 0.5) + 0.5;
    const cy = Math.floor(height * 0.5) + 0.5;
    const isScoped = watched.zoom > 0.04 && watched.zoom < 0.75;

    if (isScoped) {
      const radius = Math.floor(Math.min(width, height) * 0.42);
      if (radius >= 48) {
        const maxR = Math.hypot(width * 0.5, height * 0.5);
        const vig = ctx.createRadialGradient(cx, cy, radius * 0.96, cx, cy, maxR);
        vig.addColorStop(0, 'rgba(6, 10, 16, 0)');
        vig.addColorStop(0.08, 'rgba(6, 10, 16, 0.38)');
        vig.addColorStop(1, 'rgba(6, 10, 16, 0.74)');
        ctx.fillStyle = vig;
        ctx.fillRect(0, 0, width, height);

        ctx.strokeStyle = 'rgba(15, 23, 35, 0.92)';
        ctx.lineWidth = 2.5;
        ctx.beginPath();
        ctx.arc(cx, cy, radius, 0, Math.PI * 2);
        ctx.stroke();

        ctx.strokeStyle = 'rgba(148, 197, 255, 0.35)';
        ctx.lineWidth = 1;
        ctx.beginPath();
        ctx.arc(cx, cy, radius - 2, 0, Math.PI * 2);
        ctx.stroke();

        const innerSpan = Math.floor(radius * 0.45);
        const gap = 5;

        ctx.strokeStyle = 'rgba(10, 14, 20, 0.92)';
        ctx.lineWidth = 2.4;
        ctx.beginPath();
        ctx.moveTo(cx - radius, cy);
        ctx.lineTo(cx - innerSpan, cy);
        ctx.moveTo(cx + innerSpan, cy);
        ctx.lineTo(cx + radius, cy);
        ctx.moveTo(cx, cy + innerSpan);
        ctx.lineTo(cx, cy + radius);
        ctx.moveTo(cx, cy - radius);
        ctx.lineTo(cx, cy - innerSpan);
        ctx.stroke();

        ctx.strokeStyle = 'rgba(226, 232, 240, 0.72)';
        ctx.lineWidth = 1;
        ctx.beginPath();
        ctx.moveTo(cx - innerSpan, cy);
        ctx.lineTo(cx - gap, cy);
        ctx.moveTo(cx + gap, cy);
        ctx.lineTo(cx + innerSpan, cy);
        ctx.moveTo(cx, cy - innerSpan);
        ctx.lineTo(cx, cy - gap);
        ctx.moveTo(cx, cy + gap);
        ctx.lineTo(cx, cy + innerSpan);
        ctx.stroke();

        const milStep = Math.max(14, Math.floor(innerSpan / 5));
        ctx.fillStyle = 'rgba(226, 232, 240, 0.8)';
        for (let m = 1; m <= 4; m++) {
          const off = milStep * m;
          if (off >= innerSpan - 4) break;
          ctx.beginPath();
          ctx.arc(cx - off, cy, 1.5, 0, Math.PI * 2);
          ctx.arc(cx + off, cy, 1.5, 0, Math.PI * 2);
          ctx.arc(cx, cy + off, 1.5, 0, Math.PI * 2);
          ctx.fill();
        }

        ctx.fillStyle = '#f43f5e';
        ctx.beginPath();
        ctx.arc(cx, cy, 2, 0, Math.PI * 2);
        ctx.fill();

        ctx.font = '700 11px ui-monospace, SFMono-Regular, Menlo, monospace';
        ctx.fillStyle = 'rgba(226, 232, 240, 0.85)';
        ctx.textAlign = 'left';
        ctx.textBaseline = 'top';
        ctx.fillText(`${(1 / watched.zoom).toFixed(1)}x`, cx + innerSpan * 0.45, cy + innerSpan * 0.35);
      }
    } else {
      const gap = 4;
      const arm = 9;
      ctx.strokeStyle = 'rgba(0, 0, 0, 0.65)';
      ctx.lineWidth = 2.4;
      ctx.beginPath();
      ctx.moveTo(cx - gap - arm, cy);
      ctx.lineTo(cx - gap, cy);
      ctx.moveTo(cx + gap, cy);
      ctx.lineTo(cx + gap + arm, cy);
      ctx.moveTo(cx, cy - gap - arm);
      ctx.lineTo(cx, cy - gap);
      ctx.moveTo(cx, cy + gap);
      ctx.lineTo(cx, cy + gap + arm);
      ctx.stroke();

      ctx.strokeStyle = 'rgba(56, 239, 185, 0.9)';
      ctx.lineWidth = 1.2;
      ctx.beginPath();
      ctx.moveTo(cx - gap - arm, cy);
      ctx.lineTo(cx - gap, cy);
      ctx.moveTo(cx + gap, cy);
      ctx.lineTo(cx + gap + arm, cy);
      ctx.moveTo(cx, cy - gap - arm);
      ctx.lineTo(cx, cy - gap);
      ctx.moveTo(cx, cy + gap);
      ctx.lineTo(cx, cy + gap + arm);
      ctx.stroke();

      ctx.fillStyle = 'rgba(56, 239, 185, 0.95)';
      ctx.fillRect(cx - 1, cy - 1, 2, 2);
    }
  }
}

export const ReplayScene3D: React.FC<ReplayScene3DProps> = ({
  data,
  playerMap,
  currentTimeRef,
  cameraMode,
  layers,
  selectedPlayerId,
  highlightedEvent,
  onCameraModeChange,
  onSelectPlayer,
  onCyclePlayer,
}) => {
  const containerRef = useRef<HTMLDivElement | null>(null);
  const hudCanvasRef = useRef<HTMLCanvasElement | null>(null);

  const [hudWatched, setHudWatched] = useState<{
    name: string;
    id: number;
    team: number;
    alive: boolean;
    zoom: number;
    x: number;
    y: number;
    z: number;
  } | null>(null);
  const [mapLoaded, setMapLoaded] = useState<boolean>(false);

  const dataRef = useRef(data);
  const playerMapRef = useRef(playerMap);
  const cameraModeRef = useRef(cameraMode);
  const layersRef = useRef(layers);
  const selectedIdRef = useRef(selectedPlayerId);
  const highlightedEventRef = useRef(highlightedEvent);
  const onSelectPlayerRef = useRef(onSelectPlayer);

  // Ref to trigger OrbitControls camera reset / fit-action cleanly from UI buttons
  const resetOrbitRef = useRef<((focusSelected?: boolean) => void) | null>(null);

  useEffect(() => { dataRef.current = data; }, [data]);
  useEffect(() => { playerMapRef.current = playerMap; }, [playerMap]);
  useEffect(() => { cameraModeRef.current = cameraMode; }, [cameraMode]);
  useEffect(() => { layersRef.current = layers; }, [layers]);
  useEffect(() => { selectedIdRef.current = selectedPlayerId; }, [selectedPlayerId]);
  useEffect(() => { highlightedEventRef.current = highlightedEvent; }, [highlightedEvent]);
  useEffect(() => { onSelectPlayerRef.current = onSelectPlayer; }, [onSelectPlayer]);

  const groundY = useMemo(() => computeGroundElevation(data), [data]);
  const actionCentroid = useMemo(() => computeActionCentroid(data), [data]);

  const handleResetCamera = useCallback(() => {
    resetOrbitRef.current?.(false);
  }, []);

  const handleFocusSelected = useCallback(() => {
    resetOrbitRef.current?.(true);
  }, []);

  useEffect(() => {
    const container = containerRef.current;
    if (!container) return;

    const bounds = data.worldBounds;
    const spanX = bounds.maxX - bounds.minX || 1024;
    const spanZ = bounds.maxZ - bounds.minZ || 1024;
    const centerX = (bounds.minX + bounds.maxX) * 0.5;
    const centerZ = -((bounds.minZ + bounds.maxZ) * 0.5); // BF2142 +Z -> Three.js -Z

    // 1. Renderer, Scene, Camera, OrbitControls
    const renderer = new THREE.WebGLRenderer({ antialias: true, powerPreference: 'high-performance' });
    renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
    renderer.outputColorSpace = THREE.SRGBColorSpace;
    renderer.domElement.className = 'three-canvas';
    container.insertBefore(renderer.domElement, container.firstChild);

    const scene = new THREE.Scene();
    scene.background = new THREE.Color(0x050910);
    scene.fog = new THREE.FogExp2(0x050910, 0.00085);

    const camera = new THREE.PerspectiveCamera(TABLE_FOV_DEG, 16 / 9, 0.2, 2400);

    const controls = new OrbitControls(camera, renderer.domElement);
    controls.enableDamping = true;
    controls.dampingFactor = 0.085;
    controls.enablePan = true;
    controls.screenSpacePanning = false;
    controls.maxPolarAngle = Math.PI * 0.47;
    controls.minPolarAngle = Math.PI * 0.06;
    controls.minDistance = 20;
    controls.maxDistance = 1000;

    const positionOrbitCamera = (focusSelected = false) => {
      let tx = actionCentroid.cx;
      let tz = actionCentroid.cz;
      let dist = Math.max(105, Math.min(360, actionCentroid.radius * 1.45));

      const selId = selectedIdRef.current;
      if (focusSelected && selId !== null) {
        const frame = sampleInterpolatedFrame(dataRef.current, playerMapRef.current, currentTimeRef.current);
        const sel = frame.players.find((p) => p.id === selId && p.alive);
        if (sel) {
          tx = sel.x;
          tz = -sel.z;
          dist = 85;
        }
      }

      controls.target.set(tx, groundY, tz);
      // South-looking-North at ~52 deg above the table so North (+Z BF2142 / -Z Three) is UP
      camera.position.set(
        tx,
        groundY + Math.sin(TABLE_PITCH_RAD) * dist,
        tz + Math.cos(TABLE_PITCH_RAD) * dist,
      );
      camera.fov = TABLE_FOV_DEG;
      camera.updateProjectionMatrix();
      controls.update();
    };

    resetOrbitRef.current = positionOrbitCamera;
    positionOrbitCamera(selectedIdRef.current !== null);

    // 2. Lighting
    const hemiLight = new THREE.HemisphereLight(0xb8dcff, 0x162233, 1.25);
    scene.add(hemiLight);

    const dirLight = new THREE.DirectionalLight(0xffffff, 0.85);
    dirLight.position.set(160, 280, 120);
    scene.add(dirLight);

    // 3. Tactical Table Ground Plane aligned 1:1 to worldBounds (sharp, dark-tinted for marker pop)
    const groundGeo = new THREE.PlaneGeometry(spanX, spanZ);
    const groundMatTextured = new THREE.MeshBasicMaterial({ color: 0x869bb2 }); // dark tactical tint, razor-sharp
    const groundMatPlain = new THREE.MeshBasicMaterial({ color: 0x0a121d });
    const groundMesh = new THREE.Mesh(groundGeo, groundMatPlain);
    groundMesh.rotation.x = -Math.PI / 2;
    groundMesh.position.set(centerX, groundY, centerZ);
    scene.add(groundMesh);

    // Crisp neon table perimeter frame around worldBounds
    const borderGeo = new THREE.EdgesGeometry(groundGeo);
    const borderMat = new THREE.LineBasicMaterial({ color: 0x2a547c, transparent: true, opacity: 0.75 });
    const borderLines = new THREE.LineSegments(borderGeo, borderMat);
    borderLines.rotation.x = -Math.PI / 2;
    borderLines.position.set(centerX, groundY + 0.05, centerZ);
    scene.add(borderLines);

    // Fallback Tactical Grid aligned to worldBounds
    const gridDivisions = Math.max(8, Math.min(64, Math.round(Math.max(spanX, spanZ) / 32)));
    const gridHelper = new THREE.GridHelper(Math.max(spanX, spanZ), gridDivisions, 0x264466, 0x132032);
    gridHelper.position.set(centerX, groundY + 0.03, centerZ);
    scene.add(gridHelper);

    // Load optional /maps/<mapName>.png texture
    let loadedTexture: THREE.Texture | null = null;
    let disposed = false;
    setMapLoaded(false);

    const loader = new THREE.TextureLoader();
    const base = import.meta.env.BASE_URL;
    const candidates = Array.from(new Set([
      `${base}maps/${data.mapName}.png`,
      `${base}maps/${data.mapName.toLowerCase()}.png`,
    ]));

    const tryLoadTex = (idx: number) => {
      if (disposed || idx >= candidates.length) return;
      loader.load(
        candidates[idx],
        (tex) => {
          if (disposed) {
            tex.dispose();
            return;
          }
          tex.colorSpace = THREE.SRGBColorSpace;
          tex.anisotropy = Math.min(8, renderer.capabilities.getMaxAnisotropy());
          tex.needsUpdate = true;
          loadedTexture = tex;
          groundMatTextured.map = tex;
          groundMatTextured.needsUpdate = true;
          setMapLoaded(true);
        },
        undefined,
        () => tryLoadTex(idx + 1),
      );
    };
    tryLoadTex(0);

    // 4. Shared Player Geometries & Materials
    const capsuleGeo = new THREE.CapsuleGeometry(0.42, 0.95, 6, 12);
    const headGeo = new THREE.SphereGeometry(0.28, 12, 10);
    const vehicleGeo = new THREE.BoxGeometry(1.75, 1.1, 2.7);
    const arrowGeo = new THREE.ConeGeometry(0.22, 0.62, 8);
    arrowGeo.rotateX(Math.PI / 2);

    // Short tactical aim ray (cylinder along +Z, unit length 1 -> scaled to 7..11m) + tip
    const aimRayGeo = new THREE.CylinderGeometry(0.06, 0.06, 1.0, 6);
    aimRayGeo.rotateX(Math.PI / 2);
    aimRayGeo.translate(0, 0, 0.5);
    const aimTipGeo = new THREE.ConeGeometry(0.22, 0.65, 8);
    aimTipGeo.rotateX(Math.PI / 2);

    // Chase/POV translucent view cone (used only in 3rd/1st person modes, never washes out 3D Table)
    const coneGeo = new THREE.ConeGeometry(1, 1, 16, 1, true);
    coneGeo.translate(0, -0.5, 0);
    coneGeo.rotateX(-Math.PI / 2);

    // Thin vertical elevation pin/stem (unit height 1 from y=0..1, anchored at groundY)
    const stemGeo = new THREE.CylinderGeometry(0.055, 0.055, 1.0, 6);
    stemGeo.translate(0, 0.5, 0);

    const baseDotGeo = new THREE.CircleGeometry(0.45, 16);
    baseDotGeo.rotateX(-Math.PI / 2);

    const footRingGeo = new THREE.RingGeometry(0.75, 1.08, 24);
    footRingGeo.rotateX(-Math.PI / 2);

    const matTeam1 = new THREE.MeshStandardMaterial({ color: 0x38bdf8, emissive: 0x075985, emissiveIntensity: 0.45, roughness: 0.35, metalness: 0.1 });
    const matTeam2 = new THREE.MeshStandardMaterial({ color: 0xf97316, emissive: 0x9a3412, emissiveIntensity: 0.45, roughness: 0.35, metalness: 0.1 });
    const matTeam0 = new THREE.MeshStandardMaterial({ color: 0x94a3b8, roughness: 0.5, metalness: 0.1 });
    const matHead1 = new THREE.MeshStandardMaterial({ color: 0xbae6fd, emissive: 0x0284c7, emissiveIntensity: 0.35, roughness: 0.3 });
    const matHead2 = new THREE.MeshStandardMaterial({ color: 0xfed7aa, emissive: 0xea580c, emissiveIntensity: 0.35, roughness: 0.3 });
    const matHead0 = new THREE.MeshStandardMaterial({ color: 0xe2e8f0, roughness: 0.4 });
    const matArrow = new THREE.MeshBasicMaterial({ color: 0xfef08a });
    const matAimRay1 = new THREE.MeshBasicMaterial({ color: 0x7dd3fc, transparent: true, opacity: 0.72 });
    const matAimRay2 = new THREE.MeshBasicMaterial({ color: 0xfdba74, transparent: true, opacity: 0.72 });
    const matAimRay0 = new THREE.MeshBasicMaterial({ color: 0xcbd5e1, transparent: true, opacity: 0.6 });
    const matAimTip1 = new THREE.MeshBasicMaterial({ color: 0xe0f2fe });
    const matAimTip2 = new THREE.MeshBasicMaterial({ color: 0xffedd5 });
    const matAimTip0 = new THREE.MeshBasicMaterial({ color: 0xf1f5f9 });
    const matCone1 = new THREE.MeshBasicMaterial({ color: 0x38bdf8, transparent: true, opacity: 0.12, side: THREE.DoubleSide, depthWrite: false });
    const matCone2 = new THREE.MeshBasicMaterial({ color: 0xf97316, transparent: true, opacity: 0.12, side: THREE.DoubleSide, depthWrite: false });
    const matCone0 = new THREE.MeshBasicMaterial({ color: 0x94a3b8, transparent: true, opacity: 0.10, side: THREE.DoubleSide, depthWrite: false });
    const matStem1 = new THREE.MeshBasicMaterial({ color: 0x38bdf8, transparent: true, opacity: 0.52 });
    const matStem2 = new THREE.MeshBasicMaterial({ color: 0xf97316, transparent: true, opacity: 0.52 });
    const matStem0 = new THREE.MeshBasicMaterial({ color: 0x94a3b8, transparent: true, opacity: 0.4 });
    const matBaseDot = new THREE.MeshBasicMaterial({ color: 0x050910, transparent: true, opacity: 0.7 });
    const matRingSelect = new THREE.MeshBasicMaterial({ color: 0xfacc15, side: THREE.DoubleSide });
    const matRingTarget = new THREE.MeshBasicMaterial({ color: 0xf43f5e, side: THREE.DoubleSide });

    const playerVisuals = new Map<number, PlayerVisual>();

    const getOrCreatePlayerVisual = (id: number, team: number): PlayerVisual => {
      const existing = playerVisuals.get(id);
      if (existing) return existing;

      const bodyMat = team === 1 ? matTeam1 : team === 2 ? matTeam2 : matTeam0;
      const headMat = team === 1 ? matHead1 : team === 2 ? matHead2 : matHead0;
      const coneMat = team === 1 ? matCone1 : team === 2 ? matCone2 : matCone0;
      const rayMat = team === 1 ? matAimRay1 : team === 2 ? matAimRay2 : matAimRay0;
      const tipMat = team === 1 ? matAimTip1 : team === 2 ? matAimTip2 : matAimTip0;
      const stemMat = team === 1 ? matStem1 : team === 2 ? matStem2 : matStem0;

      // Root group sits on the table surface (p.x, groundY, -p.z)
      const group = new THREE.Group();
      group.userData.playerId = id;

      // Thin vertical pin/stem from groundY up to p.y
      const stemMesh = new THREE.Mesh(stemGeo, stemMat);
      group.add(stemMesh);

      // Subtle anchor dot on the table plane
      const baseDotMesh = new THREE.Mesh(baseDotGeo, matBaseDot);
      baseDotMesh.position.y = 0.04;
      group.add(baseDotMesh);

      const ringMesh = new THREE.Mesh(footRingGeo, matRingSelect);
      ringMesh.position.y = 0.07;
      ringMesh.visible = false;
      group.add(ringMesh);

      // Body sub-group elevated to (p.y - groundY)
      const bodyGroup = new THREE.Group();
      group.add(bodyGroup);

      const infantryMesh = new THREE.Mesh(capsuleGeo, bodyMat);
      infantryMesh.position.y = 0.85;
      infantryMesh.userData.playerId = id;
      bodyGroup.add(infantryMesh);

      const headMesh = new THREE.Mesh(headGeo, headMat);
      headMesh.position.y = 1.62;
      headMesh.userData.playerId = id;
      bodyGroup.add(headMesh);

      const vehicleMesh = new THREE.Mesh(vehicleGeo, bodyMat);
      vehicleMesh.position.y = 0.65;
      vehicleMesh.visible = false;
      vehicleMesh.userData.playerId = id;
      bodyGroup.add(vehicleMesh);

      const dirPivot = new THREE.Group();
      dirPivot.position.y = 1.52;

      const arrowMesh = new THREE.Mesh(arrowGeo, matArrow);
      arrowMesh.position.z = 0.65;
      dirPivot.add(arrowMesh);

      const aimRayMesh = new THREE.Mesh(aimRayGeo, rayMat);
      dirPivot.add(aimRayMesh);

      const aimTipMesh = new THREE.Mesh(aimTipGeo, tipMat);
      dirPivot.add(aimTipMesh);

      const coneMesh = new THREE.Mesh(coneGeo, coneMat);
      dirPivot.add(coneMesh);

      bodyGroup.add(dirPivot);

      scene.add(group);
      const vis: PlayerVisual = {
        group,
        bodyGroup,
        infantryMesh,
        headMesh,
        vehicleMesh,
        dirPivot,
        arrowMesh,
        aimRayMesh,
        aimTipMesh,
        coneMesh,
        stemMesh,
        baseDotMesh,
        ringMesh,
        team,
      };
      playerVisuals.set(id, vis);
      return vis;
    };

    // 5. Crisp Neon UAV / Sonar Rings on the table surface
    const uavOuterGeo = new THREE.RingGeometry(0.978, 1.0, 64);
    uavOuterGeo.rotateX(-Math.PI / 2);
    const uavFillGeo = new THREE.CircleGeometry(1.0, 64);
    uavFillGeo.rotateX(-Math.PI / 2);
    const uavPulseGeo = new THREE.RingGeometry(0.972, 1.0, 64);
    uavPulseGeo.rotateX(-Math.PI / 2);
    const uavPool: UavVisual[] = [];

    const ensureUavPool = (count: number) => {
      while (uavPool.length < count) {
        const group = new THREE.Group();
        const outerMat = new THREE.MeshBasicMaterial({ color: 0x38bdf8, transparent: true, opacity: 0.9, side: THREE.DoubleSide, depthWrite: false });
        const fillMat = new THREE.MeshBasicMaterial({ color: 0x38bdf8, transparent: true, opacity: 0.045, side: THREE.DoubleSide, depthWrite: false });
        const pulseMat = new THREE.MeshBasicMaterial({ color: 0x38bdf8, transparent: true, opacity: 0.5, side: THREE.DoubleSide, depthWrite: false });
        const outerRing = new THREE.Mesh(uavOuterGeo, outerMat);
        const fillDisc = new THREE.Mesh(uavFillGeo, fillMat);
        const pulseRing = new THREE.Mesh(uavPulseGeo, pulseMat);
        group.add(fillDisc, outerRing, pulseRing);
        group.visible = false;
        scene.add(group);
        uavPool.push({ group, outerRing, fillDisc, pulseRing, outerMat, fillMat, pulseMat });
      }
    };

    // 6. Kill Laser Pool (glowing red/orange line from killer -> victim for 1.5s after KILL)
    const killImpactGeo = new THREE.RingGeometry(0.6, 1.15, 24);
    killImpactGeo.rotateX(-Math.PI / 2);
    const killLaserPool: KillLaserVisual[] = [];
    const MAX_KILL_LASERS = 16;

    const ensureKillLaserPool = (count: number) => {
      const capped = Math.min(MAX_KILL_LASERS, count);
      while (killLaserPool.length < capped) {
        const geo = new THREE.BufferGeometry().setFromPoints([
          new THREE.Vector3(0, 0, 0),
          new THREE.Vector3(0, 1, 0),
        ]);
        const mat = new THREE.LineBasicMaterial({
          color: 0xff4d4f,
          transparent: true,
          opacity: 0.95,
          depthTest: true,
        });
        const line = new THREE.Line(geo, mat);
        line.visible = false;
        scene.add(line);

        const impactMat = new THREE.MeshBasicMaterial({
          color: 0xf97316,
          transparent: true,
          opacity: 0.9,
          side: THREE.DoubleSide,
          depthWrite: false,
        });
        const impactRing = new THREE.Mesh(killImpactGeo, impactMat);
        impactRing.visible = false;
        scene.add(impactRing);

        killLaserPool.push({ line, geo, mat, impactRing, impactMat });
      }
    };

    // 7. Highlighted Event Engagement Beam (for clicked SNAP / LOCK / KILL events)
    const beamGeo = new THREE.BufferGeometry().setFromPoints([
      new THREE.Vector3(0, 0, 0),
      new THREE.Vector3(0, 1, 0),
    ]);
    const beamMat = new THREE.LineBasicMaterial({ color: 0xf59e0b, transparent: true, opacity: 0.92 });
    const eventBeam = new THREE.Line(beamGeo, beamMat);
    eventBeam.visible = false;
    scene.add(eventBeam);

    // Click picking via Raycaster (distinguish clean clicks from orbit drags)
    const raycaster = new THREE.Raycaster();
    const pointerNdc = new THREE.Vector2();
    let downX = 0;
    let downY = 0;

    const handlePointerDown = (ev: PointerEvent) => {
      downX = ev.clientX;
      downY = ev.clientY;
    };

    const handleCanvasClick = (ev: MouseEvent) => {
      if (cameraModeRef.current === 'first') return;
      if (Math.hypot(ev.clientX - downX, ev.clientY - downY) > 5) return; // was a drag/orbit

      const rect = renderer.domElement.getBoundingClientRect();
      pointerNdc.x = ((ev.clientX - rect.left) / Math.max(1, rect.width)) * 2 - 1;
      pointerNdc.y = -((ev.clientY - rect.top) / Math.max(1, rect.height)) * 2 + 1;
      raycaster.setFromCamera(pointerNdc, camera);
      const targets: THREE.Object3D[] = [];
      for (const v of playerVisuals.values()) {
        if (v.group.visible) {
          targets.push(v.infantryMesh, v.headMesh, v.vehicleMesh);
        }
      }
      const hits = raycaster.intersectObjects(targets, false);
      if (hits.length > 0) {
        const pid = hits[0].object.userData.playerId;
        if (typeof pid === 'number') {
          onSelectPlayerRef.current(pid);
        }
      }
    };
    renderer.domElement.addEventListener('pointerdown', handlePointerDown);
    renderer.domElement.addEventListener('click', handleCanvasClick);

    // Resize observer
    let viewportW = Math.max(1, container.clientWidth);
    let viewportH = Math.max(1, container.clientHeight);
    const updateSize = () => {
      viewportW = Math.max(1, container.clientWidth);
      viewportH = Math.max(1, container.clientHeight);
      renderer.setSize(viewportW, viewportH, false);
      camera.aspect = viewportW / viewportH;
      camera.updateProjectionMatrix();

      const hud = hudCanvasRef.current;
      if (hud) {
        const dpr = Math.min(window.devicePixelRatio || 1, 2);
        hud.width = Math.floor(viewportW * dpr);
        hud.height = Math.floor(viewportH * dpr);
      }
    };
    updateSize();

    const resizeObserver = new ResizeObserver(updateSize);
    resizeObserver.observe(container);

    // Reusable vectors
    const lookDirVec = new THREE.Vector3();
    const eyeVec = new THREE.Vector3();
    const lookTargetVec = new THREE.Vector3();
    const chasePosVec = new THREE.Vector3();
    const lastKnownPos = new THREE.Vector3(actionCentroid.cx, groundY + 2, actionCentroid.cz);
    const lastKnownDir = new THREE.Vector3(0, 0, -1);

    let prevMode: ThreeCameraSubMode = cameraModeRef.current;
    let lastFocusedEventObj: HighlightedEvent | null = null;
    let lastHudSync = 0;
    let rafId = 0;

    const animate = (nowMs: number) => {
      if (disposed) return;

      const curData = dataRef.current;
      const curLayers = layersRef.current;
      const mode = cameraModeRef.current;
      const curTime = currentTimeRef.current;

      // Handle sub-mode switch transitions cleanly
      if (mode !== prevMode) {
        if (mode === 'table') {
          positionOrbitCamera(selectedIdRef.current !== null);
        }
        prevMode = mode;
      }
      controls.enabled = mode === 'table';

      // When user clicks an event in the sidebar while in 3D Table mode, recenter orbit target smoothly
      const hlEv = highlightedEventRef.current;
      if (mode === 'table' && hlEv && hlEv !== lastFocusedEventObj) {
        lastFocusedEventObj = hlEv;
        const offset = camera.position.clone().sub(controls.target);
        controls.target.set(hlEv.event.x, groundY, -hlEv.event.z);
        camera.position.copy(controls.target).add(offset);
        controls.update();
      } else if (!hlEv) {
        lastFocusedEventObj = null;
      }

      // Ground texture vs tactical grid fallback
      const showTex = curLayers.showMapImage && loadedTexture !== null;
      groundMesh.material = showTex ? groundMatTextured : groundMatPlain;
      gridHelper.visible = !showTex;

      // Sample interpolated 60 FPS frame
      const frame = sampleInterpolatedFrame(curData, playerMapRef.current, curTime);
      const frameById = new Map<number, InterpolatedPlayer>();
      for (const p of frame.players) {
        if (p.alive) frameById.set(p.id, p);
      }

      // Resolve watched player (only auto-select when entering 3rd/1st person chase modes)
      let watched: InterpolatedPlayer | null = null;
      const selId = selectedIdRef.current;
      if (selId !== null) {
        watched = frameById.get(selId) ?? null;
      }
      if (mode !== 'table' && !watched && selId === null) {
        watched = frame.players.find((p) => p.alive) ?? null;
        if (watched) {
          onSelectPlayerRef.current(watched.id);
        }
      }

      const hlActive = hlEv !== null && Math.abs(curTime - hlEv.event.t) <= 3.5;

      // Update player visuals
      const isTable = mode === 'table';
      for (const p of frame.players) {
        if (!p.alive) continue;

        const vis = getOrCreatePlayerVisual(p.id, p.team);
        const hideOwnMesh = mode === 'first' && watched !== null && p.id === watched.id;
        vis.group.visible = !hideOwnMesh;

        // Anchor root group on table surface; elevate bodyGroup + scale vertical stem
        const elev = Math.max(0, p.y - groundY);
        vis.group.position.set(p.x, groundY, -p.z);
        vis.bodyGroup.position.y = elev;

        const showStem = isTable || elev > 0.15;
        vis.stemMesh.visible = showStem && elev > 0.05;
        if (vis.stemMesh.visible) {
          vis.stemMesh.scale.set(1, elev, 1);
        }
        vis.baseDotMesh.visible = isTable;

        vis.infantryMesh.visible = !p.veh;
        vis.headMesh.visible = !p.veh;
        vis.vehicleMesh.visible = p.veh;

        // Direction indicator: clean short tactical aim ray in 3D Table, classic arrow/cone in 3rd/1st
        const dirLen = Math.hypot(p.dx, p.dy, p.dz);
        if (dirLen > 0.02) {
          lookDirVec.set(p.dx / dirLen, p.dy / dirLen, -p.dz / dirLen);
          lookTargetVec.set(
            p.x + lookDirVec.x * 10,
            p.y + 1.52 + lookDirVec.y * 10,
            -p.z + lookDirVec.z * 10,
          );
          vis.dirPivot.lookAt(lookTargetVec);

          if (p.veh) {
            vis.vehicleMesh.rotation.y = Math.atan2(lookDirVec.x, lookDirVec.z);
          }

          if (isTable) {
            vis.coneMesh.visible = false;
            vis.arrowMesh.visible = !curLayers.showCones;
            if (curLayers.showCones) {
              const isZoomed = p.zoom > 0.04 && p.zoom < 0.8;
              const rayLen = isZoomed ? 10.5 : 7.0;
              vis.aimRayMesh.visible = true;
              vis.aimRayMesh.scale.set(1, 1, rayLen);
              vis.aimTipMesh.visible = true;
              vis.aimTipMesh.position.z = rayLen;
            } else {
              vis.aimRayMesh.visible = false;
              vis.aimTipMesh.visible = false;
            }
          } else {
            vis.aimRayMesh.visible = false;
            vis.aimTipMesh.visible = false;
            vis.arrowMesh.visible = true;
            if (curLayers.showCones) {
              const isZoomed = p.zoom > 0.04 && p.zoom < 0.8;
              const len = isZoomed ? 28 : 11;
              const spreadR = isZoomed ? len * 0.14 : len * 0.32;
              vis.coneMesh.visible = true;
              vis.coneMesh.scale.set(spreadR, spreadR, len);
            } else {
              vis.coneMesh.visible = false;
            }
          }
        } else {
          vis.aimRayMesh.visible = false;
          vis.aimTipMesh.visible = false;
          vis.coneMesh.visible = false;
          vis.arrowMesh.visible = false;
        }

        // Selection / Event Highlight Foot Ring
        const isSelected = p.id === selId;
        const isEvTarget = hlActive && hlEv !== null && p.id === hlEv.targetId;
        const isEvActor = hlActive && hlEv !== null && p.id === hlEv.actorId;
        if (isSelected || isEvTarget || isEvActor) {
          vis.ringMesh.visible = true;
          vis.ringMesh.material = isEvTarget ? matRingTarget : matRingSelect;
        } else {
          vis.ringMesh.visible = false;
        }
      }

      // Hide players not alive in this frame
      for (const [id, vis] of playerVisuals) {
        if (!frameById.has(id)) {
          vis.group.visible = false;
        }
      }

      // Update crisp neon UAV / Sonar rings on table surface
      if (curLayers.showUavs && frame.uavs.length > 0) {
        ensureUavPool(frame.uavs.length);
        const pulsePhase = (nowMs % 2400) / 2400;
        for (let i = 0; i < uavPool.length; i++) {
          const uv = uavPool[i];
          if (i < frame.uavs.length) {
            const u = frame.uavs[i];
            const col = u.team === 1
              ? (u.type === 'sonar' ? 0x2dd4bf : 0x38bdf8)
              : u.team === 2
                ? (u.type === 'sonar' ? 0xfb7185 : 0xf97316)
                : 0xfbbf24;
            uv.outerMat.color.setHex(col);
            uv.fillMat.color.setHex(col);
            uv.pulseMat.color.setHex(col);
            uv.pulseMat.opacity = (1 - pulsePhase) * 0.55;

            uv.group.visible = true;
            uv.group.position.set(u.x, groundY + 0.09, -u.z);
            uv.outerRing.scale.setScalar(u.r);
            uv.fillDisc.scale.setScalar(u.r);
            uv.pulseRing.scale.setScalar(Math.max(0.5, u.r * pulsePhase));
          } else {
            uv.group.visible = false;
          }
        }
      } else {
        for (const uv of uavPool) uv.group.visible = false;
      }

      // Update Kill Laser Effects (1.5s glowing red/orange line from killer to victim)
      let activeKillCount = 0;
      const activeKills: Array<{
        ev: typeof curData.events[number];
        age: number;
      }> = [];

      for (const ev of curData.events) {
        if (ev.type !== 'KILL' || ev.actorId < 0 || ev.targetId < 0) continue;
        const age = curTime - ev.t;
        if (age >= 0 && age <= KILL_LASER_DURATION_SEC) {
          activeKills.push({ ev, age });
          if (activeKills.length >= MAX_KILL_LASERS) break;
        }
      }

      if (activeKills.length > 0) {
        ensureKillLaserPool(activeKills.length);
        for (let i = 0; i < activeKills.length && i < killLaserPool.length; i++) {
          const { ev, age } = activeKills[i];
          const killer = frameById.get(ev.actorId);
          const victim = frameById.get(ev.targetId);

          // Resolve killer pos (current tick -> slightly before kill time fallback)
          let kx = 0;
          let ky = groundY + 1.5;
          let kz = 0;
          let hasKiller = false;
          if (killer) {
            kx = killer.x;
            ky = killer.y + 1.45;
            kz = -killer.z;
            hasKiller = true;
          } else {
            const preFrame = sampleInterpolatedFrame(curData, playerMapRef.current, Math.max(0, ev.t - 0.1));
            const preKiller = preFrame.players.find((p) => p.id === ev.actorId);
            if (preKiller) {
              kx = preKiller.x;
              ky = preKiller.y + 1.45;
              kz = -preKiller.z;
              hasKiller = true;
            }
          }

          // Resolve victim pos (current tick -> event death coord fallback)
          let vx = ev.x;
          let vy = groundY + 1.4;
          let vz = -ev.z;
          if (victim) {
            vx = victim.x;
            vy = victim.y + 1.4;
            vz = -victim.z;
          } else {
            const preFrame = sampleInterpolatedFrame(curData, playerMapRef.current, Math.max(0, ev.t - 0.12));
            const preVictim = preFrame.players.find((p) => p.id === ev.targetId);
            if (preVictim) {
              vx = preVictim.x;
              vy = preVictim.y + 1.4;
              vz = -preVictim.z;
            }
          }

          if (!hasKiller) continue;

          const kl = killLaserPool[activeKillCount++];
          const fade = Math.max(0, 1 - age / KILL_LASER_DURATION_SEC);
          const posAttr = kl.geo.getAttribute('position') as THREE.BufferAttribute;
          posAttr.setXYZ(0, kx, ky, kz);
          posAttr.setXYZ(1, vx, vy, vz);
          posAttr.needsUpdate = true;

          // Glow red -> bright orange-red as it fades
          kl.mat.color.setHex(age < 0.35 ? 0xff4d4f : 0xf97316);
          kl.mat.opacity = 0.95 * fade;
          kl.line.visible = true;

          kl.impactRing.position.set(vx, groundY + 0.12, vz);
          kl.impactRing.scale.setScalar(0.9 + (1 - fade) * 2.4);
          kl.impactMat.opacity = 0.85 * fade;
          kl.impactRing.visible = true;
        }
      }
      for (let i = activeKillCount; i < killLaserPool.length; i++) {
        killLaserPool[i].line.visible = false;
        killLaserPool[i].impactRing.visible = false;
      }

      // Update highlighted event 3D engagement beam (for SNAP / LOCK)
      eventBeam.visible = false;
      if (hlActive && hlEv && hlEv.event.type !== 'KILL') {
        const actor = frameById.get(hlEv.actorId);
        const target = frameById.get(hlEv.targetId);
        if (actor && target) {
          const posAttr = beamGeo.getAttribute('position') as THREE.BufferAttribute;
          posAttr.setXYZ(0, actor.x, actor.y + 1.55, -actor.z);
          posAttr.setXYZ(1, target.x, target.y + 1.55, -target.z);
          posAttr.needsUpdate = true;
          beamMat.color.setHex(eventHex(hlEv.event.type));
          eventBeam.visible = true;
        }
      }

      // Update Camera
      if (watched) {
        lastKnownPos.set(watched.x, watched.y, -watched.z);
        const dLen = Math.hypot(watched.dx, watched.dy, watched.dz);
        if (dLen > 0.02) {
          lastKnownDir.set(watched.dx / dLen, watched.dy / dLen, -watched.dz / dLen);
        }
      }

      if (mode === 'table') {
        if (Math.abs(camera.fov - TABLE_FOV_DEG) > 0.05) {
          camera.fov = TABLE_FOV_DEG;
          camera.updateProjectionMatrix();
        }
        controls.update();
      } else {
        let desiredFov = BASE_FOV_DEG;
        if (mode === 'first') {
          eyeVec.set(lastKnownPos.x, lastKnownPos.y + 1.6, lastKnownPos.z);
          lookTargetVec.copy(eyeVec).addScaledVector(lastKnownDir, 50);
          camera.position.copy(eyeVec);
          camera.lookAt(lookTargetVec);

          if (watched && watched.zoom >= 0.05 && watched.zoom < 0.95) {
            desiredFov = Math.max(8, Math.min(BASE_FOV_DEG, BASE_FOV_DEG * watched.zoom));
          }
        } else {
          // 3rd Person Chase Camera
          chasePosVec.copy(lastKnownPos).addScaledVector(lastKnownDir, -5.0);
          chasePosVec.y = Math.max(groundY + 0.6, lastKnownPos.y + 2.5);
          lookTargetVec.set(
            lastKnownPos.x + lastKnownDir.x * 20,
            lastKnownPos.y + 1.45 + lastKnownDir.y * 20,
            lastKnownPos.z + lastKnownDir.z * 20,
          );
          camera.position.copy(chasePosVec);
          camera.lookAt(lookTargetVec);
        }

        if (Math.abs(camera.fov - desiredFov) > 0.05) {
          camera.fov = desiredFov;
          camera.updateProjectionMatrix();
        }
      }

      renderer.render(scene, camera);

      // Draw 2D HUD overlay (projected nameplates + 1st-person reticle)
      const hud = hudCanvasRef.current;
      if (hud) {
        const hudCtx = hud.getContext('2d');
        if (hudCtx) {
          const dpr = Math.min(window.devicePixelRatio || 1, 2);
          hudCtx.save();
          hudCtx.scale(dpr, dpr);
          drawReticleAndHud(
            hudCtx,
            viewportW,
            viewportH,
            mode,
            watched,
            selId,
            frame.players,
            camera,
            curLayers.showNames,
            hlEv,
            curTime,
          );
          hudCtx.restore();
        }
      }

      // Throttled HUD state sync (~10 Hz)
      if (nowMs - lastHudSync >= 100) {
        lastHudSync = nowMs;
        if (watched) {
          setHudWatched({
            name: watched.name,
            id: watched.id,
            team: watched.team,
            alive: true,
            zoom: watched.zoom,
            x: watched.x,
            y: watched.y,
            z: watched.z,
          });
        } else if (selId !== null) {
          const meta = playerMapRef.current.get(selId);
          setHudWatched({
            name: meta?.name ?? `Player #${selId}`,
            id: selId,
            team: meta?.team ?? 0,
            alive: false,
            zoom: 1,
            x: lastKnownPos.x,
            y: lastKnownPos.y,
            z: -lastKnownPos.z,
          });
        } else {
          setHudWatched(null);
        }
      }

      rafId = requestAnimationFrame(animate);
    };

    rafId = requestAnimationFrame(animate);

    return () => {
      disposed = true;
      resetOrbitRef.current = null;
      cancelAnimationFrame(rafId);
      resizeObserver.disconnect();
      renderer.domElement.removeEventListener('pointerdown', handlePointerDown);
      renderer.domElement.removeEventListener('click', handleCanvasClick);
      controls.dispose();

      if (loadedTexture) {
        loadedTexture.dispose();
        loadedTexture = null;
      }

      groundGeo.dispose();
      groundMatTextured.dispose();
      groundMatPlain.dispose();
      borderGeo.dispose();
      borderMat.dispose();
      gridHelper.geometry.dispose();
      if (Array.isArray(gridHelper.material)) {
        gridHelper.material.forEach((m) => m.dispose());
      } else {
        gridHelper.material.dispose();
      }

      capsuleGeo.dispose();
      headGeo.dispose();
      vehicleGeo.dispose();
      arrowGeo.dispose();
      aimRayGeo.dispose();
      aimTipGeo.dispose();
      coneGeo.dispose();
      stemGeo.dispose();
      baseDotGeo.dispose();
      footRingGeo.dispose();

      matTeam1.dispose();
      matTeam2.dispose();
      matTeam0.dispose();
      matHead1.dispose();
      matHead2.dispose();
      matHead0.dispose();
      matArrow.dispose();
      matAimRay1.dispose();
      matAimRay2.dispose();
      matAimRay0.dispose();
      matAimTip1.dispose();
      matAimTip2.dispose();
      matAimTip0.dispose();
      matCone1.dispose();
      matCone2.dispose();
      matCone0.dispose();
      matStem1.dispose();
      matStem2.dispose();
      matStem0.dispose();
      matBaseDot.dispose();
      matRingSelect.dispose();
      matRingTarget.dispose();

      uavOuterGeo.dispose();
      uavFillGeo.dispose();
      uavPulseGeo.dispose();
      for (const uv of uavPool) {
        uv.outerMat.dispose();
        uv.fillMat.dispose();
        uv.pulseMat.dispose();
      }

      killImpactGeo.dispose();
      for (const kl of killLaserPool) {
        kl.geo.dispose();
        kl.mat.dispose();
        kl.impactMat.dispose();
      }

      beamGeo.dispose();
      beamMat.dispose();

      renderer.dispose();
      if (renderer.domElement.parentNode === container) {
        container.removeChild(renderer.domElement);
      }
    };
  }, [actionCentroid, currentTimeRef, data, groundY]);

  return (
    <div ref={containerRef} className="canvas-stage three-stage">
      <canvas ref={hudCanvasRef} className="three-hud-canvas" />

      {/* Top-left Tactical 3D Controls & Secondary Camera Sub-Mode Selector */}
      <div className="three-hud-bar">
        <div className="three-submode-group" role="group" aria-label="3D Camera Submode">
          <span className="three-submode-label">Cam</span>
          <button
            type="button"
            className={`three-submode-btn ${cameraMode === 'table' ? 'active' : ''}`}
            onClick={() => onCameraModeChange('table')}
            title="Tactical 3D Table (Orbit / Pan / Zoom)"
          >
            Orbit
          </button>
          <button
            type="button"
            className={`three-submode-btn ${cameraMode === 'third' ? 'active' : ''}`}
            onClick={() => onCameraModeChange('third')}
            title="3rd Person Chase Camera (Extra)"
          >
            3rd
          </button>
          <button
            type="button"
            className={`three-submode-btn ${cameraMode === 'first' ? 'active' : ''}`}
            onClick={() => onCameraModeChange('first')}
            title="1st Person POV Camera (Extra)"
          >
            1st
          </button>
        </div>

        {cameraMode === 'table' ? (
          <>
            <button
              type="button"
              className="map-ctrl-btn wide"
              onClick={handleResetCamera}
              title="Reset 50° camera angle and frame the action"
            >
              Fit Action
            </button>
            {selectedPlayerId !== null && (
              <button
                type="button"
                className="map-ctrl-btn wide"
                onClick={handleFocusSelected}
                title="Center table camera on selected player"
              >
                Focus Player
              </button>
            )}
            <span className="three-hint-pill">
              LMB Orbit · RMB Pan · Scroll Zoom{!mapLoaded ? ' · Grid' : ''}
            </span>
          </>
        ) : (
          <>
            <button
              type="button"
              className="map-ctrl-btn"
              onClick={() => onCyclePlayer(-1)}
              title="Previous alive player"
            >
              ◀
            </button>
            <div className="three-watched-pill">
              <span
                className="tooltip-dot"
                style={{ backgroundColor: hudWatched ? teamCss(hudWatched.team) : '#64748b' }}
              />
              <span className="three-watched-name">
                {hudWatched ? hudWatched.name : 'No alive player'}
              </span>
              {hudWatched && !hudWatched.alive && (
                <span className="three-wait-tag">WAIT</span>
              )}
              {hudWatched && hudWatched.alive && hudWatched.zoom > 0.04 && hudWatched.zoom < 0.95 && (
                <span className="badge-zoom">
                  {hudWatched.zoom < 0.75 ? 'SCOPE' : 'ADS'} {(1 / hudWatched.zoom).toFixed(1)}x
                </span>
              )}
            </div>
            <button
              type="button"
              className="map-ctrl-btn"
              onClick={() => onCyclePlayer(1)}
              title="Next alive player"
            >
              ▶
            </button>
          </>
        )}
      </div>

      {/* Bottom-right coordinates when a player is selected/watched */}
      {hudWatched && (
        <div className="canvas-coords-pill">
          <span>{hudWatched.name}</span>
          <span>X {hudWatched.x.toFixed(1)}</span>
          <span>Y {hudWatched.y.toFixed(1)}</span>
          <span>Z {hudWatched.z.toFixed(1)}</span>
        </div>
      )}
    </div>
  );
};

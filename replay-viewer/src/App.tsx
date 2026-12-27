import React, { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import { EventsPanel } from './components/EventsPanel';
import { ReplayCanvas } from './components/ReplayCanvas';
import { ReplayScene3D } from './components/ReplayScene3D';
import { TimelineControls } from './components/TimelineControls';
import type {
  CameraMode,
  EventFilterType,
  HighlightedEvent,
  LayerToggles,
  MatchEvent,
  MatchReplayData,
} from './types/replay';
import {
  buildPlayerMetaMap,
  formatMapName,
  parseMatchReplayJson,
  sampleInterpolatedFrame,
} from './utils/replayEngine';

export function App() {
  const [matchData, setMatchData] = useState<MatchReplayData | null>(null);
  const [sourceName, setSourceName] = useState<string>('');
  const [loadError, setLoadError] = useState<string | null>(null);
  const [isLoadingDemo, setIsLoadingDemo] = useState<boolean>(false);
  const [isDraggingFile, setIsDraggingFile] = useState<boolean>(false);

  // Playback state
  const [isPlaying, setIsPlaying] = useState<boolean>(false);
  const [speed, setSpeed] = useState<number>(1);
  const [displayTime, setDisplayTime] = useState<number>(0);
  const currentTimeRef = useRef<number>(0);

  // Camera & Visual layers
  const [cameraMode, setCameraMode] = useState<CameraMode>('2d');
  const [layers, setLayers] = useState<LayerToggles>({
    showMapImage: true,
    showNames: true,
    showCones: true,
    showUavs: true,
    showHeatmap: false,
  });

  // Selection & Event Sidebar state
  const [selectedPlayerId, setSelectedPlayerId] = useState<number | null>(null);
  const [filterType, setFilterType] = useState<EventFilterType>('ALL');
  const [filterByPlayer, setFilterByPlayer] = useState<boolean>(false);
  const [highlightedEvent, setHighlightedEvent] = useState<HighlightedEvent | null>(null);

  const fileInputRef = useRef<HTMLInputElement | null>(null);
  const dragDepthRef = useRef<number>(0);

  const playerMap = useMemo(
    () => (matchData ? buildPlayerMetaMap(matchData.players) : new Map()),
    [matchData],
  );

  const loadParsedReplay = useCallback((raw: unknown, label: string) => {
    const parsed = parseMatchReplayJson(raw);
    currentTimeRef.current = 0;
    setDisplayTime(0);
    setMatchData(parsed);
    setSourceName(label);
    setLoadError(null);
    setSelectedPlayerId(null);
    setFilterByPlayer(false);
    setFilterType('ALL');
    setHighlightedEvent(null);
    setIsPlaying(true);
  }, []);

  const handleFile = useCallback(async (file: File) => {
    try {
      setLoadError(null);
      if (file.size === 0) {
        throw new Error('The selected file is empty. Please choose a valid export_match.json telemetry file.');
      }
      if (file.size > 50 * 1024 * 1024) {
        throw new Error('Telemetry file exceeds 50 MB limit.');
      }
      const text = await file.text();
      if (text.trim().length === 0) {
        throw new Error('The selected file is empty. Please choose a valid export_match.json telemetry file.');
      }
      let json: unknown;
      try {
        json = JSON.parse(text);
      } catch {
        throw new Error('Malformed JSON file: unable to parse telemetry data.');
      }
      loadParsedReplay(json, file.name);
    } catch (err) {
      setLoadError(err instanceof Error ? err.message : 'Failed to parse JSON file.');
    }
  }, [loadParsedReplay]);

  const handleLoadDemo = useCallback(async () => {
    try {
      setIsLoadingDemo(true);
      setLoadError(null);
      const sampleUrl = `${import.meta.env.BASE_URL}demo_match.json`;
      const resp = await fetch(sampleUrl);
      if (!resp.ok) {
        throw new Error(`Could not fetch bundled sample match (HTTP ${resp.status}).`);
      }
      const json = await resp.json();
      loadParsedReplay(json, 'Sample Match');
    } catch (err) {
      setLoadError(err instanceof Error ? err.message : 'Failed to load sample match.');
    } finally {
      setIsLoadingDemo(false);
    }
  }, [loadParsedReplay]);

  const handleSeek = useCallback((timeSec: number) => {
    if (!matchData) return;
    const clamped = Math.max(0, Math.min(matchData.durationSec, timeSec));
    currentTimeRef.current = clamped;
    setDisplayTime(clamped);
  }, [matchData]);

  const handleTogglePlay = useCallback(() => {
    if (!matchData) return;
    setIsPlaying((prev) => {
      if (!prev && currentTimeRef.current >= matchData.durationSec - 0.02) {
        currentTimeRef.current = 0;
        setDisplayTime(0);
      }
      return !prev;
    });
  }, [matchData]);

  const handleEventClick = useCallback((event: MatchEvent, index: number) => {
    const targetTime = Math.max(0, event.t - 0.5);
    handleSeek(targetTime);
    setHighlightedEvent({
      eventIndex: index,
      event,
      actorId: event.actorId,
      targetId: event.targetId,
    });
    if (event.actorId >= 0) {
      setSelectedPlayerId(event.actorId);
    }
  }, [handleSeek]);

  const handleSelectPlayer = useCallback((playerId: number | null) => {
    setSelectedPlayerId(playerId);
    if (playerId === null) {
      setFilterByPlayer(false);
    }
  }, []);

  const handleCameraModeChange = useCallback((nextMode: CameraMode) => {
    setCameraMode(nextMode);
    if ((nextMode === 'third' || nextMode === 'first') && selectedPlayerId === null && matchData) {
      const frame = sampleInterpolatedFrame(matchData, playerMap, currentTimeRef.current);
      const firstAlive = frame.players.find((p) => p.alive);
      if (firstAlive) {
        setSelectedPlayerId(firstAlive.id);
      } else if (matchData.players.length > 0) {
        setSelectedPlayerId(matchData.players[0].id);
      }
    }
  }, [matchData, playerMap, selectedPlayerId]);

  const handleCyclePlayer = useCallback((delta: number) => {
    if (!matchData) return;
    const frame = sampleInterpolatedFrame(matchData, playerMap, currentTimeRef.current);
    const alive = frame.players.filter((p) => p.alive).sort((a, b) => a.id - b.id);
    if (alive.length === 0) return;
    const curIdx = alive.findIndex((p) => p.id === selectedPlayerId);
    const nextIdx = curIdx < 0
      ? 0
      : (curIdx + delta + alive.length) % alive.length;
    setSelectedPlayerId(alive[nextIdx].id);
  }, [matchData, playerMap, selectedPlayerId]);

  // 60 FPS playback clock driving currentTimeRef (with throttled React state sync for UI chrome)
  useEffect(() => {
    if (!isPlaying || !matchData) return;

    let rafId = 0;
    let lastTs = performance.now();
    let lastUiSync = lastTs;
    const maxTime = matchData.durationSec;

    const step = (now: number) => {
      const dtSec = Math.min(0.1, Math.max(0, (now - lastTs) / 1000));
      lastTs = now;

      let next = currentTimeRef.current + dtSec * speed;
      if (next >= maxTime) {
        next = maxTime;
        currentTimeRef.current = next;
        setDisplayTime(next);
        setIsPlaying(false);
        return;
      }

      currentTimeRef.current = next;
      if (now - lastUiSync >= 50) {
        lastUiSync = now;
        setDisplayTime(next);
      }

      rafId = requestAnimationFrame(step);
    };

    rafId = requestAnimationFrame(step);
    return () => cancelAnimationFrame(rafId);
  }, [isPlaying, matchData, speed]);

  // Keyboard shortcuts: Spacebar (Play/Pause), Left/Right arrows (step seek)
  useEffect(() => {
    const onKeyDown = (e: KeyboardEvent) => {
      const tag = (e.target as HTMLElement | null)?.tagName;
      if (tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT') return;
      if (!matchData) return;

      if (e.code === 'Space') {
        e.preventDefault();
        handleTogglePlay();
      } else if (e.code === 'ArrowLeft') {
        e.preventDefault();
        handleSeek(currentTimeRef.current - (e.shiftKey ? 5 : 1));
      } else if (e.code === 'ArrowRight') {
        e.preventDefault();
        handleSeek(currentTimeRef.current + (e.shiftKey ? 5 : 1));
      }
    };
    window.addEventListener('keydown', onKeyDown);
    return () => window.removeEventListener('keydown', onKeyDown);
  }, [handleSeek, handleTogglePlay, matchData]);

  // Global drag-and-drop for .json telemetry files
  const handleDragEnter = useCallback((e: React.DragEvent) => {
    e.preventDefault();
    dragDepthRef.current++;
    if (e.dataTransfer.types.includes('Files')) {
      setIsDraggingFile(true);
    }
  }, []);

  const handleDragOver = useCallback((e: React.DragEvent) => {
    e.preventDefault();
  }, []);

  const handleDragLeave = useCallback((e: React.DragEvent) => {
    e.preventDefault();
    dragDepthRef.current = Math.max(0, dragDepthRef.current - 1);
    if (dragDepthRef.current === 0) {
      setIsDraggingFile(false);
    }
  }, []);

  const handleDrop = useCallback((e: React.DragEvent) => {
    e.preventDefault();
    dragDepthRef.current = 0;
    setIsDraggingFile(false);
    const file = e.dataTransfer.files?.[0];
    if (file) {
      void handleFile(file);
    }
  }, [handleFile]);

  const toggleLayer = useCallback((key: keyof LayerToggles) => {
    setLayers((prev) => ({ ...prev, [key]: !prev[key] }));
  }, []);

  const selectedPlayerLive = useMemo(() => {
    if (!matchData || selectedPlayerId === null) return null;
    const frame = sampleInterpolatedFrame(matchData, playerMap, displayTime);
    return frame.players.find((p) => p.id === selectedPlayerId) ?? null;
  }, [displayTime, matchData, playerMap, selectedPlayerId]);

  return (
    <div
      className="app-shell"
      onDragEnter={handleDragEnter}
      onDragOver={handleDragOver}
      onDragLeave={handleDragLeave}
      onDrop={handleDrop}
    >
      {/* Top Navigation & Layer Bar */}
      <header className="top-bar">
        <div className="brand-block">
          <span className="brand-dot" />
          <div className="brand-text">
            <h1>BF2142 REPLAY VIEWER</h1>
            {matchData ? (
              <span className="match-subtitle">
                {formatMapName(matchData.mapName)} · {matchData.players.length} players · {matchData.ticks.length} ticks
                {sourceName ? ` · ${sourceName}` : ''}
              </span>
            ) : (
              <span className="match-subtitle">BattleRecorder 2D Tactical Telemetry</span>
            )}
          </div>
        </div>

        {matchData && (
          <div className="toolbar-controls">
            <div className="camera-mode-group" role="group" aria-label="View Mode">
              <button
                type="button"
                className={`cam-mode-btn ${cameraMode === '2d' ? 'active' : ''}`}
                onClick={() => handleCameraModeChange('2d')}
              >
                2D
              </button>
              <button
                type="button"
                className={`cam-mode-btn ${cameraMode !== '2d' ? 'active' : ''}`}
                onClick={() => handleCameraModeChange('table')}
              >
                3D Table
              </button>
            </div>

            <div className="layer-toggles">
              <button
                type="button"
                className={`layer-btn ${layers.showMapImage ? 'active' : ''}`}
                onClick={() => toggleLayer('showMapImage')}
                title="Toggle background minimap PNG vs tactical grid"
              >
                Map PNG
              </button>
              <button
                type="button"
                className={`layer-btn ${layers.showNames ? 'active' : ''}`}
                onClick={() => toggleLayer('showNames')}
              >
                Names
              </button>
              <button
                type="button"
                className={`layer-btn ${layers.showCones ? 'active' : ''}`}
                onClick={() => toggleLayer('showCones')}
              >
                View Cones
              </button>
              <button
                type="button"
                className={`layer-btn ${layers.showUavs ? 'active' : ''}`}
                onClick={() => toggleLayer('showUavs')}
              >
                UAV / Sonar
              </button>
              {cameraMode === '2d' && (
                <button
                  type="button"
                  className={`layer-btn ${layers.showHeatmap ? 'active heat' : ''}`}
                  onClick={() => toggleLayer('showHeatmap')}
                >
                  Kill Heatmap
                </button>
              )}
            </div>
          </div>
        )}

        <div className="top-actions">
          <button
            type="button"
            className="action-btn secondary"
            onClick={() => fileInputRef.current?.click()}
          >
            Open JSON
          </button>
          <button
            type="button"
            className="action-btn primary"
            onClick={handleLoadDemo}
            disabled={isLoadingDemo}
          >
            {isLoadingDemo ? 'Loading…' : 'Load Sample Match'}
          </button>
          <input
            ref={fileInputRef}
            type="file"
            accept=".json,application/json"
            hidden
            onChange={(e) => {
              const file = e.target.files?.[0];
              if (file) void handleFile(file);
              e.target.value = '';
            }}
          />
        </div>
      </header>

      {loadError && (
        <div className="error-banner">
          <span>Error loading telemetry: {loadError}</span>
          <button type="button" onClick={() => setLoadError(null)}>Dismiss</button>
        </div>
      )}

      {/* Main Content */}
      {!matchData ? (
        <main className="empty-state">
          <div className="drop-card">
            <div className="drop-icon">⌖</div>
            <h2>Load a BF2142 Match Recording</h2>
            <p>
              Drag and drop an <code>export_match.json</code> file anywhere on this window,
              pick a file from disk, or launch the bundled BattleRecorder sample match in one click.
            </p>
            <div className="drop-actions">
              <button
                type="button"
                className="action-btn primary lg"
                onClick={handleLoadDemo}
                disabled={isLoadingDemo}
              >
                {isLoadingDemo ? 'Loading Sample Match…' : '▶ Load Sample Match'}
              </button>
              <button
                type="button"
                className="action-btn secondary lg"
                onClick={() => fileInputRef.current?.click()}
              >
                Choose export_match.json
              </button>
            </div>
            <div className="drop-hints">
              <span>Space: Play/Pause</span>
              <span>·</span>
              <span>Scroll: Zoom</span>
              <span>·</span>
              <span>Drag: Pan</span>
              <span>·</span>
              <span>Click Player / Event: Inspect</span>
            </div>
          </div>
        </main>
      ) : (
        <main className="viewer-workspace">
          <section className="canvas-column">
            {cameraMode === '2d' ? (
              <ReplayCanvas
                data={matchData}
                playerMap={playerMap}
                currentTimeRef={currentTimeRef}
                layers={layers}
                selectedPlayerId={selectedPlayerId}
                highlightedEvent={highlightedEvent}
                onSelectPlayer={handleSelectPlayer}
              />
            ) : (
              <ReplayScene3D
                data={matchData}
                playerMap={playerMap}
                currentTimeRef={currentTimeRef}
                cameraMode={cameraMode}
                layers={layers}
                selectedPlayerId={selectedPlayerId}
                highlightedEvent={highlightedEvent}
                onCameraModeChange={(subMode) => handleCameraModeChange(subMode)}
                onSelectPlayer={handleSelectPlayer}
                onCyclePlayer={handleCyclePlayer}
              />
            )}
            <TimelineControls
              currentTime={displayTime}
              durationSec={matchData.durationSec}
              isPlaying={isPlaying}
              speed={speed}
              events={matchData.events}
              tickRateHz={matchData.tickRateHz}
              onTogglePlay={handleTogglePlay}
              onSeek={handleSeek}
              onSpeedChange={setSpeed}
              onEventMarkerClick={handleEventClick}
            />
          </section>

          <EventsPanel
            events={matchData.events}
            playerMap={playerMap}
            filterType={filterType}
            filterByPlayer={filterByPlayer}
            selectedPlayerId={selectedPlayerId}
            selectedPlayerLive={selectedPlayerLive}
            highlightedEvent={highlightedEvent}
            currentTime={displayTime}
            onFilterTypeChange={setFilterType}
            onFilterByPlayerChange={setFilterByPlayer}
            onClearSelectedPlayer={() => handleSelectPlayer(null)}
            onEventClick={handleEventClick}
          />
        </main>
      )}

      {/* Drag-and-Drop Overlay */}
      {isDraggingFile && (
        <div className="drag-overlay">
          <div className="drag-overlay-box">
            <div className="drag-overlay-icon">⬇</div>
            <p>Drop <strong>export_match.json</strong> to load replay</p>
          </div>
        </div>
      )}
    </div>
  );
}

export default App;

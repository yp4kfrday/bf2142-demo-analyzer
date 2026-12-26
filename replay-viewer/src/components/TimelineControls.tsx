import React, { useCallback, useRef, useState } from 'react';
import type { MatchEvent } from '../types/replay';
import { formatTime } from '../utils/replayEngine';

const SPEED_OPTIONS = [0.25, 0.5, 1, 2, 4] as const;

interface TimelineControlsProps {
  currentTime: number;
  durationSec: number;
  isPlaying: boolean;
  speed: number;
  events: MatchEvent[];
  tickRateHz: number;
  onTogglePlay: () => void;
  onSeek: (timeSec: number) => void;
  onSpeedChange: (speed: number) => void;
  onEventMarkerClick: (event: MatchEvent, index: number) => void;
}

export const TimelineControls: React.FC<TimelineControlsProps> = ({
  currentTime,
  durationSec,
  isPlaying,
  speed,
  events,
  tickRateHz,
  onTogglePlay,
  onSeek,
  onSpeedChange,
  onEventMarkerClick,
}) => {
  const trackRef = useRef<HTMLDivElement | null>(null);
  const scrubbingRef = useRef(false);
  const [hoverInfo, setHoverInfo] = useState<{ pct: number; timeSec: number; nearby?: MatchEvent } | null>(null);

  const safeDuration = Math.max(0.1, durationSec);
  const progressPct = Math.max(0, Math.min(100, (currentTime / safeDuration) * 100));

  const timeFromClientX = useCallback((clientX: number): number => {
    const track = trackRef.current;
    if (!track) return 0;
    const rect = track.getBoundingClientRect();
    const frac = Math.max(0, Math.min(1, (clientX - rect.left) / Math.max(1, rect.width)));
    return frac * safeDuration;
  }, [safeDuration]);

  const handlePointerDown = useCallback((e: React.PointerEvent<HTMLDivElement>) => {
    e.currentTarget.setPointerCapture(e.pointerId);
    scrubbingRef.current = true;
    onSeek(timeFromClientX(e.clientX));
  }, [onSeek, timeFromClientX]);

  const handlePointerMove = useCallback((e: React.PointerEvent<HTMLDivElement>) => {
    const track = trackRef.current;
    if (!track) return;
    const rect = track.getBoundingClientRect();
    const frac = Math.max(0, Math.min(1, (e.clientX - rect.left) / Math.max(1, rect.width)));
    const t = frac * safeDuration;

    if (scrubbingRef.current) {
      onSeek(t);
    }

    // Find closest event within 1.2% of timeline width
    const thresholdSec = safeDuration * 0.014;
    let nearest: MatchEvent | undefined;
    let bestDiff = thresholdSec;
    for (const ev of events) {
      const diff = Math.abs(ev.t - t);
      if (diff <= bestDiff) {
        bestDiff = diff;
        nearest = ev;
      }
    }
    setHoverInfo({ pct: frac * 100, timeSec: t, nearby: nearest });
  }, [events, onSeek, safeDuration]);

  const handlePointerUp = useCallback(() => {
    scrubbingRef.current = false;
  }, []);

  const handlePointerLeave = useCallback(() => {
    if (!scrubbingRef.current) {
      setHoverInfo(null);
    }
  }, []);

  return (
    <div className="timeline-bar">
      {/* Interactive Scrubber with Event Markers */}
      <div className="scrubber-wrapper">
        {hoverInfo && (
          <div
            className="scrubber-tooltip"
            style={{ left: `${Math.max(4, Math.min(96, hoverInfo.pct))}%` }}
          >
            <span className="mono">{formatTime(hoverInfo.timeSec)}</span>
            {hoverInfo.nearby && (
              <span className={`scrubber-ev-tag ev-${hoverInfo.nearby.type.toLowerCase()}`}>
                {hoverInfo.nearby.type}
                {hoverInfo.nearby.label ? ` · ${hoverInfo.nearby.label.slice(0, 32)}` : ''}
              </span>
            )}
          </div>
        )}

        <div
          ref={trackRef}
          className="scrubber-track"
          onPointerDown={handlePointerDown}
          onPointerMove={handlePointerMove}
          onPointerUp={handlePointerUp}
          onPointerLeave={handlePointerLeave}
          role="slider"
          aria-label="Replay Timeline"
          aria-valuemin={0}
          aria-valuemax={Number(safeDuration.toFixed(1))}
          aria-valuenow={Number(currentTime.toFixed(1))}
          tabIndex={0}
        >
          <div className="scrubber-rail" />
          <div className="scrubber-fill" style={{ width: `${progressPct}%` }} />

          {/* Colored Event Marker Ticks */}
          <div className="scrubber-markers" aria-hidden="true">
            {events.map((ev, idx) => {
              const pct = Math.max(0, Math.min(100, (ev.t / safeDuration) * 100));
              return (
                <button
                  key={`${ev.type}-${ev.t}-${idx}`}
                  type="button"
                  className={`timeline-marker marker-${ev.type.toLowerCase()}`}
                  style={{ left: `${pct}%` }}
                  title={`${formatTime(ev.t)} [${ev.type}] ${ev.label ?? ''}`}
                  onPointerDown={(e) => e.stopPropagation()}
                  onClick={(e) => {
                    e.stopPropagation();
                    onEventMarkerClick(ev, idx);
                  }}
                />
              );
            })}
          </div>

          <div className="scrubber-thumb" style={{ left: `${progressPct}%` }} />
        </div>
      </div>

      {/* Transport Controls Row */}
      <div className="transport-row">
        <div className="transport-left">
          <button
            type="button"
            className={`play-btn ${isPlaying ? 'playing' : ''}`}
            onClick={onTogglePlay}
            title="Play / Pause (Space)"
          >
            {isPlaying ? '❚❚ Pause' : '▶ Play'}
          </button>

          <button
            type="button"
            className="step-btn"
            onClick={() => onSeek(Math.max(0, currentTime - 5))}
            title="Rewind 5 seconds"
          >
            −5s
          </button>
          <button
            type="button"
            className="step-btn"
            onClick={() => onSeek(Math.min(safeDuration, currentTime + 5))}
            title="Forward 5 seconds"
          >
            +5s
          </button>

          <div className="time-readout mono">
            <span className="time-cur">{formatTime(currentTime)}</span>
            <span className="time-sep">/</span>
            <span className="time-tot">{formatTime(durationSec)}</span>
          </div>
        </div>

        <div className="transport-center">
          <div className="marker-legend">
            <span className="legend-item">
              <i className="legend-swatch swatch-kill" /> KILL
            </span>
            <span className="legend-item">
              <i className="legend-swatch swatch-snap" /> SNAP
            </span>
            <span className="legend-item">
              <i className="legend-swatch swatch-lock" /> LOCK
            </span>
          </div>
        </div>

        <div className="transport-right">
          <span className="speed-label">{tickRateHz} Hz · Speed</span>
          <div className="speed-group">
            {SPEED_OPTIONS.map((opt) => (
              <button
                key={opt}
                type="button"
                className={`speed-btn ${speed === opt ? 'active' : ''}`}
                onClick={() => onSpeedChange(opt)}
              >
                {opt}x
              </button>
            ))}
          </div>
        </div>
      </div>
    </div>
  );
};

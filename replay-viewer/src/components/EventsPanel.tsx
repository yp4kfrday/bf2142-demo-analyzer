import React, { useMemo } from 'react';
import type {
  EventFilterType,
  HighlightedEvent,
  InterpolatedPlayer,
  MatchEvent,
  PlayerMeta,
} from '../types/replay';
import { formatTime } from '../utils/replayEngine';

interface EventsPanelProps {
  events: MatchEvent[];
  playerMap: Map<number, PlayerMeta>;
  filterType: EventFilterType;
  filterByPlayer: boolean;
  selectedPlayerId: number | null;
  selectedPlayerLive: InterpolatedPlayer | null;
  highlightedEvent: HighlightedEvent | null;
  currentTime: number;
  onFilterTypeChange: (type: EventFilterType) => void;
  onFilterByPlayerChange: (enabled: boolean) => void;
  onClearSelectedPlayer: () => void;
  onEventClick: (event: MatchEvent, index: number) => void;
}

const FILTER_TYPES: EventFilterType[] = ['ALL', 'KILL', 'SNAP', 'LOCK'];

export const EventsPanel: React.FC<EventsPanelProps> = ({
  events,
  playerMap,
  filterType,
  filterByPlayer,
  selectedPlayerId,
  selectedPlayerLive,
  highlightedEvent,
  currentTime,
  onFilterTypeChange,
  onFilterByPlayerChange,
  onClearSelectedPlayer,
  onEventClick,
}) => {
  const counts = useMemo(() => {
    const c = { ALL: 0, KILL: 0, SNAP: 0, LOCK: 0 };
    for (const ev of events) {
      if (filterByPlayer && selectedPlayerId !== null) {
        if (ev.actorId !== selectedPlayerId && ev.targetId !== selectedPlayerId) continue;
      }
      c.ALL++;
      c[ev.type]++;
    }
    return c;
  }, [events, filterByPlayer, selectedPlayerId]);

  const filtered = useMemo(() => {
    const list: Array<{ event: MatchEvent; originalIndex: number }> = [];
    for (let i = 0; i < events.length; i++) {
      const ev = events[i];
      if (filterType !== 'ALL' && ev.type !== filterType) continue;
      if (filterByPlayer && selectedPlayerId !== null) {
        if (ev.actorId !== selectedPlayerId && ev.targetId !== selectedPlayerId) continue;
      }
      list.push({ event: ev, originalIndex: i });
    }
    return list;
  }, [events, filterType, filterByPlayer, selectedPlayerId]);

  const selectedMeta = selectedPlayerId !== null ? playerMap.get(selectedPlayerId) : undefined;

  const formatActors = (ev: MatchEvent): string => {
    if (ev.label) return ev.label;
    const actor = playerMap.get(ev.actorId)?.name ?? (ev.actorId >= 0 ? `ID ${ev.actorId}` : 'Unknown');
    const target = playerMap.get(ev.targetId)?.name ?? (ev.targetId >= 0 ? `ID ${ev.targetId}` : 'Unknown');
    return `${actor} → ${target}`;
  };

  return (
    <aside className="events-sidebar">
      <div className="sidebar-header">
        <div className="sidebar-title-row">
          <h2>Events</h2>
          <span className="events-count-pill mono">{filtered.length}</span>
        </div>

        {/* Type Filter Pills */}
        <div className="filter-pills">
          {FILTER_TYPES.map((type) => (
            <button
              key={type}
              type="button"
              className={`filter-pill pill-${type.toLowerCase()} ${filterType === type ? 'active' : ''}`}
              onClick={() => onFilterTypeChange(type)}
            >
              <span>{type}</span>
              <span className="pill-count mono">{counts[type]}</span>
            </button>
          ))}
        </div>

        {/* Selected Player Inspector & Filter Toggle */}
        {selectedPlayerId !== null && (
          <div className="selected-player-card">
            <div className="selected-player-top">
              <div className="selected-player-id">
                <span
                  className={`team-dot ${
                    (selectedPlayerLive?.team ?? selectedMeta?.team) === 1
                      ? 'team-1'
                      : (selectedPlayerLive?.team ?? selectedMeta?.team) === 2
                        ? 'team-2'
                        : 'team-0'
                  }`}
                />
                <span className="selected-player-name">
                  {selectedPlayerLive?.name ?? selectedMeta?.name ?? `Player #${selectedPlayerId}`}
                </span>
                <span className="selected-player-num mono">#{selectedPlayerId}</span>
              </div>
              <button
                type="button"
                className="clear-player-btn"
                onClick={onClearSelectedPlayer}
                title="Clear player selection"
              >
                ✕
              </button>
            </div>

            {selectedPlayerLive ? (
              <div className="selected-player-coords mono">
                X {selectedPlayerLive.x.toFixed(1)} · Y {selectedPlayerLive.y.toFixed(1)} · Z {selectedPlayerLive.z.toFixed(1)}
                {selectedPlayerLive.zoom > 0.04 && selectedPlayerLive.zoom < 0.8 && (
                  <span className="badge-zoom"> {(1 / selectedPlayerLive.zoom).toFixed(1)}x</span>
                )}
              </div>
            ) : (
              <div className="selected-player-coords muted">Not spawned at current tick</div>
            )}

            <label className="player-filter-toggle">
              <input
                type="checkbox"
                checked={filterByPlayer}
                onChange={(e) => onFilterByPlayerChange(e.target.checked)}
              />
              <span>Filter events by this player</span>
            </label>
          </div>
        )}
      </div>

      {/* Scrollable Events List */}
      <div className="events-list">
        {filtered.length === 0 ? (
          <div className="events-empty">
            No matching events
            {filterByPlayer && selectedPlayerId !== null ? ' for this player.' : '.'}
          </div>
        ) : (
          filtered.map(({ event: ev, originalIndex }) => {
            const isHighlighted = highlightedEvent?.eventIndex === originalIndex;
            const isActiveNow = Math.abs(currentTime - ev.t) <= 0.65;

            return (
              <button
                key={`${ev.type}-${ev.t}-${originalIndex}`}
                type="button"
                className={`event-item ${isHighlighted ? 'highlighted' : ''} ${isActiveNow ? 'active-now' : ''}`}
                onClick={() => onEventClick(ev, originalIndex)}
              >
                <div className="event-item-top">
                  <span className={`event-badge badge-${ev.type.toLowerCase()}`}>{ev.type}</span>
                  <span className="event-time mono">{formatTime(ev.t)}</span>
                  <div className="event-meta-badges">
                    {typeof ev.angleDeg === 'number' && (
                      <span className="meta-chip chip-angle mono">{ev.angleDeg.toFixed(1)}°</span>
                    )}
                    {typeof ev.visible === 'boolean' && (
                      <span className={`meta-chip ${ev.visible ? 'chip-vis' : 'chip-occ'}`}>
                        {ev.visible ? 'VIS' : 'OCC'}
                      </span>
                    )}
                  </div>
                </div>
                <div className="event-label" title={formatActors(ev)}>
                  {formatActors(ev)}
                </div>
              </button>
            );
          })
        )}
      </div>
    </aside>
  );
};

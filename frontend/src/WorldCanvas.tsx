import { useEffect, useRef } from "react";
import type { Organism, SimState } from "./api";

interface Props {
  state: SimState;
  selectedId: number | null;
  onSelect: (id: number | null) => void;
}

const CELL = 28;
// Bounds on how long one interpolation segment is allowed to last, regardless of how many ticks
// it represents: too short (a burst of updates) would still look like snapping, too long (a
// stall, a reconnect after a dropped WebSocket) would make organisms visibly lag behind their
// real position for seconds.
const MIN_SEGMENT_MS = 50;
const MAX_SEGMENT_MS = 2000;
// How long a newly born organism takes to grow in, and a dead one to fade out, so population
// changes read as events instead of organisms silently popping into or out of existence between
// two frames.
const BIRTH_FADE_MS = 220;
const DEATH_FADE_MS = 220;

interface Pose {
  x: number;
  y: number;
  color: string;
}

// An organism that died since the previous state: its last known (interpolated) position, frozen
// there while it fades out, plus when that happened so the draw loop knows how far through the
// fade it is.
interface Fading {
  pose: Pose;
  since: number;
}

function toPoseMap(organisms: Organism[]): Map<number, Pose> {
  const map = new Map<number, Pose>();
  for (const o of organisms) map.set(o.id, { x: o.x, y: o.y, color: o.color });
  return map;
}

// Real movement is always exactly one cardinal step per tick -- North/East/South/West, never
// diagonal (see src/core/world.cpp's World::neighbor()). Several ticks can happen between two
// broadcasts, so a straight diagonal blend from `from` to `to` would glide through cells the
// organism could never actually have occupied. Moving fully along one axis before the other is
// still only an approximation of the real path (the exact tick-by-tick route isn't sent over the
// wire), but unlike a diagonal it is at least a path the organism *could* have taken.
function interpolatePosition(from: Pose, to: Pose, t: number): { x: number; y: number } {
  const dx = to.x - from.x;
  const dy = to.y - from.y;
  const steps = Math.abs(dx) + Math.abs(dy);
  if (steps === 0) return { x: to.x, y: to.y };

  const xShare = Math.abs(dx) / steps;
  if (t < xShare) {
    return { x: from.x + dx * (xShare > 0 ? t / xShare : 1), y: from.y };
  }
  const yShare = 1 - xShare;
  return { x: to.x, y: from.y + dy * (yShare > 0 ? (t - xShare) / yShare : 1) };
}

// How long (in wall-clock ms) animating `tickDelta` real simulation ticks should take, so an
// organism never visibly moves faster than the simulation itself actually ran. This matters most
// when ticks arrive in uneven bursts -- e.g. the device catching up after a stall, or a client
// reconnecting after a dropped WebSocket -- where the *wall-clock* gap between two updates no
// longer reflects how much the world actually changed. `isReset` (a reseed, or the very first
// state) forces the shortest duration, since any carried-over position would be meaningless then
// anyway (see the epoch check in the effect below).
export function computeSegmentDurationMs(tickDelta: number, ticksPerSecond: number, isReset: boolean): number {
  if (isReset || tickDelta <= 0 || !Number.isFinite(ticksPerSecond) || ticksPerSecond <= 0) {
    return MIN_SEGMENT_MS;
  }
  const idealMs = (tickDelta / ticksPerSecond) * 1000;
  return Math.min(MAX_SEGMENT_MS, Math.max(MIN_SEGMENT_MS, idealMs));
}

// Progress (0 at the moment it started, 1 once fully played) through a `durationMs` fade.
export function fadeProgress(elapsedMs: number, durationMs: number): number {
  if (durationMs <= 0) return 1;
  return Math.min(1, Math.max(0, elapsedMs / durationMs));
}

// Draws one organism as a circle whose size/opacity is scaled by `strength` (1 = fully grown/
// opaque; used for both the birth grow-in and the death fade-out).
function drawOrganism(ctx: CanvasRenderingContext2D, pose: Pose, strength: number, isSelected: boolean): void {
  const cx = pose.x * CELL + CELL / 2;
  const cy = pose.y * CELL + CELL / 2;
  const radius = CELL * 0.38 * (0.4 + 0.6 * strength);

  ctx.globalAlpha = strength;
  ctx.fillStyle = pose.color;
  ctx.beginPath();
  ctx.arc(cx, cy, radius, 0, Math.PI * 2);
  ctx.fill();
  if (isSelected) {
    ctx.strokeStyle = "#ffffff";
    ctx.lineWidth = 2;
    ctx.beginPath();
    ctx.arc(cx, cy, radius + CELL * 0.08, 0, Math.PI * 2);
    ctx.stroke();
  }
  ctx.globalAlpha = 1;
}

// Colors light energy warm (yellow) and chemical energy cool (blue); a cell with plenty of both
// blends toward white. Drawn once per incoming state onto an off-screen canvas sized to the
// world in pixels, then blitted as a whole in the draw loop below -- see heatmapRef for why.
// Cells stay visibly empty (fully transparent) when they hold no energy of either kind, so
// springs -- which regenerate back up between harvests, unlike plain cells -- stand out simply by
// staying bright more of the time, with no separate "this is a spring" flag needed.
function drawHeatmap(
  heatmapRef: React.MutableRefObject<HTMLCanvasElement | null>,
  state: SimState,
  width: number,
  height: number
) {
  let heatmap = heatmapRef.current;
  if (!heatmap) {
    heatmap = document.createElement("canvas");
    heatmapRef.current = heatmap;
  }
  if (heatmap.width !== width || heatmap.height !== height) {
    heatmap.width = width;
    heatmap.height = height;
  }
  const ctx = heatmap.getContext("2d");
  if (!ctx) return;
  ctx.clearRect(0, 0, width, height);

  const { world_width, world_height, light_energy, chemical_energy } = state;
  for (let y = 0; y < world_height; y++) {
    for (let x = 0; x < world_width; x++) {
      const i = y * world_width + x;
      const light = light_energy[i] ?? 0;
      const chemical = chemical_energy[i] ?? 0;
      if (light === 0 && chemical === 0) continue;

      const r = light;
      const g = Math.min(255, light * 0.75 + chemical * 0.35);
      const b = chemical;
      const alpha = (Math.max(light, chemical) / 255) * 0.55;
      ctx.fillStyle = `rgba(${r},${g},${b},${alpha.toFixed(2)})`;
      ctx.fillRect(x * CELL, y * CELL, CELL, CELL);
    }
  }
}

/**
 * Renders the world on a canvas, animating organisms smoothly between the last two received
 * states instead of snapping to each new one.
 *
 * Why: the backend only *sends* a new state a few times a second (WebSocket broadcast interval),
 * but the simulation itself can run much faster (tens of ticks per second). Drawing organisms
 * straight at their latest reported cell made fast runs look like a slideshow -- every redraw was
 * a multi-cell jump instead of a step. Interpolating position over the time between updates, on a
 * requestAnimationFrame loop decoupled from when updates actually arrive, fixes that regardless
 * of how fast the simulation or the network is.
 *
 * Three cases beyond plain movement need their own handling, all driven by comparing consecutive
 * `state`s rather than just the latest one:
 *  - Births (a new organism id): grown in over BIRTH_FADE_MS instead of popping in at full size.
 *  - Deaths (an id that disappeared): kept on screen, fading out over DEATH_FADE_MS at its last
 *    known position, instead of vanishing on the very next redraw.
 *  - A reseed (state.epoch changed) or the simulation clock moving backwards: organism ids are
 *    reused from 1 in a fresh world (see Simulation::add_organism), so carrying over a position
 *    from the previous epoch for "the same" id would draw a bogus slide across the whole map.
 *    All interpolation/fade state is dropped and the new population snaps in instead.
 */
export function WorldCanvas({ state, selectedId, onSelect }: Props) {
  const ref = useRef<HTMLCanvasElement>(null);
  const width = Math.max(1, state.world_width) * CELL;
  const height = Math.max(1, state.world_height) * CELL;

  // "from" / "to" bracket the current interpolation segment; segmentStart/segmentDuration say how
  // far through it we are. All refs (not state) so a new animation frame never triggers a React
  // re-render -- only the draw loop below reads them, every frame.
  const fromRef = useRef<Map<number, Pose>>(new Map());
  const toRef = useRef<Map<number, Pose>>(new Map());
  const segmentStartRef = useRef(performance.now());
  const segmentDurationRef = useRef(MIN_SEGMENT_MS);

  // Last seen tick/epoch, to tell ordinary movement apart from a reseed (see doc comment above).
  // null until the first state arrives.
  const lastTickRef = useRef<number | null>(null);
  const lastEpochRef = useRef<number | null>(null);

  // ids currently fading in (birth) or out (death); see drawOrganism/the draw loop below. Both
  // stay bounded by the population cap: births are dropped the moment that id dies, deaths are
  // dropped once their fade has fully played.
  const birthStartRef = useRef<Map<number, number>>(new Map());
  const deathsRef = useRef<Map<number, Fading>>(new Map());

  // Off-screen buffer for the light/chemical energy heatmap, redrawn only when a new state
  // arrives (a few times a second) rather than on every animation frame (60 times a second): the
  // per-cell energy data backing it doesn't change nearly that often, so recomputing it in the
  // hot draw loop below would be wasted work for no visible benefit.
  const heatmapRef = useRef<HTMLCanvasElement | null>(null);

  // A new state arrived: start a new segment. Its start position is where organisms visually are
  // *right now* (the previous segment, evaluated at this instant), not the previous update's raw
  // position -- otherwise an update arriving mid-animation would cause a visible jump.
  useEffect(() => {
    const now = performance.now();
    const isReset =
      lastEpochRef.current === null ||
      state.epoch !== lastEpochRef.current ||
      state.tick < (lastTickRef.current ?? 0);
    const tickDelta = lastTickRef.current === null ? 0 : state.tick - lastTickRef.current;
    const ticksPerSecond =
      state.achieved_ticks_per_second > 0 ? state.achieved_ticks_per_second : state.ticks_per_second;

    const t = Math.min(1, (now - segmentStartRef.current) / segmentDurationRef.current);
    const previousTo = toRef.current;    // the state this update is replacing, for birth/death diffing
    const current = new Map<number, Pose>();
    for (const [id, to] of previousTo) {
      const from = fromRef.current.get(id) ?? to;
      const pos = isReset ? to : interpolatePosition(from, to, t);
      current.set(id, { x: pos.x, y: pos.y, color: to.color });
    }

    const nextTo = toPoseMap(state.organisms);

    if (isReset) {
      fromRef.current = nextTo;
      birthStartRef.current = new Map();
      deathsRef.current = new Map();
    } else {
      fromRef.current = current;
      for (const id of nextTo.keys()) {
        if (!previousTo.has(id)) birthStartRef.current.set(id, now);
      }
      for (const [id, pose] of previousTo) {
        if (!nextTo.has(id)) deathsRef.current.set(id, { pose, since: now });
      }
      for (const id of birthStartRef.current.keys()) {
        if (!nextTo.has(id)) birthStartRef.current.delete(id);    // died before its grow-in finished
      }
      for (const [id, death] of deathsRef.current) {
        if (now - death.since > DEATH_FADE_MS) deathsRef.current.delete(id);
      }
    }

    toRef.current = nextTo;
    segmentDurationRef.current = computeSegmentDurationMs(tickDelta, ticksPerSecond, isReset);
    segmentStartRef.current = now;
    lastTickRef.current = state.tick;
    lastEpochRef.current = state.epoch;

    drawHeatmap(heatmapRef, state, width, height);
  }, [state, width, height]);

  // The actual draw loop: runs continuously at display refresh rate, independent of how often
  // `state` changes, so motion stays smooth even when updates are slow or irregular.
  useEffect(() => {
    const canvas = ref.current;
    const ctx = canvas?.getContext("2d");
    if (!canvas || !ctx) return;
    let frame: number;

    const draw = () => {
      const t = Math.min(1, (performance.now() - segmentStartRef.current) / segmentDurationRef.current);

      ctx.fillStyle = "#10141c";
      ctx.fillRect(0, 0, width, height);
      if (heatmapRef.current) {
        ctx.drawImage(heatmapRef.current, 0, 0);
      }
      ctx.strokeStyle = "#1c2330";
      ctx.lineWidth = 1;
      ctx.beginPath();
      for (let x = 0; x <= state.world_width; x++) {
        ctx.moveTo(x * CELL + 0.5, 0);
        ctx.lineTo(x * CELL + 0.5, height);
      }
      for (let y = 0; y <= state.world_height; y++) {
        ctx.moveTo(0, y * CELL + 0.5);
        ctx.lineTo(width, y * CELL + 0.5);
      }
      ctx.stroke();

      // Dying organisms first, so a living one that happens to share the same cell draws on top.
      for (const [, death] of deathsRef.current) {
        const progress = fadeProgress(performance.now() - death.since, DEATH_FADE_MS);
        if (progress < 1) drawOrganism(ctx, death.pose, 1 - progress, false);
      }

      for (const [id, to] of toRef.current) {
        const from = fromRef.current.get(id) ?? to;
        const pos = interpolatePosition(from, to, t);
        const birthStart = birthStartRef.current.get(id);
        const strength = birthStart === undefined ? 1 : fadeProgress(performance.now() - birthStart, BIRTH_FADE_MS);
        drawOrganism(ctx, { x: pos.x, y: pos.y, color: to.color }, strength, id === selectedId);
      }

      frame = requestAnimationFrame(draw);
    };

    frame = requestAnimationFrame(draw);
    return () => cancelAnimationFrame(frame);
  }, [selectedId, width, height, state.world_width, state.world_height]);

  const handleClick = (event: React.MouseEvent<HTMLCanvasElement>) => {
    const rect = event.currentTarget.getBoundingClientRect();
    const cx = Math.floor(((event.clientX - rect.left) / rect.width) * state.world_width);
    const cy = Math.floor(((event.clientY - rect.top) / rect.height) * state.world_height);
    const hit: Organism | undefined = state.organisms.find((o) => o.x === cx && o.y === cy);
    onSelect(hit ? hit.id : null);
  };

  return <canvas ref={ref} className="world" width={width} height={height} onClick={handleClick} />;
}


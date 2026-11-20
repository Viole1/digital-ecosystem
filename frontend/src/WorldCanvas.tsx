import { useEffect, useRef } from "react";
import type { Organism, SimState } from "./api";

interface Props {
  state: SimState;
  selectedId: number | null;
  onSelect: (id: number | null) => void;
}

const CELL = 28;
// Bounds on how long one interpolation segment is allowed to last, regardless of the measured
// gap between updates: too short (a burst of updates) would still look like snapping, too long
// (a pause, a dropped frame) would make organisms visibly lag behind their real position.
const MIN_SEGMENT_MS = 50;
const MAX_SEGMENT_MS = 2000;

interface Pose {
  x: number;
  y: number;
  color: string;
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
 */
export function WorldCanvas({ state, selectedId, onSelect }: Props) {
  const ref = useRef<HTMLCanvasElement>(null);
  const width = Math.max(1, state.world_width) * CELL;
  const height = Math.max(1, state.world_height) * CELL;

  // "from" / "to" bracket the current interpolation segment; segmentStart/segmentDuration say how
  // far through it we are. All four are refs (not state) so a new animation frame never triggers
  // a React re-render -- only the draw loop below reads them, every frame.
  const fromRef = useRef<Map<number, Pose>>(new Map());
  const toRef = useRef<Map<number, Pose>>(new Map());
  const segmentStartRef = useRef(performance.now());
  const segmentDurationRef = useRef(MIN_SEGMENT_MS);

  // A new state arrived: start a new segment. Its start position is where organisms visually are
  // *right now* (the previous segment, evaluated at this instant), not the previous update's raw
  // position -- otherwise an update arriving mid-animation would cause a visible jump.
  useEffect(() => {
    const now = performance.now();
    const t = Math.min(1, (now - segmentStartRef.current) / segmentDurationRef.current);
    const current = new Map<number, Pose>();
    for (const [id, to] of toRef.current) {
      const from = fromRef.current.get(id) ?? to;
      const pos = interpolatePosition(from, to, t);
      current.set(id, { x: pos.x, y: pos.y, color: to.color });
    }

    fromRef.current = current;
    toRef.current = toPoseMap(state.organisms);
    segmentDurationRef.current = Math.min(MAX_SEGMENT_MS, Math.max(MIN_SEGMENT_MS, now - segmentStartRef.current));
    segmentStartRef.current = now;
  }, [state]);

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

      for (const [id, to] of toRef.current) {
        const from = fromRef.current.get(id) ?? to;
        const pos = interpolatePosition(from, to, t);
        const cx = pos.x * CELL + CELL / 2;
        const cy = pos.y * CELL + CELL / 2;
        ctx.fillStyle = to.color;
        ctx.beginPath();
        ctx.arc(cx, cy, CELL * 0.38, 0, Math.PI * 2);
        ctx.fill();
        if (id === selectedId) {
          ctx.strokeStyle = "#ffffff";
          ctx.lineWidth = 2;
          ctx.beginPath();
          ctx.arc(cx, cy, CELL * 0.46, 0, Math.PI * 2);
          ctx.stroke();
        }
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


import { useEffect, useRef } from "react";
import type { Organism, SimState } from "./api";
import { BIOMES, WASTELAND } from "./format";

export interface WorldLayers {
  water: boolean;
  organic: boolean;
}

interface Props {
  layers: WorldLayers;
  state: SimState;
  selectedId: number | null;
  onSelect: (id: number | null) => void;
}

const CELL = 28;
// Energy below this (on the 0..255 per-cell scale, see PublicState::light_energy) is not drawn at
// all: a few leftover points in a cell are not worth a glow, and drawing every one of them made
// the whole map look uniformly covered in blobs.
const MIN_VISIBLE_ENERGY = 40;
// Organic matter is sparse (a corpse leaves tens of points, not hundreds), so its threshold is lower.
const MIN_VISIBLE_ORGANIC = 5;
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
// Mirrors EnergyCosts::MaximumEnergy (include/core/energy_costs.hpp). Organism energy never goes
// above this; used only to scale how bright a nucleus looks, not a gameplay rule.
const MAX_ORGANISM_ENERGY = 200;
// Squash-and-stretch: how strongly an organism elongates along its direction of travel, as a
// function of speed (world cells per millisecond). Capped so even a multi-tick catch-up burst
// still reads as "moving fast", not as an endless rubber band. Kept deliberately modest -- a
// stronger earlier setting made fast organisms look like stretched rubber capsules rather than
// cells.
const STRETCH_GAIN = 140;
const MAX_STRETCH = 0.18;
// How far the drawn stretch magnitude moves toward its target each frame (0 = never catches up,
// 1 = snaps instantly). Smooths over a single stuttering animation frame -- e.g. a tab briefly
// losing focus -- so the shape doesn't visibly jump. Only the magnitude is smoothed this way: the
// stretch *angle* is kept exact whenever there's real movement, since movement is strictly
// axis-aligned (see interpolatePosition) and blending between two perpendicular angles would read
// as a diagonal squash that never actually happened.
const STRETCH_SMOOTHING = 0.3;
// A short fading wake drawn behind a moving organism. Purely decorative -- flip to false if it
// ever reads as too busy on a crowded map.
const SHOW_TRAILS = true;
// Idle "breathing" so a stationary organism still reads as alive rather than a static sticker.
// Every organism pulses at the same speed but its own phase (see organismShape), so a crowded map
// doesn't pulse in lockstep. Kept subtle (a couple of percent) and independent of any simulation
// event, since the API doesn't expose anything like a heartbeat to tie it to.
const IDLE_PULSE_SPEED = 0.003;
const IDLE_PULSE_AMPLITUDE = 0.025;

interface Pose {
  x: number;
  y: number;
  color: string;
  energy: number;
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
  for (const o of organisms) map.set(o.id, { x: o.x, y: o.y, color: o.color, energy: o.energy });
  return map;
}

function lerp(from: number, to: number, t: number): number {
  return from + (to - from) * t;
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

// Energy (unlike position) has no "real path" constraint -- it rises/falls roughly continuously
// tick by tick, so a plain linear blend between the two known values is a fine approximation and
// keeps the nucleus brightness (see drawOrganism) from visibly stepping between updates.
function interpolatePose(from: Pose, to: Pose, t: number): { x: number; y: number; energy: number } {
  const { x, y } = interpolatePosition(from, to, t);
  return { x, y, energy: lerp(from.energy, to.energy, t) };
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

// Lightens a "#rrggbb" organism color toward white by `amount` (0 = unchanged, 1 = white); used
// for the brighter nucleus core at the center of each cell. Falls back to the original string for
// anything that isn't a plain 6-digit hex color.
export function lightenColor(hex: string, amount: number): string {
  const match = /^#?([0-9a-fA-F]{6})$/.exec(hex);
  if (!match) return hex;
  const value = parseInt(match[1], 16);
  const clamped = Math.min(1, Math.max(0, amount));
  const mix = (channel: number) => Math.round(channel + (255 - channel) * clamped);
  return `rgb(${mix((value >> 16) & 0xff)}, ${mix((value >> 8) & 0xff)}, ${mix(value & 0xff)})`;
}

// Same color, as "rgba(...)" at the given alpha; used for the movement trail. Falls back to the
// original string for anything that isn't a plain 6-digit hex color.
function withAlpha(hex: string, alpha: number): string {
  const match = /^#?([0-9a-fA-F]{6})$/.exec(hex);
  if (!match) return hex;
  const value = parseInt(match[1], 16);
  return `rgba(${(value >> 16) & 0xff}, ${(value >> 8) & 0xff}, ${value & 0xff}, ${alpha.toFixed(3)})`;
}

// How much an organism should visually elongate along its direction of travel this frame, given
// how far it moved (in world cells) over how much wall-clock time. Zero when not moving (the
// common case between ticks), growing with speed up to MAX_STRETCH so even a multi-tick catch-up
// burst reads as "fast", not as an ever-longer rubber band.
export function computeStretch(dx: number, dy: number, elapsedMs: number): { angle: number; magnitude: number } {
  if (elapsedMs <= 0) return { angle: 0, magnitude: 0 };
  const distance = Math.hypot(dx, dy);
  if (distance < 0.002) return { angle: 0, magnitude: 0 };
  const cellsPerMs = distance / elapsedMs;
  return { angle: Math.atan2(dy, dx), magnitude: Math.min(MAX_STRETCH, cellsPerMs * STRETCH_GAIN) };
}

// Deterministic pseudo-random float in [0, 1), derived from an organism's id and a salt. The only
// source of per-organism decorative variety (see organismShape) -- deliberately NOT presented as a
// genetic or biological property, since the API exposes neither a genome nor a species id that
// would make that honest. The same id always yields the same value for a given salt; different
// ids almost always yield different values.
function hash01(id: number, salt: number): number {
  const x = Math.sin(id * 127.1 + salt * 311.7) * 43758.5453;
  return x - Math.floor(x);
}

// A handful of small, purely decorative differences between organisms, so a crowded map doesn't
// read as one cell copy-pasted a hundred times. Recomputed from `id` whenever needed rather than
// cached -- cheap enough not to bother, and it means there's no extra per-organism state to keep
// in sync with births/deaths.
export interface Shape {
  sizeFactor: number; // overall scale, slightly above/below the baseline radius
  aspect: number; // nucleus roundness: 1 = circular, higher = slightly oval
  tilt: number; // fixed orientation of that oval, in radians
  membraneWeight: number; // membrane line thickness, relative to the baseline
  pulsePhase: number; // offset into the idle "breathing" cycle, so pulses don't sync up
  organelleCount: number; // small bright flecks drifting inside the nucleus: 1-3
}

export function organismShape(id: number): Shape {
  return {
    sizeFactor: 0.9 + hash01(id, 1) * 0.2,
    aspect: 1 + hash01(id, 2) * 0.3,
    tilt: hash01(id, 3) * Math.PI,
    membraneWeight: 0.75 + hash01(id, 4) * 0.5,
    pulsePhase: hash01(id, 5) * Math.PI * 2,
    organelleCount: 1 + Math.floor(hash01(id, 6) * 3),
  };
}

// Draws one organism as a translucent membrane around a brighter nucleus (bioluminescent-
// microscopy style). `energyRatio` (pose.energy / MAX_ORGANISM_ENERGY) lightens and brightens the
// nucleus so a well-fed organism visibly glows more than a starving one. `strength` (1 = alive and
// settled, 0 = not yet/no longer present) drives both birth grow-in and death fade-out through the
// same code path; `bloom` (how far from "settled" it currently is, i.e. 1 - strength) puffs the
// membrane outward and brightens it right at birth and right before death. `isBirth` additionally
// draws a brief expanding flash ring while bloom is active, so a new organism reads as its own
// event rather than just the mirror image of a dying one. `stretch` (see computeStretch, already
// smoothed by the caller) elongates the organism along its direction of travel. `shape` (see
// organismShape) and `now` drive purely decorative, non-biological variety: a slight
// size/ovalness/membrane-thickness difference per organism, an idle "breathing" pulse on its own
// phase, and a couple of flecks drifting inside the nucleus -- together these keep a crowded map
// from reading as one cell copied a hundred times.
function drawOrganism(
  ctx: CanvasRenderingContext2D,
  pose: Pose,
  strength: number,
  isSelected: boolean,
  stretch: { angle: number; magnitude: number },
  shape: Shape,
  now: number,
  isBirth: boolean
): void {
  const cx = pose.x * CELL + CELL / 2;
  const cy = pose.y * CELL + CELL / 2;
  const energyRatio = Math.min(1, Math.max(0, pose.energy / MAX_ORGANISM_ENERGY));
  const bloom = 1 - strength;
  const pulse = 1 + Math.sin(now * IDLE_PULSE_SPEED + shape.pulsePhase) * IDLE_PULSE_AMPLITUDE;
  const baseRadius = CELL * 0.36 * shape.sizeFactor;
  const membraneRadius = baseRadius * (1 + bloom * 0.55) * pulse;
  const nucleusRadius = membraneRadius * (0.5 + 0.3 * energyRatio) * strength;

  ctx.save();
  ctx.translate(cx, cy);
  if (stretch.magnitude > 0) {
    ctx.rotate(stretch.angle);
    ctx.scale(1 + stretch.magnitude, 1 - stretch.magnitude * 0.45);
  }

  // Soft outer glow -- the "bioluminescent" part. Brighter when well-fed, and briefly stronger
  // during the birth/death bloom so those moments read as a little flare rather than a hard edge.
  ctx.globalAlpha = strength * (0.16 + 0.22 * energyRatio + 0.18 * bloom);
  ctx.fillStyle = pose.color;
  ctx.beginPath();
  ctx.arc(0, 0, membraneRadius * 1.7, 0, Math.PI * 2);
  ctx.fill();

  // Membrane: a translucent ring, not a filled disc, so overlapping organisms stay readable.
  // Thickness varies a little per organism (shape.membraneWeight), purely for visual variety.
  ctx.globalAlpha = strength * (0.5 + 0.3 * bloom);
  ctx.strokeStyle = pose.color;
  ctx.lineWidth = Math.max(1, CELL * 0.045 * shape.membraneWeight);
  ctx.beginPath();
  ctx.arc(0, 0, membraneRadius, 0, Math.PI * 2);
  ctx.stroke();

  // Nucleus: the brightest point, scaling with both energy and lifecycle strength. Drawn as a
  // slightly tilted ellipse (shape.aspect/shape.tilt) rather than a perfect circle -- again purely
  // for per-organism variety, not a reported trait.
  ctx.globalAlpha = strength;
  ctx.fillStyle = lightenColor(pose.color, 0.3 + 0.4 * energyRatio);
  ctx.beginPath();
  ctx.ellipse(0, 0, nucleusRadius * shape.aspect, nucleusRadius, shape.tilt, 0, Math.PI * 2);
  ctx.fill();

  // A few small flecks drifting slowly inside the nucleus -- not real organelles (the API has no
  // concept of internal structure), just enough internal motion that an organism looks organic
  // even while holding perfectly still.
  ctx.fillStyle = "#ffffff";
  for (let i = 0; i < shape.organelleCount; i++) {
    const drift = now * 0.0006 + shape.pulsePhase + i * ((Math.PI * 2) / 3);
    const orbitRadius = nucleusRadius * 0.45;
    ctx.globalAlpha = strength * 0.3;
    ctx.beginPath();
    ctx.arc(Math.cos(drift) * orbitRadius, Math.sin(drift) * orbitRadius, Math.max(0.6, nucleusRadius * 0.14), 0, Math.PI * 2);
    ctx.fill();
  }

  // A brief expanding, fading ring while a newly born organism is still growing in, so a birth
  // reads as a small event of its own rather than the exact reverse of a death.
  if (isBirth && bloom > 0) {
    ctx.globalAlpha = bloom * 0.6;
    ctx.strokeStyle = lightenColor(pose.color, 0.6);
    ctx.lineWidth = Math.max(1, CELL * 0.05);
    ctx.beginPath();
    ctx.arc(0, 0, membraneRadius * (1 + bloom * 0.8), 0, Math.PI * 2);
    ctx.stroke();
  }

  ctx.restore();

  if (isSelected) {
    ctx.globalAlpha = 1;
    ctx.strokeStyle = "#ffffff";
    ctx.lineWidth = 2;
    ctx.beginPath();
    ctx.arc(cx, cy, membraneRadius + CELL * 0.12, 0, Math.PI * 2);
    ctx.stroke();
  }
  ctx.globalAlpha = 1;
}

// A short, fading wake behind a moving organism, drawn before the organism itself so it reads as
// trailing rather than overlapping. Purely cosmetic -- see SHOW_TRAILS/the draw loop for when it's
// actually invoked.
function drawTrail(ctx: CanvasRenderingContext2D, from: { x: number; y: number }, to: Pose, strength: number): void {
  const x1 = from.x * CELL + CELL / 2;
  const y1 = from.y * CELL + CELL / 2;
  const x2 = to.x * CELL + CELL / 2;
  const y2 = to.y * CELL + CELL / 2;
  const gradient = ctx.createLinearGradient(x1, y1, x2, y2);
  gradient.addColorStop(0, "rgba(0,0,0,0)");
  gradient.addColorStop(1, withAlpha(to.color, strength * 0.35));
  ctx.strokeStyle = gradient;
  ctx.lineWidth = Math.max(1, CELL * 0.22);
  ctx.lineCap = "round";
  ctx.beginPath();
  ctx.moveTo(x1, y1);
  ctx.lineTo(x2, y2);
  ctx.stroke();
}

// Paints one cell's contribution to the energy field as a soft radial glow (not a hard-edged
// square), centered on the cell and fading to fully transparent at its edge. Called with the
// canvas already in "lighter" (additive) composite mode so neighboring cells' glows visibly merge
// into one continuous field instead of a grid of tiles -- closer to how energy actually diffuses.
function paintEnergyField(ctx: CanvasRenderingContext2D, cx: number, cy: number, value: number, rgb: string): void {
  if (value <= 0) return;
  // Soft outer field: smaller and less intense than an earlier version, so neighboring cells'
  // glow still blends (additive composite mode, see drawHeatmap) without turning a cluster of
  // high-energy cells into one undifferentiated haze.
  const radius = CELL * 0.6;
  const alpha = (value / 255) * 0.3;
  const gradient = ctx.createRadialGradient(cx, cy, 0, cx, cy, radius);
  gradient.addColorStop(0, `rgba(${rgb},${alpha.toFixed(3)})`);
  gradient.addColorStop(1, `rgba(${rgb},0)`);
  ctx.fillStyle = gradient;
  ctx.beginPath();
  ctx.arc(cx, cy, radius, 0, Math.PI * 2);
  ctx.fill();

  // A small, brighter core right at the cell center, so the exact point of highest concentration
  // -- a spring regenerating back up, for instance -- stays legible once several soft fields
  // overlap.
  const coreRadius = CELL * 0.22;
  const coreAlpha = (value / 255) * 0.55;
  const core = ctx.createRadialGradient(cx, cy, 0, cx, cy, coreRadius);
  core.addColorStop(0, `rgba(${rgb},${coreAlpha.toFixed(3)})`);
  core.addColorStop(1, `rgba(${rgb},0)`);
  ctx.fillStyle = core;
  ctx.beginPath();
  ctx.arc(cx, cy, coreRadius, 0, Math.PI * 2);
  ctx.fill();
}

// Painted once per incoming state, beneath the energy heatmap (see drawHeatmap below). Each biome
// is an opaque, clearly distinct terrain color (see BIOMES in format.ts, whose index order matches
// experiments/scenarios.hpp's Biome enum) with a light outline wherever two different biomes
// meet, so regions read at a glance instead of as a faint wash. Wasteland is nearly black with a
// diagonal hatch: it is barren (no energy can exist there), and that should look like "nothing".
// The biome layout never changes during a run (see PublicState::biome in shared_state.hpp,
// computed once at startup), but redrawing it is cheap (a flat fillRect per cell, plus one short
// line per border/wasteland cell), so it stays as simple as drawHeatmap instead of growing a
// separate caching path.
function drawBiomes(
  biomeRef: React.MutableRefObject<HTMLCanvasElement | null>,
  state: SimState,
  width: number,
  height: number
) {
  let biomeCanvas = biomeRef.current;
  if (!biomeCanvas) {
    biomeCanvas = document.createElement("canvas");
    biomeRef.current = biomeCanvas;
  }
  if (biomeCanvas.width !== width || biomeCanvas.height !== height) {
    biomeCanvas.width = width;
    biomeCanvas.height = height;
  }
  const ctx = biomeCanvas.getContext("2d");
  if (!ctx) return;
  ctx.clearRect(0, 0, width, height);

  const { world_width, world_height, biome } = state;
  const biomeAt = (x: number, y: number) => biome[y * world_width + x] ?? WASTELAND;

  for (let y = 0; y < world_height; y++) {
    for (let x = 0; x < world_width; x++) {
      const kind = biomeAt(x, y);
      ctx.fillStyle = (BIOMES[kind] ?? BIOMES[WASTELAND]).color;
      ctx.fillRect(x * CELL, y * CELL, CELL, CELL);
    }
  }

  ctx.strokeStyle = "rgba(255,255,255,0.07)";
  ctx.lineWidth = 1;
  ctx.beginPath();
  for (let y = 0; y < world_height; y++) {
    for (let x = 0; x < world_width; x++) {
      if (biomeAt(x, y) !== WASTELAND) continue;
      ctx.moveTo(x * CELL + CELL * 0.2, y * CELL + CELL * 0.8);
      ctx.lineTo(x * CELL + CELL * 0.8, y * CELL + CELL * 0.2);
    }
  }
  ctx.stroke();

  ctx.strokeStyle = "rgba(235,240,250,0.55)";
  ctx.lineWidth = 2;
  ctx.beginPath();
  for (let y = 0; y < world_height; y++) {
    for (let x = 0; x < world_width; x++) {
      const kind = biomeAt(x, y);
      if (x + 1 < world_width && biomeAt(x + 1, y) !== kind) {
        ctx.moveTo((x + 1) * CELL, y * CELL);
        ctx.lineTo((x + 1) * CELL, (y + 1) * CELL);
      }
      if (y + 1 < world_height && biomeAt(x, y + 1) !== kind) {
        ctx.moveTo(x * CELL, (y + 1) * CELL);
        ctx.lineTo((x + 1) * CELL, (y + 1) * CELL);
      }
    }
  }
  ctx.stroke();
}

// Light energy glows warm amber, chemical energy glows cool teal; a cell rich in both brightens
// toward white where the two overlap (additive blending, see paintEnergyField). Drawn once per
// incoming state onto an off-screen canvas sized to the world in pixels, then blitted as a whole
// in the draw loop below -- see heatmapRef for why. Cells stay visibly empty when they hold no
// energy of either kind, so springs -- which regenerate back up between harvests, unlike plain
// cells -- stand out simply by staying bright more of the time, with no separate "this is a
// spring" flag needed.
function drawHeatmap(
  heatmapRef: React.MutableRefObject<HTMLCanvasElement | null>,
  state: SimState,
  layers: WorldLayers,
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
  ctx.globalCompositeOperation = "lighter";

  const { world_width, world_height, light_energy, chemical_energy, water_level, organic_level, biome } = state;
  for (let y = 0; y < world_height; y++) {
    for (let x = 0; x < world_width; x++) {
      const i = y * world_width + x;
      // Wasteland is barren, nothing can be stored there; never draw energy on it.
      if (biome[i] === WASTELAND) continue;
      const light = light_energy[i] ?? 0;
      const chemical = chemical_energy[i] ?? 0;
      const water = layers.water ? (water_level?.[i] ?? 0) : 0;
      const organic = layers.organic ? (organic_level?.[i] ?? 0) : 0;
      // Nearly-empty cells (a few leftover points of energy) would only add faint haze everywhere.
      const showLight = light >= MIN_VISIBLE_ENERGY;
      const showChemical = chemical >= MIN_VISIBLE_ENERGY;
      const showWater = water >= MIN_VISIBLE_ENERGY;
      const showOrganic = organic >= MIN_VISIBLE_ORGANIC;
      if (!showLight && !showChemical && !showWater && !showOrganic) continue;
      const cx = x * CELL + CELL / 2;
      const cy = y * CELL + CELL / 2;
      if (showWater) paintEnergyField(ctx, cx, cy, water, "70,130,255");
      if (showLight) paintEnergyField(ctx, cx, cy, light, "255,196,120");
      if (showChemical) paintEnergyField(ctx, cx, cy, chemical, "110,200,220");
      if (showOrganic) paintEnergyField(ctx, cx, cy, Math.max(organic, 120), "200,120,60");
    }
  }

  ctx.globalCompositeOperation = "source-over";
}

/**
 * Renders the world on a canvas, animating organisms smoothly between the last two received
 * states instead of snapping to each new one.
 *
 * Visual style is "bioluminescent microscopy": each organism is a translucent membrane around a
 * brighter nucleus (drawOrganism), its brightness driven by its own energy; light/chemical energy
 * are soft overlapping glows rather than a flat grid of squares (drawHeatmap/paintEnergyField);
 * births/deaths bloom in/dissolve out instead of popping (see `bloom` in drawOrganism); and a
 * moving organism stretches along its direction of travel with an optional short fading trail
 * (computeStretch/drawTrail, toggled by SHOW_TRAILS). None of this reflects new simulation data --
 * only how the same `SimState` is drawn.
 *
 * A few more decorative touches round this out: each organism gets a small set of individual
 * traits (size, nucleus ovalness, membrane thickness, a couple of drifting internal flecks -- see
 * organismShape) derived from a hash of its id, purely so a crowded map doesn't read as one cell
 * copied a hundred times; a slow idle "breathing" pulse, each on its own phase, so a stationary
 * organism still reads as alive; and a brief expanding ring while a new organism is growing in,
 * separate from the symmetric birth/death bloom, so a birth reads as its own event. None of these
 * are genetic or inherited -- the API exposes neither a genome nor a species id, so they're
 * presented as individual flourishes, not biology.
 *
 * Why interpolate at all: the backend only *sends* a new state a few times a second (WebSocket
 * broadcast interval), but the simulation itself can run much faster (tens of ticks per second).
 * Drawing organisms straight at their latest reported cell made fast runs look like a slideshow --
 * every redraw was a multi-cell jump instead of a step. Interpolating position (and energy, for a
 * smoothly brightening/dimming nucleus) over the time between updates, on a requestAnimationFrame
 * loop decoupled from when updates actually arrive, fixes that regardless of how fast the
 * simulation or the network is.
 *
 * Three cases beyond plain movement need their own handling, all driven by comparing consecutive
 * `state`s rather than just the latest one:
 *  - Births (a new organism id): grown in over BIRTH_FADE_MS instead of popping in at full size.
 *  - Deaths (an id that disappeared): kept on screen, fading out over DEATH_FADE_MS at its last
 *    known position, instead of vanishing on the very next redraw.
 *  - A reseed (state.epoch changed) or the simulation clock moving backwards: organism ids are
 *    reused from 1 in a fresh world (see Simulation::add_organism), so carrying over a position
 *    from the previous epoch for "the same" id would draw a bogus slide across the whole map.
 *    All interpolation/fade/trail state is dropped and the new population snaps in instead.
 */
export function WorldCanvas({ state, layers, selectedId, onSelect }: Props) {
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

  // Off-screen buffer for the biome tint, drawn the same way and for the same reason as
  // heatmapRef, just beneath it (see drawBiomes/the draw loop below).
  const biomeRef = useRef<HTMLCanvasElement | null>(null);

  // Each organism's on-screen position on the *previous* animation frame, plus when that frame
  // was, so the draw loop can derive an instantaneous speed/direction for the stretch and trail
  // effects without needing to know anything about how interpolation itself works. Rebuilt fresh
  // every frame from only the organisms actually drawn that frame, so it never grows unbounded.
  const lastDrawRef = useRef<Map<number, { x: number; y: number; t: number }>>(new Map());

  // The stretch actually drawn for each organism on the *previous* frame, so the draw loop can
  // ease the magnitude toward its new target instead of snapping (see STRETCH_SMOOTHING). Rebuilt
  // fresh every frame alongside lastDrawRef, for the same reason.
  const stretchRef = useRef<Map<number, { angle: number; magnitude: number }>>(new Map());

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
      const pos = isReset ? to : interpolatePose(from, to, t);
      current.set(id, { x: pos.x, y: pos.y, energy: pos.energy, color: to.color });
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

    drawBiomes(biomeRef, state, width, height);
  }, [state, width, height]);

  // Separate from the segment bookkeeping above so that flipping a layer toggle redraws the
  // heatmap without restarting the organisms' interpolation.
  useEffect(() => {
    drawHeatmap(heatmapRef, state, layers, width, height);
  }, [state, layers, width, height]);

  // The actual draw loop: runs continuously at display refresh rate, independent of how often
  // `state` changes, so motion stays smooth even when updates are slow or irregular.
  useEffect(() => {
    const canvas = ref.current;
    const ctx = canvas?.getContext("2d");
    if (!canvas || !ctx) return;
    let frame: number;

    const draw = () => {
      const now = performance.now();
      const t = Math.min(1, (now - segmentStartRef.current) / segmentDurationRef.current);

      ctx.fillStyle = "#0d1016";
      ctx.fillRect(0, 0, width, height);
      if (biomeRef.current) {
        ctx.drawImage(biomeRef.current, 0, 0);
      }
      if (heatmapRef.current) {
        ctx.drawImage(heatmapRef.current, 0, 0);
      }
      ctx.strokeStyle = "rgba(140,160,190,0.06)";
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
      for (const [id, death] of deathsRef.current) {
        const progress = fadeProgress(now - death.since, DEATH_FADE_MS);
        if (progress < 1) {
          drawOrganism(ctx, death.pose, 1 - progress, false, { angle: 0, magnitude: 0 }, organismShape(id), now, false);
        }
      }

      // Rebuilt fresh every frame (see lastDrawRef/stretchRef) so an organism that died is
      // naturally dropped from them without any extra bookkeeping.
      const nextDrawPositions = new Map<number, { x: number; y: number; t: number }>();
      const nextStretch = new Map<number, { angle: number; magnitude: number }>();
      for (const [id, to] of toRef.current) {
        const from = fromRef.current.get(id) ?? to;
        const pos = interpolatePose(from, to, t);
        const birthStart = birthStartRef.current.get(id);
        const strength = birthStart === undefined ? 1 : fadeProgress(now - birthStart, BIRTH_FADE_MS);
        const isBirth = birthStart !== undefined && strength < 1;

        const previousDraw = lastDrawRef.current.get(id);
        const targetStretch =
          previousDraw === undefined
            ? { angle: 0, magnitude: 0 }
            : computeStretch(pos.x - previousDraw.x, pos.y - previousDraw.y, now - previousDraw.t);
        // Ease the magnitude toward its target (see STRETCH_SMOOTHING); keep the angle exact
        // whenever there's real movement this frame, only holding the previous angle while
        // stationary so a dampening tail doesn't visibly rotate back to zero.
        const previousStretch = stretchRef.current.get(id) ?? { angle: targetStretch.angle, magnitude: 0 };
        const stretch = {
          angle: targetStretch.magnitude > 0 ? targetStretch.angle : previousStretch.angle,
          magnitude: lerp(previousStretch.magnitude, targetStretch.magnitude, STRETCH_SMOOTHING),
        };
        nextStretch.set(id, stretch);

        const pose = { x: pos.x, y: pos.y, color: to.color, energy: pos.energy };
        if (SHOW_TRAILS && previousDraw !== undefined && stretch.magnitude > 0.01) {
          drawTrail(ctx, previousDraw, pose, strength);
        }
        drawOrganism(ctx, pose, strength, id === selectedId, stretch, organismShape(id), now, isBirth);
        nextDrawPositions.set(id, { x: pos.x, y: pos.y, t: now });
      }
      lastDrawRef.current = nextDrawPositions;
      stretchRef.current = nextStretch;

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


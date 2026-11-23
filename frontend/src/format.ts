import type { SimulationStatistics } from "./api";

// Matches the fixed order of core/season_cycle.hpp's Seasons array (spring, summer, autumn,
// winter); the firmware only ever sends the English name, so the emoji/Russian label pairing
// lives here on the frontend.
export const SEASON_LABELS: Record<string, string> = {
  spring: "🌱 Весна",
  summer: "☀️ Лето",
  autumn: "🍂 Осень",
  winter: "❄️ Зима",
};

export function seasonLabel(name: string): string {
  return SEASON_LABELS[name] ?? name;
}

// Formats a millisecond duration as "Hч Mм Sс" -- shared by metrics.uptime_ms (how long the
// ESP32 itself has been powered on), state.epoch_elapsed_ms (how long the simulation's current
// epoch has been running) and the duration of a finished epoch.
export function formatDuration(ms: number): string {
  const s = Math.floor(ms / 1000);
  const h = Math.floor(s / 3600);
  const m = Math.floor((s % 3600) / 60);
  return `${h}ч ${m}м ${s % 60}с`;
}

// Index order matches experiments/scenarios.hpp's Biome enum.
export interface BiomeInfo {
  name: string;
  hint: string;
  // Opaque base color, used for the map's terrain and the legend swatch.
  color: string;
}

export const BIOMES: BiomeInfo[] = [
  { name: "Световые равнины", hint: "много источников света", color: "#8a6a24" },
  { name: "Химические поля", hint: "много химической энергии", color: "#1f6f7d" },
  { name: "Пустошь", hint: "энергии нет совсем", color: "#07090d" },
  { name: "Переходные земли", hint: "понемногу того и другого", color: "#4a4466" },
];

export const WASTELAND = 2;

export interface DeathCause {
  key: string;
  label: string;
  hint: string;
  count: number;
  color: string;
}

// Splits every death into one cause. deaths_by_no_energy counts *all* deaths that ended at zero
// energy (see SimulationStatistics in api.ts); predation and exhaustion-by-reproduction are
// subsets of it, so what is left over is plain starvation. Max(0, ...) only guards against a
// counter pair read mid-update or restored from an older save, never against normal data.
export function deathCauses(stats: SimulationStatistics): DeathCause[] {
  const starvation = Math.max(
    0,
    stats.deaths_by_no_energy - stats.deaths_by_predation - stats.deaths_by_reproduction
  );
  return [
    { key: "starvation", label: "Голод", hint: "затраты превысили добычу энергии", count: starvation, color: "#d9822b" },
    { key: "thirst", label: "Жажда", hint: "обезвоживание", count: stats.deaths_by_thirst, color: "#4aa3ff" },
    { key: "age", label: "Старость", hint: "достигли предельного возраста", count: stats.deaths_by_age, color: "#8a93a6" },
    { key: "predation", label: "Хищники", hint: "убиты атакой другого организма", count: stats.deaths_by_predation, color: "#d9534f" },
    {
      key: "reproduction",
      label: "Истощение от размножения",
      hint: "потратили всю энергию на потомка",
      count: stats.deaths_by_reproduction,
      color: "#b565d9",
    },
  ];
}

export function totalDeaths(stats: SimulationStatistics): number {
  return stats.deaths_by_no_energy + stats.deaths_by_age + stats.deaths_by_thirst;
}

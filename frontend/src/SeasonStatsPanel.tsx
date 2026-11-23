import type { SeasonStatistics, SimState } from "./api";

// Column labels in season_index order (0=spring, 1=summer, 2=autumn, 3=winter), matching
// core/season_cycle.hpp's Seasons array and format.ts's SEASON_LABELS.
const SEASON_COLUMNS = ["🌱 Весна", "☀️ Лето", "🍂 Осень", "❄️ Зима"];

function mean(sum: number, samples: number): number {
  return samples > 0 ? sum / samples : 0;
}

// season_stats samples are taken once a second (see simulation_task.cpp's EvolutionIntervalUs),
// so total/samples is already a per-second rate; x60 turns that into per-minute.
function perMinute(total: number, samples: number): number {
  return samples > 0 ? (total / samples) * 60 : 0;
}

interface Row {
  label: string;
  format: (s: SeasonStatistics) => string;
}

// Raw accumulators (see SeasonStatistics in api.ts/shared_state.hpp) only mean something divided
// by `samples` -- births/deaths/harvested energy turn into per-minute rates, population/energy/
// diversity sums turn into means. Rows mirror the metrics the user asked to track per season.
const ROWS: Row[] = [
  { label: "Средняя популяция", format: (s) => mean(s.population_sum, s.samples).toFixed(1) },
  { label: "Рождений/мин", format: (s) => perMinute(s.births, s.samples).toFixed(1) },
  { label: "Смертей/мин", format: (s) => perMinute(s.deaths, s.samples).toFixed(1) },
  { label: "Средняя энергия", format: (s) => mean(s.energy_sum, s.samples).toFixed(1) },
  { label: "Добыча света/мин", format: (s) => perMinute(s.light_harvested, s.samples).toFixed(1) },
  { label: "Добыча химии/мин", format: (s) => perMinute(s.chemical_harvested, s.samples).toFixed(1) },
  { label: "Разнообразие", format: (s) => `${mean(s.diversity_sum, s.samples).toFixed(1)}%` },
];

/**
 * Per-season running totals (see SeasonStatistics in api.ts/shared_state.hpp), accumulated across
 * the device's whole uptime rather than just the epoch in progress -- the point is to compare how
 * a season behaves across many runs ("did making winter easier actually help, or did it just move
 * the die-off to autumn?"), not only to show the season active right now (see the "Мир" panel for
 * that). A season with zero samples (not reached yet since boot) shows "—" instead of NaN.
 *
 * Hidden entirely while seasons are disabled (an older resumed snapshot, or a scenario built
 * without them) since every column would otherwise just read "—".
 */
export function SeasonStatsPanel({ state }: { state: SimState }) {
  if (!state.season_enabled) return null;

  return (
    <section className="panel">
      <h2>📊 Статистика по сезонам</h2>
      <div className="table-wrap">
        <table>
          <thead>
            <tr>
              <th>Метрика</th>
              {SEASON_COLUMNS.map((label) => (
                <th key={label}>{label}</th>
              ))}
            </tr>
          </thead>
          <tbody>
            {ROWS.map((row) => (
              <tr key={row.label}>
                <td>{row.label}</td>
                {state.season_stats.map((s, i) => (
                  <td key={i}>{s.samples > 0 ? row.format(s) : "—"}</td>
                ))}
              </tr>
            ))}
            {/* Extinctions is a plain count, not a rate derived from `samples` -- shown even for
                a season with zero samples so far this boot, since "0" is still a meaningful
                answer (unlike the rows above, where "—" means "no data yet"). See
                SeasonStatistics.extinctions and docs/tuning-presets.md for why this is a more
                direct "which season actually kills the population" signal than births/deaths
                per minute, which can be skewed by post-reseed population-boom bursts landing in
                a particular season. */}
            <tr>
              <td>Вымираний</td>
              {state.season_stats.map((s, i) => (
                <td key={i}>{s.extinctions}</td>
              ))}
            </tr>
          </tbody>
        </table>
      </div>
    </section>
  );
}

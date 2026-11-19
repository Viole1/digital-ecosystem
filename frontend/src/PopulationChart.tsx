import type { HistoryPoint } from "./hooks";

interface Props {
  history: HistoryPoint[];
  maxPopulation: number;
}

const W = 360;
const H = 90;

export function PopulationChart({ history, maxPopulation }: Props) {
  if (history.length < 2) return <div className="muted">Нужно больше данных для графика…</div>;

  const top = Math.max(maxPopulation, 1);
  const first = history[0].tick;
  const span = Math.max(history[history.length - 1].tick - first, 1);
  const points = history
    .map((p) => `${(((p.tick - first) / span) * W).toFixed(1)},${(H - (p.population / top) * H).toFixed(1)}`)
    .join(" ");

  return (
    <svg viewBox={`0 0 ${W} ${H}`} className="chart" preserveAspectRatio="none">
      <polyline points={points} fill="none" stroke="#5ec27a" strokeWidth="1.5" vectorEffect="non-scaling-stroke" />
    </svg>
  );
}

import type { SimulationStatistics } from "./api";
import { deathCauses, totalDeaths } from "./format";

// Horizontal stacked bar plus a table of the same numbers, splitting every death into exactly one
// cause (see deathCauses in format.ts). Used both for the live counters of the epoch in progress
// and, frozen, in the end-of-epoch window.
export function DeathBreakdown({ stats }: { stats: SimulationStatistics }) {
  const total = totalDeaths(stats);
  const causes = deathCauses(stats);

  if (total === 0) return <div className="muted">Смертей пока не было.</div>;

  return (
    <div className="deaths">
      <div className="stackbar" role="img" aria-label="Причины смертей">
        {causes
          .filter((cause) => cause.count > 0)
          .map((cause) => (
            <span
              key={cause.key}
              style={{ width: `${(cause.count / total) * 100}%`, background: cause.color }}
              title={`${cause.label}: ${cause.count}`}
            />
          ))}
      </div>
      <table className="causes">
        <tbody>
          {causes.map((cause) => (
            <tr key={cause.key} title={cause.hint}>
              <td className="label">
                <span className="legend-swatch" style={{ background: cause.color }} /> {cause.label}
              </td>
              <td>{cause.count}</td>
              <td className="muted">{((cause.count / total) * 100).toFixed(1)}%</td>
            </tr>
          ))}
        </tbody>
      </table>
    </div>
  );
}

import type { SimState } from "./api";
import { DeathBreakdown } from "./DeathBreakdown";

// Why organisms are dying right now, for the epoch in progress (the counters are reset on every
// reseed, see SimState.statistics). Complements the per-season table, which says *when* the
// deaths happen, with *what* causes them.
export function DeathCausesPanel({ state }: { state: SimState }) {
  const stats = state.statistics;
  return (
    <section className="panel">
      <h2>☠ Причины смертей (текущая эпоха)</h2>
      <DeathBreakdown stats={stats} />
      <dl className="kv small">
        <dt>Убийств хищниками</dt>
        <dd>{stats.kills}</dd>
        <dt>Украдено энергии</dt>
        <dd>{stats.energy_stolen}</dd>
        <dt>Ошибок VM (организмы с отказом программы)</dt>
        <dd>{stats.vm_errors}</dd>
      </dl>
    </section>
  );
}

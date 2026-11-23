import { useEffect } from "react";
import type { SimState } from "./api";
import { DeathBreakdown } from "./DeathBreakdown";
import { formatDuration, seasonLabel, totalDeaths } from "./format";

interface Props {
  state: SimState;
  onClose: () => void;
}

// Window with the totals of the epoch that just ended (the firmware reseeds a fresh world right
// away, see simulation_task.cpp, so this is the only place those totals are still visible).
// state.epoch counts finished epochs, so the epoch summarized here is number state.epoch.
export function EpochModal({ state, onClose }: Props) {
  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      if (event.key === "Escape") onClose();
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [onClose]);

  if (!state.has_last_epoch || !state.last_epoch) return null;
  const epoch = state.last_epoch;
  const stats = epoch.statistics;
  const [lightHarvested, chemicalHarvested, organicHarvested, waterDrunk] = stats.energy_harvested;
  const deaths = totalDeaths(stats);
  const averageLifespan = deaths > 0 ? stats.dead_lifespan_sum / deaths : 0;
  const averageOffspring = deaths > 0 ? stats.dead_offspring_sum / deaths : 0;
  const mutationRate = stats.births > 0 ? (stats.mutated_births / stats.births) * 100 : 0;
  const years = state.season_enabled ? epoch.ticks / (4 * 10000) : null;

  const download = () => {
    const blob = new Blob([JSON.stringify({ epoch: state.epoch, ...epoch }, null, 2)], {
      type: "application/json",
    });
    const url = URL.createObjectURL(blob);
    const link = document.createElement("a");
    link.href = url;
    link.download = `epoch-${state.epoch}.json`;
    link.click();
    URL.revokeObjectURL(url);
  };

  return (
    <div className="modal-backdrop" onClick={onClose}>
      <div
        className="modal"
        role="dialog"
        aria-modal="true"
        aria-label={`Итоги эпохи ${state.epoch}`}
        onClick={(event) => event.stopPropagation()}
      >
        <h2>
          Эпоха №{state.epoch} завершена <span className="badge warn">популяция вымерла</span>
        </h2>
        <p className="muted">
          Мир засеян заново — началась эпоха №{state.epoch + 1}. Ниже итоги завершившейся.
        </p>

        <div className="cards">
          <div className="card">
            <div className="card-value">{epoch.ticks}</div>
            <div className="card-label">тактов{years !== null ? ` (≈ ${years.toFixed(1)} лет)` : ""}</div>
          </div>
          <div className="card">
            <div className="card-value">{formatDuration(epoch.duration_ms)}</div>
            <div className="card-label">реального времени</div>
          </div>
          <div className="card">
            <div className="card-value">
              {epoch.season_enabled ? seasonLabel(epoch.season_name) : "—"}
            </div>
            <div className="card-label">сезон вымирания</div>
          </div>
          <div className="card">
            <div className="card-value">{stats.peak_population}</div>
            <div className="card-label">пик популяции</div>
          </div>
        </div>

        <div className="modal-grid">
          <div>
            <h3>Причины смертей ({deaths})</h3>
            <DeathBreakdown stats={stats} />
          </div>
          <div>
            <h3>Эволюция и энергия</h3>
            <dl className="kv small">
              <dt>Рождений (с мутацией)</dt>
              <dd>
                {stats.births} ({stats.mutated_births}, {mutationRate.toFixed(1)}%)
              </dd>
              <dt>Максимальное поколение</dt>
              <dd>{stats.max_generation_reached}</dd>
              <dt>Средняя жизнь</dt>
              <dd>{averageLifespan.toFixed(1)} тактов</dd>
              <dt>Потомков на организм</dt>
              <dd>{averageOffspring.toFixed(2)}</dd>
              <dt>Убийств / украдено</dt>
              <dd>
                {stats.kills} / {stats.energy_stolen}
              </dd>
              <dt>Добыто (свет / химия)</dt>
              <dd>
                {lightHarvested} / {chemicalHarvested}
              </dd>
              <dt>Добыто органики / выпито воды</dt>
              <dd>
                {organicHarvested} / {waterDrunk}
              </dd>
              <dt>Оставлено органики</dt>
              <dd>{stats.organic_deposited}</dd>
              <dt>Ошибок VM</dt>
              <dd>{stats.vm_errors}</dd>
            </dl>
          </div>
        </div>

        <div className="row end">
          <button onClick={download}>⬇ Скачать JSON</button>
          <button onClick={onClose} autoFocus>
            Закрыть
          </button>
        </div>
      </div>
    </div>
  );
}

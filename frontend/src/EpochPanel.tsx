import type { SimState } from "./api";

// Shown once the whole population has died at least once: a summary of the epoch that just
// ended (the firmware reseeds a fresh world right away, see simulation_task.cpp, so this is the
// only place that run's totals are still visible). Download is intentionally not implemented yet
// -- the button below is a placeholder for it.
export function EpochPanel({ state }: { state: SimState }) {
  if (!state.has_last_epoch || !state.last_epoch) return null;
  const epoch = state.last_epoch;
  const stats = epoch.statistics;
  const [lightHarvested, chemicalHarvested] = stats.energy_harvested;
  const totalDeaths = stats.deaths_by_no_energy + stats.deaths_by_age;
  const averageLifespan = totalDeaths > 0 ? stats.dead_lifespan_sum / totalDeaths : 0;
  const mutationRate = stats.births > 0 ? (stats.mutated_births / stats.births) * 100 : 0;

  return (
    <section className="panel">
      <h2>
        Итоги эпохи №{state.epoch} <span className="badge warn">популяция вымерла</span>
      </h2>
      <dl className="kv">
        <dt>Длительность</dt>
        <dd>{epoch.ticks} тактов</dd>
        <dt>Рождений (с мутацией)</dt>
        <dd>
          {stats.births} ({stats.mutated_births})
        </dd>
        <dt>Частота мутаций</dt>
        <dd>{mutationRate.toFixed(1)}%</dd>
        <dt>Смертей от голода</dt>
        <dd>{stats.deaths_by_no_energy}</dd>
        <dt>Смертей от старости</dt>
        <dd>{stats.deaths_by_age}</dd>
        <dt>Средняя продолжительность жизни</dt>
        <dd>{averageLifespan.toFixed(1)} тактов</dd>
        <dt>Убийств / украдено энергии</dt>
        <dd>
          {stats.kills} / {stats.energy_stolen}
        </dd>
        <dt>Ошибок VM</dt>
        <dd>{stats.vm_errors}</dd>
        <dt>Максимальное поколение</dt>
        <dd>{stats.max_generation_reached}</dd>
        <dt>Пиковая популяция</dt>
        <dd>{stats.peak_population}</dd>
        <dt>Добыто энергии (свет / химия)</dt>
        <dd>
          {lightHarvested} / {chemicalHarvested}
        </dd>
      </dl>
      <div className="row">
        <button disabled title="Скоро: выгрузка итогов в файл">
          ⬇ Скачать итоги (скоро)
        </button>
      </div>
    </section>
  );
}

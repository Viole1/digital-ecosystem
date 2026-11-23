import type { SimState } from "./api";
import { totalDeaths as countDeaths } from "./format";

// Health-of-the-run analytics beyond the raw population count, computed live on the ESP32 every
// iteration (see simulation_task.cpp's publish_state()) -- no need to wait for an extinction to
// see how the population is actually evolving.
export function EvolutionPanel({ state }: { state: SimState }) {
  const stats = state.statistics;
  const totalDeaths = countDeaths(stats);
  const averageLifespan = totalDeaths > 0 ? stats.dead_lifespan_sum / totalDeaths : 0;
  const mutationRate = stats.births > 0 ? (stats.mutated_births / stats.births) * 100 : 0;

  return (
    <section className="panel">
      <h2>🧬 Эволюционная аналитика</h2>
      <dl className="kv">
        <dt>Максимальное поколение</dt>
        <dd>{stats.max_generation_reached}</dd>
        <dt>Среднее поколение</dt>
        <dd>{state.average_generation.toFixed(2)}</dd>
        <dt>Средняя продолжительность жизни</dt>
        <dd>{totalDeaths > 0 ? `${averageLifespan.toFixed(1)} тактов` : "ещё нет смертей"}</dd>
        <dt>Рождений в минуту</dt>
        <dd>{state.births_per_minute.toFixed(1)}</dd>
        <dt>Смертей в минуту</dt>
        <dd>{state.deaths_per_minute.toFixed(1)}</dd>
        <dt>Средняя энергия</dt>
        <dd>{state.average_energy.toFixed(1)}</dd>
        <dt>Генетическое разнообразие</dt>
        <dd>
          {state.genetic_diversity_percent.toFixed(1)}% ({state.unique_genome_count} из {state.population})
        </dd>
        <dt>Частота мутаций</dt>
        <dd>{mutationRate.toFixed(1)}%</dd>
      </dl>
    </section>
  );
}

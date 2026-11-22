import { useState } from "react";
import { normalizeBase } from "./api";
import { Controls } from "./Controls";
import { EpochPanel } from "./EpochPanel";
import { EvolutionPanel } from "./EvolutionPanel";
import { HistoryCharts } from "./HistoryCharts";
import { useLiveState, type Transport } from "./hooks";
import { MetricsPanel } from "./MetricsPanel";
import { OrganismInspector } from "./OrganismInspector";
import { OrganismTable } from "./OrganismTable";
import { PopulationChart } from "./PopulationChart";
import { SeasonStatsPanel } from "./SeasonStatsPanel";
import { WorldCanvas } from "./WorldCanvas";

const STORAGE_KEY = "digital-ecosystem.device";

// Matches the fixed order of core/season_cycle.hpp's Seasons array (spring, summer, autumn,
// winter); the firmware only ever sends the English name, so the emoji/Russian label pairing
// lives here on the frontend.
const SEASON_LABELS: Record<string, string> = {
  spring: "🌱 Весна",
  summer: "☀️ Лето",
  autumn: "🍂 Осень",
  winter: "❄️ Зима",
};

function formatSeason(state: { season_enabled: boolean; season_name: string; season_progress: number }) {
  if (!state.season_enabled) {
    return "выключены";
  }
  const label = SEASON_LABELS[state.season_name] ?? state.season_name;
  return `${label} (${(state.season_progress * 100).toFixed(0)}%)`;
}

export function App() {
  const [input, setInput] = useState(() => localStorage.getItem(STORAGE_KEY) ?? "");
  const [base, setBase] = useState(() => normalizeBase(localStorage.getItem(STORAGE_KEY) ?? ""));
  const [transport, setTransport] = useState<Transport>("ws");
  const [selectedId, setSelectedId] = useState<number | null>(null);

  const { state, status, error, history } = useLiveState(base, transport, 500);

  const connect = (event: React.FormEvent) => {
    event.preventDefault();
    localStorage.setItem(STORAGE_KEY, input.trim());
    setSelectedId(null);
    setBase(normalizeBase(input));
  };

  return (
    <div className="app">
      <header>
        <h1>Digital Ecosystem</h1>
        <form onSubmit={connect} className="connect">
          <input
            placeholder="IP ESP32, например 192.168.1.50"
            value={input}
            onChange={(e) => setInput(e.target.value)}
            spellCheck={false}
          />
          <select value={transport} onChange={(e) => setTransport(e.target.value as Transport)}>
            <option value="ws">WebSocket</option>
            <option value="poll">Опрос /api/state</option>
          </select>
          <button type="submit">Подключиться</button>
          <span className={`badge ${status === "live" ? "ok" : status === "error" ? "bad" : ""}`}>
            {{ idle: "не подключено", connecting: "подключение…", live: "online", error: "нет связи" }[status]}
          </span>
        </form>
      </header>

      {error && status !== "live" && <div className="banner bad">{error}</div>}

      {!state ? (
        <p className="muted">
          {base ? "Ожидание данных от устройства…" : "Введите IP-адрес ESP32 (его печатает монитор прошивки) и нажмите «Подключиться»."}
        </p>
      ) : (
        <main>
          <div className="col">
            <section className="panel">
              <h2>Мир</h2>
              <dl className="kv inline">
                <dt>Такт</dt>
                <dd>{state.tick}</dd>
                <dt>Эпоха</dt>
                <dd>{state.epoch}</dd>
                <dt>Популяция</dt>
                <dd>
                  {state.population} / {state.max_population}
                </dd>
                <dt>Скорость</dt>
                <dd>{state.ticks_per_second} т/с</dd>
                <dt>Сезон</dt>
                <dd>{formatSeason(state)}</dd>
                <dt>Свет</dt>
                <dd>{(state.light_fraction * 100).toFixed(1)}%</dd>
                <dt>Химия</dt>
                <dd>{(state.chemical_fraction * 100).toFixed(1)}%</dd>
                <dt>Записей родословной</dt>
                <dd>{state.lineage_records}</dd>
                <dt>Статус</dt>
                <dd>{state.auto_paused ? "авто-пауза" : state.paused ? "пауза" : "идёт"}</dd>
              </dl>
              <div className="world-wrap">
                <WorldCanvas state={state} selectedId={selectedId} onSelect={setSelectedId} />
              </div>
            </section>
            <EpochPanel state={state} />
            <EvolutionPanel state={state} />
            <SeasonStatsPanel state={state} />
            <section className="panel">
              <h2>Популяция во времени</h2>
              <PopulationChart history={history} maxPopulation={state.max_population} />
            </section>
          </div>

          <div className="col">
            <Controls base={base} state={state} />
            <MetricsPanel base={base} state={state} />
            <HistoryCharts base={base} />
            <OrganismInspector base={base} organismId={selectedId} />
          </div>

          <div className="wide">
            <OrganismTable organisms={state.organisms} selectedId={selectedId} onSelect={setSelectedId} />
          </div>
        </main>
      )}
    </div>
  );
}

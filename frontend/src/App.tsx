import { useEffect, useRef, useState } from "react";
import { normalizeBase } from "./api";
import { Controls } from "./Controls";
import { DeathCausesPanel } from "./DeathCausesPanel";
import { EpochModal } from "./EpochModal";
import { EvolutionPanel } from "./EvolutionPanel";
import { seasonLabel } from "./format";
import { HistoryCharts } from "./HistoryCharts";
import { useLiveState, type Transport } from "./hooks";
import { MetricsPanel } from "./MetricsPanel";
import { OrganismInspector } from "./OrganismInspector";
import { OrganismTable } from "./OrganismTable";
import { PopulationChart } from "./PopulationChart";
import { SeasonStatsPanel } from "./SeasonStatsPanel";
import { WorldCanvas, type WorldLayers } from "./WorldCanvas";
import { WorldLegend } from "./WorldLegend";

const STORAGE_KEY = "digital-ecosystem.device";

function Stat({ label, value, hint }: { label: string; value: React.ReactNode; hint?: string }) {
  return (
    <div className="stat" title={hint}>
      <div className="stat-label">{label}</div>
      <div className="stat-value">{value}</div>
    </div>
  );
}

export function App() {
  const [input, setInput] = useState(() => localStorage.getItem(STORAGE_KEY) ?? "");
  const [base, setBase] = useState(() => normalizeBase(localStorage.getItem(STORAGE_KEY) ?? ""));
  const [transport, setTransport] = useState<Transport>("ws");
  const [selectedId, setSelectedId] = useState<number | null>(null);
  const [epochModalOpen, setEpochModalOpen] = useState(false);
  const [layers, setLayers] = useState<WorldLayers>({ water: false, organic: true });
  // The epoch counter seen on the previous update; null until the first state arrives, so that
  // connecting to a device that already finished epochs earlier does not pop the window up.
  const lastEpoch = useRef<number | null>(null);

  const { state, status, error, history } = useLiveState(base, transport, 500);

  const currentEpoch = state?.epoch ?? null;
  useEffect(() => {
    if (currentEpoch === null) {
      lastEpoch.current = null;
      setEpochModalOpen(false);
      return;
    }
    if (lastEpoch.current !== null && currentEpoch > lastEpoch.current) {
      setEpochModalOpen(true);
    }
    lastEpoch.current = currentEpoch;
  }, [currentEpoch]);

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
        <>
          <div className="stats">
            <Stat label="Эпоха" value={`№${state.epoch + 1}`} hint="номер текущей эпохи" />
            <Stat
              label="Сезон"
              value={
                state.season_enabled
                  ? `${seasonLabel(state.season_name)} ${(state.season_progress * 100).toFixed(0)}%`
                  : "выключены"
              }
            />
            <Stat label="Популяция" value={`${state.population} / ${state.max_population}`} />
            <Stat label="Такт" value={state.tick} />
            <Stat label="Скорость" value={`${state.achieved_ticks_per_second.toFixed(0)} / ${state.ticks_per_second} т/с`} hint="достигнуто / целевая" />
            <Stat label="Свет" value={`${(state.light_fraction * 100).toFixed(0)}%`} hint="доля заполненности энергией света" />
            <Stat label="Химия" value={`${(state.chemical_fraction * 100).toFixed(0)}%`} hint="доля заполненности химической энергией" />
            <Stat label="Вода" value={`${(state.water_fraction * 100).toFixed(0)}%`} hint="доля заполненности водой (зимой замерзает, весной тает)" />
            <Stat label="Органика" value={`${(state.organic_fraction * 100).toFixed(1)}%`} hint="энергия, оставшаяся после умерших организмов" />
            <Stat label="Статус" value={state.auto_paused ? "авто-пауза" : state.paused ? "пауза" : "идёт"} />
            {state.has_last_epoch && (
              <button className="stat-button" onClick={() => setEpochModalOpen(true)}>
                📋 Итоги эпохи №{state.epoch}
              </button>
            )}
          </div>

          <main>
            <div className="col">
              <section className="panel">
                <h2>Мир</h2>
                <WorldLegend state={state} layers={layers} onLayersChange={setLayers} />
                <div className="world-wrap">
                  <WorldCanvas state={state} layers={layers} selectedId={selectedId} onSelect={setSelectedId} />
                </div>
              </section>
              <section className="panel">
                <h2>Популяция во времени</h2>
                <PopulationChart history={history} maxPopulation={state.max_population} />
              </section>
              <SeasonStatsPanel state={state} />
            </div>

            <div className="col">
              <Controls base={base} state={state} />
              <MetricsPanel base={base} state={state} />
              <HistoryCharts base={base} />
              <OrganismInspector base={base} organismId={selectedId} />
              <DeathCausesPanel state={state} />
              <EvolutionPanel state={state} />
            </div>

            <div className="wide">
              <OrganismTable organisms={state.organisms} selectedId={selectedId} onSelect={setSelectedId} />
            </div>
          </main>

          {epochModalOpen && <EpochModal state={state} onClose={() => setEpochModalOpen(false)} />}
        </>
      )}
    </div>
  );
}

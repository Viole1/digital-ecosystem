import { useHistory } from "./hooks";
import type { HistorySample } from "./api";

interface Series {
  label: string;
  color: string;
  values: number[];
  format: (value: number) => string;
}

// Each series is normalized to its own 0..1 range rather than sharing one y-axis, since the
// series plotted together (e.g. PSRAM free in KB alongside lineage record count) have wildly
// different units -- what matters here is spotting a shared trend (e.g. "PSRAM free drops in
// step with lineage records rising"), not comparing absolute magnitudes.
function normalize(values: number[]): number[] {
  const min = Math.min(...values);
  const max = Math.max(...values);
  const span = max - min || 1;
  return values.map((v) => (v - min) / span);
}

const ChartWidth = 360;
const ChartHeight = 90;

function MultiSeriesChart({ series }: { series: Series[] }) {
  const length = series[0]?.values.length ?? 0;
  if (length < 2) return <div className="muted">Нужно больше данных для графика…</div>;

  return (
    <>
      <svg viewBox={`0 0 ${ChartWidth} ${ChartHeight}`} className="chart" preserveAspectRatio="none">
        {series.map((s) => {
          const normalized = normalize(s.values);
          const points = normalized
            .map((v, i) => `${((i / (length - 1)) * ChartWidth).toFixed(1)},${(ChartHeight - v * ChartHeight).toFixed(1)}`)
            .join(" ");
          return (
            <polyline
              key={s.label}
              points={points}
              fill="none"
              stroke={s.color}
              strokeWidth="1.5"
              vectorEffect="non-scaling-stroke"
            />
          );
        })}
      </svg>
      <div className="legend">
        {series.map((s) => (
          <span key={s.label} className="legend-item">
            <span className="legend-swatch" style={{ background: s.color }} />
            {s.label}: {s.format(s.values[s.values.length - 1])}
          </span>
        ))}
      </div>
    </>
  );
}

const kb = (bytes: number) => `${(bytes / 1024).toFixed(0)} КБ`;

// Long-term trend kept by the ESP32 itself (see history_buffer.hpp), so it survives a closed
// browser tab -- unlike PopulationChart, which only remembers what this page has seen since load.
export function HistoryCharts({ base }: { base: string }) {
  const { history, error } = useHistory(base, 60_000);

  if (error) return <section className="panel"><h2>История (ESP32)</h2><div className="badge bad">{error}</div></section>;
  if (!history) return <section className="panel"><h2>История (ESP32)</h2><div className="muted">Загрузка…</div></section>;

  const samples: HistorySample[] = history.samples;
  if (samples.length < 2) {
    return (
      <section className="panel">
        <h2>История (ESP32)</h2>
        <div className="muted">
          Накапливается — по одной записи каждые {history.interval_s} с ({samples.length}/{history.capacity}).
        </div>
      </section>
    );
  }

  return (
    <section className="panel">
      <h2>История (ESP32)</h2>
      <div className="muted" style={{ marginBottom: 8 }}>
        {samples.length} / {history.capacity} записей, по одной каждые {history.interval_s} с
      </div>

      <h3>Internal RAM</h3>
      <MultiSeriesChart
        series={[
          { label: "Свободно", color: "#5ec27a", values: samples.map((s) => s.free_heap_internal), format: kb },
          { label: "Минимум", color: "#ffd37a", values: samples.map((s) => s.min_free_heap_internal), format: kb },
          { label: "Макс. свободный блок", color: "#4c8dff", values: samples.map((s) => s.largest_free_block_internal), format: kb },
        ]}
      />

      <h3>PSRAM и популяция</h3>
      <MultiSeriesChart
        series={[
          { label: "PSRAM свободно", color: "#5ec27a", values: samples.map((s) => s.free_heap_psram), format: kb },
          { label: "Родословная", color: "#ff9d9d", values: samples.map((s) => s.lineage_records), format: (v) => `${v}` },
          { label: "Популяция", color: "#4c8dff", values: samples.map((s) => s.population), format: (v) => `${v}` },
        ]}
      />
    </section>
  );
}

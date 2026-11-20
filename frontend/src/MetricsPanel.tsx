import { useMetrics } from "./hooks";

const kb = (bytes: number) => `${(bytes / 1024).toFixed(1)} КБ`;

function formatUptime(ms: number): string {
  const s = Math.floor(ms / 1000);
  const h = Math.floor(s / 3600);
  const m = Math.floor((s % 3600) / 60);
  return `${h}ч ${m}м ${s % 60}с`;
}

export function MetricsPanel({ base }: { base: string }) {
  const { metrics, error } = useMetrics(base, 2000);

  return (
    <section className="panel">
      <h2>Метрики ESP32</h2>
      {error && <div className="badge bad">{error}</div>}
      {!metrics ? (
        <div className="muted">Загрузка…</div>
      ) : (
        <dl className="kv">
          <dt>Аптайм</dt>
          <dd>{formatUptime(metrics.uptime_ms)}</dd>
          <dt>Internal heap (свободно / мин.)</dt>
          <dd>
            {kb(metrics.free_heap_internal)} / {kb(metrics.min_free_heap_internal)}
          </dd>
          <dt>Наибольший свободный блок (internal)</dt>
          <dd>{kb(metrics.largest_free_block_internal)}</dd>
          <dt>PSRAM (свободно / мин.)</dt>
          <dd>
            {kb(metrics.free_heap_psram)} / {kb(metrics.min_free_heap_psram)}
          </dd>
          <dt>Задач FreeRTOS</dt>
          <dd>{metrics.task_count}</dd>
          <dt>Запас стека simulation_task</dt>
          <dd>{metrics.simulation_task_stack_headroom} Б</dd>
          <dt>Wi-Fi</dt>
          <dd>
            {metrics.wifi_connected ? "подключён" : "нет связи"} ({metrics.wifi_rssi} дБм)
          </dd>
          <dt>Сторож памяти</dt>
          <dd>
            {metrics.heap_guard_engaged ? (
              <span className="badge warn">сработал — симуляция приостановлена</span>
            ) : (
              "в норме"
            )}
          </dd>
        </dl>
      )}
    </section>
  );
}

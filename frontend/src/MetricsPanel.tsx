import type { SimState } from "./api";
import { useMetrics } from "./hooks";

const kb = (bytes: number) => `${(bytes / 1024).toFixed(1)} КБ`;

// Formats a millisecond duration as "Hч Mм Sс" -- shared by metrics.uptime_ms (how long the
// ESP32 itself has been powered on) and state.epoch_elapsed_ms (how long the simulation's current
// epoch has been running, reset on each reseed/extinction -- see shared_state.hpp's
// epoch_elapsed_ms). Keeping the two visually distinct is the point: a long uptime with a short
// simulation life means the world keeps dying and restarting even though the board itself is fine.
function formatDuration(ms: number): string {
  const s = Math.floor(ms / 1000);
  const h = Math.floor(s / 3600);
  const m = Math.floor((s % 3600) / 60);
  return `${h}ч ${m}м ${s % 60}с`;
}

// Below this, the ESP32-S3 is very likely throttling or close to its rated limit; shown as a
// warning rather than hidden, since it is exactly the kind of thing a 24/7 deployment should
// surface before it becomes a problem (see docs/esp32-autonomy.md).
const HighTemperatureC = 75;

export function MetricsPanel({ base, state }: { base: string; state: SimState | null }) {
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
          <dd>{formatDuration(metrics.uptime_ms)}</dd>
          <dt>Температура чипа</dt>
          <dd>
            {metrics.chip_temperature_c === null ? (
              "недоступно"
            ) : (
              <>
                {metrics.chip_temperature_c.toFixed(1)}°C{" "}
                {metrics.chip_temperature_c >= HighTemperatureC && (
                  <span className="badge warn">высокая</span>
                )}
              </>
            )}
          </dd>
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
          <dt>Сторож температуры</dt>
          <dd>
            {metrics.temp_guard_engaged ? (
              <span className="badge warn">сработал — симуляция приостановлена до остывания</span>
            ) : (
              "в норме"
            )}
          </dd>
          <dt>WebSocket: отправка кадра</dt>
          <dd>{(metrics.ws_last_send_duration_us / 1000).toFixed(2)} мс</dd>
          <dt>WebSocket: потеряно кадров</dt>
          <dd>
            {metrics.ws_frames_dropped} / {metrics.ws_frames_attempted}
            {metrics.ws_frames_attempted > 0 && (
              <> ({((100 * metrics.ws_frames_dropped) / metrics.ws_frames_attempted).toFixed(2)}%)</>
            )}
          </dd>
        </dl>
      )}
      {state && (
        <>
          <h3>Симуляция</h3>
          <dl className="kv">
            <dt>Жизнь симуляции</dt>
            <dd>{formatDuration(state.epoch_elapsed_ms)}</dd>
            <dt>Целевая скорость</dt>
            <dd>{state.ticks_per_second} т/с</dd>
            <dt>Фактическая скорость</dt>
            <dd>{state.achieved_ticks_per_second.toFixed(1)} т/с</dd>
            <dt>Среднее время такта</dt>
            <dd>{(state.average_tick_time_us / 1000).toFixed(2)} мс</dd>
            <dt>Загрузка симуляции</dt>
            <dd>
              {state.simulation_load_percent.toFixed(0)}%{" "}
              {state.simulation_load_percent >= 90 && (
                <span className="badge warn">не успевает</span>
              )}
            </dd>
          </dl>
        </>
      )}
    </section>
  );
}

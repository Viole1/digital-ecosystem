export interface Organism {
  id: number;
  parent_id: number;
  x: number;
  y: number;
  energy: number;
  age: number;
  generation: number;
  color: string;
}

// Cumulative counters since an epoch began. Shared shape between a live, still-growing epoch
// (SimState.statistics) and an epoch that has already ended (EpochSummary.statistics) -- mirrors
// firmware/esp32/main/web_server.cpp's build_statistics_json().
export interface SimulationStatistics {
  births: number;
  mutated_births: number;
  deaths_by_no_energy: number;
  deaths_by_age: number;
  vm_errors: number;
  kills: number;
  energy_stolen: number;
  max_generation_reached: number;
  peak_population: number;
  // Indexed like ResourceType: [light, chemical].
  energy_harvested: [number, number];
  dead_lifespan_sum: number;
  dead_offspring_sum: number;
}

// Summary of one epoch (a run from a fresh/restored world to extinction), captured by the
// firmware the moment the population hits zero, before it reseeds a new world. Mirrors
// firmware/esp32/main/shared_state.hpp's EpochSummary.
export interface EpochSummary {
  ticks: number;
  statistics: SimulationStatistics;
}

export interface SimState {
  tick: number;
  population: number;
  max_population: number;
  paused: boolean;
  auto_paused: boolean;
  ticks_per_second: number;
  light_fraction: number;
  chemical_fraction: number;
  lineage_records: number;
  world_width: number;
  world_height: number;
  // Per-cell energy, row-major (index = y * world_width + x), each scaled 0..255 against that
  // cell's own capacity -- 0 is empty, 255 is full. Springs show up as cells that stay bright
  // between harvests (they regenerate), plain cells don't. See shared_state.hpp.
  light_energy: number[];
  chemical_energy: number[];
  // How the simulation is actually keeping up with ticks_per_second; see shared_state.hpp.
  achieved_ticks_per_second: number;
  average_tick_time_us: number;
  simulation_load_percent: number;
  births_per_minute: number;
  deaths_per_minute: number;
  // Live, still-growing counters for the epoch in progress (unlike last_epoch, frozen at the
  // previous extinction).
  statistics: SimulationStatistics;
  average_generation: number;
  average_energy: number;
  genetic_diversity_percent: number;
  epoch: number;
  has_last_epoch: boolean;
  last_epoch: EpochSummary | null;
  organisms: Organism[];
}

export interface Metrics {
  uptime_ms: number;
  free_heap_internal: number;
  min_free_heap_internal: number;
  largest_free_block_internal: number;
  free_heap_psram: number;
  min_free_heap_psram: number;
  task_count: number;
  simulation_task_stack_headroom: number;
  wifi_connected: boolean;
  wifi_rssi: number;
  heap_guard_engaged: boolean;
  // null if the ESP32-S3's built-in temperature sensor failed to install (see resource_monitor.cpp).
  chip_temperature_c: number | null;
  // WebSocket broadcast health, cumulative since boot (divide dropped by attempted for a rate over
  // whatever window you polled this at); see resource_monitor.hpp.
  ws_frames_attempted: number;
  ws_frames_dropped: number;
  ws_last_send_duration_us: number;
}

// One point on the on-device, long-term memory/population trend (see history_buffer.hpp);
// sampled roughly every `interval_s` seconds so it keeps a useful history across days of uptime
// without ever growing unbounded.
export interface HistorySample {
  uptime_s: number;
  free_heap_internal: number;
  min_free_heap_internal: number;
  largest_free_block_internal: number;
  free_heap_psram: number;
  population: number;
  lineage_records: number;
  chip_temperature_c: number | null;
}

export interface HistoryResponse {
  interval_s: number;
  capacity: number;
  samples: HistorySample[];
}

export type ControlRequest =
  | { action: "pause" }
  | { action: "resume" }
  | { action: "speed"; value: number }
  | { action: "step"; value: number };

export interface ControlResponse {
  ok: boolean;
  reason?: string;
}

// Accepts "192.168.1.50", "192.168.1.50:8080" or a full "http://..." URL.
export function normalizeBase(input: string): string {
  const trimmed = input.trim().replace(/\/+$/, "");
  if (!trimmed) return "";
  return /^https?:\/\//i.test(trimmed) ? trimmed : `http://${trimmed}`;
}

export function wsUrl(base: string): string {
  return `${base.replace(/^http/i, "ws")}/ws`;
}

async function request<T>(url: string, init?: RequestInit): Promise<T> {
  const response = await fetch(url, init);
  if (!response.ok) {
    const text = await response.text().catch(() => "");
    throw new Error(text || `HTTP ${response.status}`);
  }
  return (await response.json()) as T;
}

export const fetchState = (base: string) => request<SimState>(`${base}/api/state`);

export const fetchMetrics = (base: string) => request<Metrics>(`${base}/api/metrics`);

export const fetchHistory = (base: string) => request<HistoryResponse>(`${base}/api/history`);

export async function fetchOrganism(base: string, id: number): Promise<string> {
  const response = await fetch(`${base}/api/organism?id=${id}`);
  const text = await response.text();
  if (!response.ok) throw new Error(text || `HTTP ${response.status}`);
  return text;
}

export const sendControl = (base: string, body: ControlRequest) =>
  request<ControlResponse>(`${base}/api/control`, {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(body),
  });

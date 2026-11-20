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

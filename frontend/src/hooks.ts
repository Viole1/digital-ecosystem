import { useEffect, useRef, useState } from "react";
import {
  fetchHistory,
  fetchMetrics,
  fetchState,
  wsUrl,
  type HistoryResponse,
  type Metrics,
  type SimState,
} from "./api";

export type Transport = "ws" | "poll";
export type LinkStatus = "idle" | "connecting" | "live" | "error";

export interface HistoryPoint {
  tick: number;
  population: number;
}

const HISTORY_LIMIT = 400;

export function useLiveState(base: string, transport: Transport, pollMs: number) {
  const [state, setState] = useState<SimState | null>(null);
  const [status, setStatus] = useState<LinkStatus>("idle");
  const [error, setError] = useState<string | null>(null);
  const [history, setHistory] = useState<HistoryPoint[]>([]);
  const lastTick = useRef<number>(-1);

  useEffect(() => {
    setState(null);
    setHistory([]);
    setError(null);
    lastTick.current = -1;
    if (!base) {
      setStatus("idle");
      return;
    }

    let disposed = false;
    setStatus("connecting");

    const accept = (next: SimState) => {
      setState(next);
      setStatus("live");
      setError(null);
      if (next.tick < lastTick.current) setHistory([]); // simulation restarted
      if (next.tick !== lastTick.current) {
        lastTick.current = next.tick;
        setHistory((prev) => {
          const trimmed = prev.length >= HISTORY_LIMIT ? prev.slice(prev.length - HISTORY_LIMIT + 1) : prev;
          return [...trimmed, { tick: next.tick, population: next.population }];
        });
      }
    };

    if (transport === "poll") {
      let timer: number | undefined;
      const tick = async () => {
        try {
          accept(await fetchState(base));
        } catch (e) {
          if (disposed) return;
          setStatus("error");
          setError(e instanceof Error ? e.message : String(e));
        }
        if (!disposed) timer = window.setTimeout(tick, pollMs);
      };
      void tick();
      return () => {
        disposed = true;
        window.clearTimeout(timer);
      };
    }

    let socket: WebSocket | null = null;
    let retry: number | undefined;
    let delay = 1000;

    const connect = () => {
      socket = new WebSocket(wsUrl(base));
      socket.onopen = () => {
        delay = 1000;
      };
      socket.onmessage = (event) => {
        try {
          accept(JSON.parse(event.data as string) as SimState);
        } catch {
          setError("Некорректное сообщение по WebSocket");
        }
      };
      socket.onerror = () => setError("Ошибка WebSocket");
      socket.onclose = () => {
        if (disposed) return;
        setStatus("error");
        retry = window.setTimeout(connect, delay);
        delay = Math.min(delay * 2, 5000);
      };
    };

    // The first frame can take up to a broadcast interval, so seed the UI immediately.
    fetchState(base).then((s) => !disposed && accept(s)).catch(() => undefined);
    connect();

    return () => {
      disposed = true;
      window.clearTimeout(retry);
      socket?.close();
    };
  }, [base, transport, pollMs]);

  return { state, status, error, history };
}

export function useMetrics(base: string, intervalMs: number) {
  const [metrics, setMetrics] = useState<Metrics | null>(null);
  const [error, setError] = useState<string | null>(null);

  useEffect(() => {
    setMetrics(null);
    setError(null);
    if (!base) return;

    let disposed = false;
    let timer: number | undefined;
    const tick = async () => {
      try {
        const next = await fetchMetrics(base);
        if (!disposed) {
          setMetrics(next);
          setError(null);
        }
      } catch (e) {
        if (!disposed) setError(e instanceof Error ? e.message : String(e));
      }
      if (!disposed) timer = window.setTimeout(tick, intervalMs);
    };
    void tick();
    return () => {
      disposed = true;
      window.clearTimeout(timer);
    };
  }, [base, intervalMs]);

  return { metrics, error };
}

// Long-term memory/population trend, kept by the ESP32 itself (see history_buffer.hpp) so it
// survives a closed browser tab. Polled much less often than metrics/state: a new sample only
// ever appears once per `interval_s` seconds on the device, so refetching more often than that
// would just return the same data.
export function useHistory(base: string, pollMs: number) {
  const [history, setHistory] = useState<HistoryResponse | null>(null);
  const [error, setError] = useState<string | null>(null);

  useEffect(() => {
    setHistory(null);
    setError(null);
    if (!base) return;

    let disposed = false;
    let timer: number | undefined;
    const tick = async () => {
      try {
        const next = await fetchHistory(base);
        if (!disposed) {
          setHistory(next);
          setError(null);
        }
      } catch (e) {
        if (!disposed) setError(e instanceof Error ? e.message : String(e));
      }
      if (!disposed) timer = window.setTimeout(tick, pollMs);
    };
    void tick();
    return () => {
      disposed = true;
      window.clearTimeout(timer);
    };
  }, [base, pollMs]);

  return { history, error };
}

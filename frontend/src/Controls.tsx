import { useEffect, useState } from "react";
import { sendControl, type ControlRequest, type SimState } from "./api";

interface Props {
  base: string;
  state: SimState;
}

export function Controls({ base, state }: Props) {
  const [stepCount, setStepCount] = useState(1);
  const [speed, setSpeed] = useState(state.ticks_per_second);
  const [message, setMessage] = useState<string | null>(null);
  const [busy, setBusy] = useState(false);

  // Follow the device's speed unless the user is mid-edit on the slider.
  useEffect(() => {
    setSpeed(state.ticks_per_second);
  }, [state.ticks_per_second]);

  const run = async (request: ControlRequest) => {
    setBusy(true);
    try {
      const result = await sendControl(base, request);
      setMessage(result.ok ? "Команда принята" : `Отклонено: ${result.reason ?? "неизвестно"}`);
    } catch (e) {
      setMessage(`Ошибка: ${e instanceof Error ? e.message : String(e)}`);
    } finally {
      setBusy(false);
    }
  };

  return (
    <section className="panel">
      <h2>Управление</h2>
      <div className="row">
        {state.paused ? (
          <button disabled={busy} onClick={() => run({ action: "resume" })}>
            ▶ Продолжить
          </button>
        ) : (
          <button disabled={busy} onClick={() => run({ action: "pause" })}>
            ⏸ Пауза
          </button>
        )}
        {state.auto_paused && <span className="badge warn">авто-пауза (сторож памяти или ошибка симуляции)</span>}
      </div>

      <div className="row">
        <label>
          Шагов:{" "}
          <input
            type="number"
            min={1}
            max={10000}
            value={stepCount}
            onChange={(e) => setStepCount(Math.max(1, Number(e.target.value) || 1))}
          />
        </label>
        <button disabled={busy} onClick={() => run({ action: "step", value: stepCount })}>
          ⏭ Выполнить шаги
        </button>
      </div>

      <div className="row">
        <label className="grow">
          Скорость: <b>{speed}</b> тактов/с
          <input type="range" min={1} max={256} value={speed} onChange={(e) => setSpeed(Number(e.target.value))} />
        </label>
        <button disabled={busy} onClick={() => run({ action: "speed", value: speed })}>
          Применить
        </button>
      </div>

      {message && <div className="muted">{message}</div>}
    </section>
  );
}

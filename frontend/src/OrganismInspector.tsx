import { useCallback, useEffect, useState } from "react";
import { fetchOrganism } from "./api";

interface Props {
  base: string;
  organismId: number | null;
}

export function OrganismInspector({ base, organismId }: Props) {
  const [text, setText] = useState<string>("");
  const [error, setError] = useState<string | null>(null);
  const [auto, setAuto] = useState(false);

  const load = useCallback(async () => {
    if (organismId === null) return;
    try {
      setText(await fetchOrganism(base, organismId));
      setError(null);
    } catch (e) {
      setError(e instanceof Error ? e.message : String(e));
    }
  }, [base, organismId]);

  useEffect(() => {
    setText("");
    setError(null);
    void load();
  }, [load]);

  useEffect(() => {
    if (!auto || organismId === null) return;
    const timer = window.setInterval(() => void load(), 1500);
    return () => window.clearInterval(timer);
  }, [auto, load, organismId]);

  return (
    <section className="panel">
      <h2>Инспектор организма{organismId !== null && ` #${organismId}`}</h2>
      {organismId === null ? (
        <div className="muted">Кликните по организму на карте или в таблице.</div>
      ) : (
        <>
          <div className="row">
            <button onClick={() => void load()}>Обновить</button>
            <label>
              <input type="checkbox" checked={auto} onChange={(e) => setAuto(e.target.checked)} /> автообновление
            </label>
          </div>
          {error && <div className="badge bad">{error}</div>}
          <pre className="inspector">{text}</pre>
        </>
      )}
    </section>
  );
}

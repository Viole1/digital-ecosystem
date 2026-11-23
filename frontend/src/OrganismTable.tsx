import { useMemo, useState } from "react";
import type { Organism } from "./api";

type SortKey = "id" | "parent_id" | "x" | "y" | "energy" | "hydration" | "age" | "generation";

const COLUMNS: { key: SortKey; label: string }[] = [
  { key: "id", label: "ID" },
  { key: "parent_id", label: "Родитель" },
  { key: "generation", label: "Поколение" },
  { key: "energy", label: "Энергия" },
  { key: "hydration", label: "Вода" },
  { key: "age", label: "Возраст" },
  { key: "x", label: "X" },
  { key: "y", label: "Y" },
];

interface Props {
  organisms: Organism[];
  selectedId: number | null;
  onSelect: (id: number) => void;
}

export function OrganismTable({ organisms, selectedId, onSelect }: Props) {
  const [sortKey, setSortKey] = useState<SortKey>("energy");
  const [desc, setDesc] = useState(true);

  const sorted = useMemo(() => {
    const copy = [...organisms];
    copy.sort((a, b) => (desc ? b[sortKey] - a[sortKey] : a[sortKey] - b[sortKey]));
    return copy;
  }, [organisms, sortKey, desc]);

  const toggle = (key: SortKey) => {
    if (key === sortKey) setDesc(!desc);
    else {
      setSortKey(key);
      setDesc(true);
    }
  };

  return (
    <section className="panel">
      <h2>Организмы ({organisms.length})</h2>
      <div className="table-wrap">
        <table>
          <thead>
            <tr>
              <th />
              {COLUMNS.map((c) => (
                <th key={c.key} onClick={() => toggle(c.key)} className="sortable">
                  {c.label}
                  {c.key === sortKey ? (desc ? " ▼" : " ▲") : ""}
                </th>
              ))}
            </tr>
          </thead>
          <tbody>
            {sorted.map((o) => (
              <tr key={o.id} className={o.id === selectedId ? "selected" : ""} onClick={() => onSelect(o.id)}>
                <td>
                  <span className="swatch" style={{ background: o.color }} />
                </td>
                {COLUMNS.map((c) => (
                  <td key={c.key}>{o[c.key]}</td>
                ))}
              </tr>
            ))}
          </tbody>
        </table>
      </div>
    </section>
  );
}

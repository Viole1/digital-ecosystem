import { useEffect, useRef } from "react";
import type { Organism, SimState } from "./api";

interface Props {
  state: SimState;
  selectedId: number | null;
  onSelect: (id: number | null) => void;
}

const CELL = 28;

export function WorldCanvas({ state, selectedId, onSelect }: Props) {
  const ref = useRef<HTMLCanvasElement>(null);
  const width = Math.max(1, state.world_width) * CELL;
  const height = Math.max(1, state.world_height) * CELL;

  useEffect(() => {
    const canvas = ref.current;
    const ctx = canvas?.getContext("2d");
    if (!canvas || !ctx) return;

    ctx.fillStyle = "#10141c";
    ctx.fillRect(0, 0, width, height);
    ctx.strokeStyle = "#1c2330";
    ctx.lineWidth = 1;
    ctx.beginPath();
    for (let x = 0; x <= state.world_width; x++) {
      ctx.moveTo(x * CELL + 0.5, 0);
      ctx.lineTo(x * CELL + 0.5, height);
    }
    for (let y = 0; y <= state.world_height; y++) {
      ctx.moveTo(0, y * CELL + 0.5);
      ctx.lineTo(width, y * CELL + 0.5);
    }
    ctx.stroke();

    for (const o of state.organisms) {
      const cx = o.x * CELL + CELL / 2;
      const cy = o.y * CELL + CELL / 2;
      ctx.fillStyle = o.color;
      ctx.beginPath();
      ctx.arc(cx, cy, CELL * 0.38, 0, Math.PI * 2);
      ctx.fill();
      if (o.id === selectedId) {
        ctx.strokeStyle = "#ffffff";
        ctx.lineWidth = 2;
        ctx.beginPath();
        ctx.arc(cx, cy, CELL * 0.46, 0, Math.PI * 2);
        ctx.stroke();
      }
    }
  }, [state, selectedId, width, height]);

  const handleClick = (event: React.MouseEvent<HTMLCanvasElement>) => {
    const rect = event.currentTarget.getBoundingClientRect();
    const cx = Math.floor(((event.clientX - rect.left) / rect.width) * state.world_width);
    const cy = Math.floor(((event.clientY - rect.top) / rect.height) * state.world_height);
    const hit: Organism | undefined = state.organisms.find((o) => o.x === cx && o.y === cy);
    onSelect(hit ? hit.id : null);
  };

  return <canvas ref={ref} className="world" width={width} height={height} onClick={handleClick} />;
}

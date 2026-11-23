import type { SimState } from "./api";
import type { WorldLayers } from "./WorldCanvas";
import { BIOMES, WASTELAND } from "./format";

// Legend for the map's terrain colors, with how many organisms currently live in each biome --
// the numbers make the biomes meaningful rather than decorative (e.g. an empty wasteland column
// confirms organisms really avoid it). Biome index order matches experiments/scenarios.hpp.
export function WorldLegend({
  state,
  layers,
  onLayersChange,
}: {
  state: SimState;
  layers: WorldLayers;
  onLayersChange: (layers: WorldLayers) => void;
}) {
  const cells = BIOMES.map(() => 0);
  for (const kind of state.biome) {
    if (kind in cells) cells[kind] += 1;
  }
  const organisms = BIOMES.map(() => 0);
  for (const o of state.organisms) {
    const kind = state.biome[o.y * state.world_width + o.x];
    if (kind !== undefined && kind in organisms) organisms[kind] += 1;
  }
  const totalCells = Math.max(1, state.biome.length);

  return (
    <div className="legend biomes">
      {BIOMES.map((biome, kind) => (
        <span key={biome.name} className="legend-item" title={biome.hint}>
          <span
            className="legend-swatch big"
            style={{ background: biome.color, outline: kind === WASTELAND ? "1px solid #3a4558" : undefined }}
          />
          <span>
            {biome.name} · {((cells[kind] / totalCells) * 100).toFixed(0)}% карты ·{" "}
            <strong>{organisms[kind]}</strong> орг.
          </span>
        </span>
      ))}
      <span className="legend-item">
        <span className="legend-swatch glow" style={{ background: "rgb(255,196,120)" }} /> свет
      </span>
      <span className="legend-item">
        <span className="legend-swatch glow" style={{ background: "rgb(110,200,220)" }} /> химия
      </span>
      <label className="legend-item legend-toggle" title="вода в клетках (зимой замерзает, весной тает)">
        <input
          type="checkbox"
          checked={layers.water}
          onChange={(e) => onLayersChange({ ...layers, water: e.target.checked })}
        />
        <span className="legend-swatch glow" style={{ background: "rgb(70,130,255)" }} /> вода
      </label>
      <label className="legend-item legend-toggle" title="энергия, оставшаяся после смерти организмов">
        <input
          type="checkbox"
          checked={layers.organic}
          onChange={(e) => onLayersChange({ ...layers, organic: e.target.checked })}
        />
        <span className="legend-swatch glow" style={{ background: "rgb(200,120,60)" }} /> органика
      </label>
    </div>
  );
}
